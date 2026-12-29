#!/usr/bin/env python3
"""Stage the static download page and its public release listing."""

import argparse
import json
import os
import pathlib
import re
import shutil
import urllib.request

REPOSITORY = "MuggyWinner8149/MuggyRino"
API = f"https://api.github.com/repos/{REPOSITORY}/releases/latest"
SOURCE = pathlib.Path(__file__).resolve().parent
ROOT = SOURCE.parent
SITE_FILES = ("index.html", "site.css", "downloads.js")
ARTWORK = {
    "icon.png": "resources/icon.png",
    "installer.png": "resources/installer/banner.png",
    "workspace.png": "docs/screenshots/muggyrino-workspace.png",
}
MAC_PACKAGES = {"MuggyRino-macos-universal.dmg",
                "MuggyRino-macos-universal-preview.dmg"}
OTHER_PACKAGES = {
    f"MuggyRino-windows-{arch}-{package}"
    for arch in ("x64", "arm64")
    for package in ("setup.exe", "portable.zip")
} | {f"MuggyRino-linux-{arch}.AppImage" for arch in ("x86_64", "aarch64")}


def version(tag):
    if not isinstance(tag, str) or not re.fullmatch(r"v[0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6}", tag):
        raise ValueError("Expected a stable MuggyRino version")
    return tuple(int(part) for part in tag[1:].split("."))


def public_release(minimum_tag):
    request = urllib.request.Request(
        API, headers={"Accept": "application/vnd.github+json",
                      "User-Agent": "MuggyRino-Downloads"},
    )
    token = os.environ.get("MUGGYRINO_DOWNLOADS_TOKEN")
    if token:
        request.add_unredirected_header("Authorization", f"Bearer {token}")
    with urllib.request.urlopen(request, timeout=15) as response:
        data = json.loads(response.read(1024 * 1024))
    tag = data.get("tag_name")
    current = version(tag)
    if data.get("draft") or data.get("prerelease"):
        raise ValueError("Expected a published, stable MuggyRino release")
    if minimum_tag and current < version(minimum_tag):
        raise ValueError(f"The public release feed returned {tag}; expected {minimum_tag} or later")
    assets = [
        {key: asset[key] for key in ("name", "state", "size")}
        for asset in data["assets"]
        if asset.get("name") in MAC_PACKAGES | OTHER_PACKAGES and asset.get("state") == "uploaded"
        and type(asset.get("size")) is int and asset["size"] > 0
    ]
    names = {asset["name"] for asset in assets}
    if len(assets) != len(OTHER_PACKAGES) + 1 or names not in (
            OTHER_PACKAGES | {mac} for mac in MAC_PACKAGES):
        raise ValueError("Expected the complete set of Mac, Windows, and Linux packages")
    return {"tag_name": tag, "assets": assets}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=pathlib.Path, help="Directory to stage the web page")
    parser.add_argument("--minimum-tag", default="", help="Oldest release allowed in the listing")
    args = parser.parse_args()
    output = args.output
    release = public_release(args.minimum_tag)
    art = output / "assets"
    art.mkdir(parents=True, exist_ok=True)
    for filename in SITE_FILES:
        shutil.copyfile(SOURCE / filename, output / filename)
    for name, original in ARTWORK.items():
        shutil.copyfile(ROOT / original, art / name)
    (output / ".nojekyll").touch()
    (output / "release.json").write_text(
        json.dumps(release, separators=(",", ":")) + "\n", encoding="utf-8"
    )
    print(f"{release['tag_name']}: {len(release['assets'])} public installers")


if __name__ == "__main__":
    main()
