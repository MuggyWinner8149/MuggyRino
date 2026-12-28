#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
# SPDX-License-Identifier: MIT

set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "Usage: $0 <installer.dmg> [expected-release-tag]" >&2
    exit 2
fi

asset=$(basename "$1")
directory=$(cd "$(dirname "$1")" && pwd -P)
image="$directory/$asset"
expected_tag=${2:-}
(
    cd "$directory"
    shasum -a 256 -c SHA256SUMS
)

mount_root=$(mktemp -d)
cleanup() {
    hdiutil detach "$mount_root" >/dev/null 2>&1 || true
    rmdir "$mount_root"
}
trap cleanup EXIT

hdiutil attach -readonly -nobrowse -mountpoint "$mount_root" "$image"
app="$mount_root/MuggyRino.app"
codesign --verify --deep --strict "$app"
media_version=$("$app/Contents/MacOS/support/media/ffprobe" -version)
grep -m 1 '^ffprobe version ' <<< "$media_version"
version_output=$(QT_QPA_PLATFORM=cocoa "$app/Contents/MacOS/MuggyRino" --version)
grep -m 1 -E '^MuggyRino v[0-9]+[.][0-9]+[.][0-9]+' <<< "$version_output"

if [[ -n "$expected_tag" ]]; then
    read -r _ actual_tag _ <<< "$version_output"
    test "$actual_tag" = "$expected_tag"
    if [[ "$asset" == MuggyRino-macos-universal.dmg ]]; then
        xcrun stapler validate "$image"
    fi
fi
