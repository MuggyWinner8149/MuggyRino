#!/usr/bin/env python3
"""Stage the static download page and its public release listing."""

import argparse
import json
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
PACKAGE = re.compile(r"MuggyRino-(?:macos-universal(?:-preview)?\.dmg|"
                     r"windows-(?:x64|arm64)-(?:setup\.exe|portable\.zip)|"
                     r"linux-(?:x86_64|aarch64)\.AppImage)")


def public_release():
    request = urllib.request.Request(
        API, headers={"Accept": "application/vnd.github+json",
                      "User-Agent": "MuggyRino-Downloads"},
    )
    with urllib.request.urlopen(request, timeout=15) as response:
        data = json.loads(response.read(1024 * 1024))
    tag = data.get("tag_name")
    if (not isinstance(tag, str) or not re.fullmatch(r"v\d{1,6}\.\d{1,6}\.\d{1,6}", tag)
            or data.get("draft") or data.get("prerelease")):
        raise ValueError("Expected a published, stable MuggyRino release")
    assets = [
        {key: asset[key] for key in ("name", "state", "size")}
        for asset in data["assets"]
        if PACKAGE.fullmatch(asset.get("name", "")) and asset.get("state") == "uploaded"
        and type(asset.get("size")) is int and asset["size"] > 0
    ]
    if not assets:
        raise ValueError("The release has no MuggyRino installers")
    return {"tag_name": tag, "assets": assets}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=pathlib.Path, help="Directory to stage the web page")
    output = parser.parse_args().output
    release = public_release()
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
