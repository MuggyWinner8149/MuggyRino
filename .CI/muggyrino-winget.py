#!/usr/bin/env python3
"""Generate WinGet manifests from the verified public MuggyRino release."""

import argparse
import json
import pathlib
import re
import urllib.request

REPOSITORY = "MuggyWinner8149/MuggyRino"
URL = f"https://github.com/{REPOSITORY}"
API = f"https://api.github.com/repos/{REPOSITORY}/releases"
IDENTIFIER = "MuggyWinner8149.MuggyRino"
SCHEMA = "1.6.0"


def fetch_release(tag):
    endpoint = f"{API}/tags/{tag}" if tag else f"{API}/latest"
    request = urllib.request.Request(
        endpoint, headers={"Accept": "application/vnd.github+json",
                           "User-Agent": "MuggyRino-WinGet"},
    )
    with urllib.request.urlopen(request, timeout=15) as reply:
        return json.loads(reply.read(1024 * 1024))


def installer_for(assets, tag, architecture, minimum_os):
    name = f"MuggyRino-windows-{architecture}-setup.exe"
    matches = [asset for asset in assets if asset.get("name") == name]
    if len(matches) != 1 or matches[0].get("state") != "uploaded":
        raise ValueError(f"Expected one uploaded Windows {architecture} Setup")
    digest = matches[0].get("digest", "")
    if not isinstance(digest, str) or not re.fullmatch(r"sha256:[0-9a-f]{64}", digest):
        raise ValueError(f"{name} does not have a published SHA-256 digest")
    return {
        "Architecture": architecture,
        "MinimumOSVersion": minimum_os,
        "InstallerUrl": f"{URL}/releases/download/{tag}/{name}",
        "InstallerSha256": digest.removeprefix("sha256:").upper(),
        "ProductCode": "app.muggyrino.chat_is1",
    }


def write_manifest(destination, common, kind, fields, suffix=""):
    filename = destination / f"{IDENTIFIER}{suffix}.yaml"
    manifest = {**common, **fields, "ManifestType": kind, "ManifestVersion": SCHEMA}
    # JSON is a YAML 1.2 subset. Quoted strings keep versions and hashes literal.
    filename.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=pathlib.Path)
    parser.add_argument("--tag", help="Published version such as v1.0.32")
    args = parser.parse_args()
    stable = r"v[0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6}"
    if args.tag and not re.fullmatch(stable, args.tag):
        parser.error("--tag must be a stable MuggyRino version")
    release = fetch_release(args.tag)
    tag = release.get("tag_name", "")
    if (not re.fullmatch(stable, tag) or release.get("draft") or release.get("prerelease")
            or (args.tag and tag != args.tag)):
        raise ValueError("Expected a published MuggyRino release")
    assets = release["assets"]
    installers = [
        installer_for(assets, tag, "x64", "10.0.17763.0"),
        installer_for(assets, tag, "arm64", "10.0.22000.0"),
    ]
    common = {"PackageIdentifier": IDENTIFIER, "PackageVersion": tag.removeprefix("v")}
    destination = args.directory
    destination.mkdir(parents=True, exist_ok=True)
    write_manifest(destination, common, "version", {"DefaultLocale": "en-US"})
    write_manifest(destination, common, "installer", {
        "InstallerType": "inno", "Scope": "user", "Installers": installers
    }, ".installer")
    write_manifest(destination, common, "defaultLocale", {
        "PackageLocale": "en-US", "PackageName": "MuggyRino", "Publisher": "Marvin",
        "PublisherUrl": URL, "PackageUrl": "https://muggywinner8149.github.io/MuggyRino/",
        "PublisherSupportUrl": f"{URL}/issues", "License": "MIT",
        "LicenseUrl": f"{URL}/blob/{tag}/LICENSE", "Moniker": "muggyrino",
        "ShortDescription": "Desktop chat for Twitch, YouTube, Kick, and TikTok.",
        "ReleaseNotesUrl": f"{URL}/releases/tag/{tag}",
    }, ".locale.en-US")
    print(f"Prepared x64 and Arm64 manifests for {tag}")


if __name__ == "__main__":
    main()
