#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
# SPDX-License-Identifier: MIT

"""Check the exact contents and architectures of the cached macOS build inputs."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def inventory(prefix):
    if prefix.is_symlink() or not prefix.is_dir():
        raise ValueError(f"Invalid dependency directory {prefix.name}")
    files = {}
    for member in sorted(prefix.rglob("*")):
        name = member.relative_to(prefix).as_posix()
        if member.is_symlink():
            if not member.resolve().is_relative_to(prefix.resolve()):
                raise ValueError(f"Link escapes dependency directory in {name}")
            files[name] = {"link": str(member.readlink())}
        elif member.is_file():
            with member.open("rb") as stream:
                files[name] = {"sha256": hashlib.file_digest(stream, "sha256").hexdigest()}
        elif not member.is_dir():
            raise ValueError(f"Unsupported dependency entry {name}")
    return files


def exact_architectures(paths):
    for path in paths:
        arches = subprocess.check_output(["lipo", "-archs", str(path)], text=True).split()
        if set(arches) != {"arm64", "x86_64"}:
            raise ValueError(f"{path.name} is missing a universal slice")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=("write", "verify"))
    parser.add_argument("runner_temp", type=Path)
    opts = parser.parse_args()
    runtime = opts.runner_temp / "muggyrino-macos-runtime/install"
    media = opts.runner_temp / "video-dependencies/install"
    manifest = opts.runner_temp / "muggyrino-macos-dependencies.json"
    if manifest.is_symlink():
        raise ValueError("Invalid dependency manifest")

    files = {"runtime": inventory(runtime), "media": inventory(media)}
    exact_architectures([
        runtime / "lib/libssl.3.dylib",
        runtime / "lib/libcrypto.3.dylib",
        runtime / "lib/libwebp.a",
        runtime / "lib/libwebpdemux.a",
        media / "lib/libvpx.a",
        media / "lib/libwebm.a",
        media / "lib/libyuv.a",
        media / "support/media/ffmpeg",
        media / "support/media/ffprobe",
    ])

    if opts.mode == "write":
        manifest.write_text(json.dumps(files, sort_keys=True, indent=2) + "\n")
    elif files != json.loads(manifest.read_text()):
        raise ValueError("The restored dependency files differ from the build manifest")

    print("Verified the macOS runtime and media dependency files.")


if __name__ == "__main__":
    main()
