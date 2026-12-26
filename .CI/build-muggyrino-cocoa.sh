#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
# SPDX-License-Identifier: MIT
set -euo pipefail

if [ "$#" -ne 2 ]; then
    echo "Usage: $0 qt-sdk-path work-directory" >&2
    exit 1
fi

qt_sdk=$1
work_dir=$2
deployment_target=${MACOSX_DEPLOYMENT_TARGET:?Set the macOS deployment target}
script_dir="$(cd "$(dirname "$0")" && pwd)"

# The Cocoa plugin uses Qt's private API and must match the bundled frameworks.
test "$("$qt_sdk/bin/qtpaths" --qt-version)" = 6.9.3
mkdir -p "$work_dir"
work_dir="$(cd "$work_dir" && pwd -P)"
archive_url=https://download.qt.io/archive/qt/6.9/6.9.3/submodules/qtbase-everywhere-src-6.9.3.tar.xz
archive_sha=c5a1a2f660356ec081febfa782998ae5ddbc5925117e64f50e4be9cd45b8dc6e
patch_url=https://github.com/qt/qtbase/commit/8148c48deb8e4345bacb797cb75c011df6f797fa.patch
patch_sha=494948a1d45b96c0ff16a3432cfde0f0ed205fa56ad923af1ab6c84aa07309b9

download() {
    local url=$1 hash=$2 file=$3
    curl --proto '=https' --proto-redir '=https' --fail --location --silent \
        --show-error --retry 2 --connect-timeout 20 --max-time 180 \
        "$url" -o "$file"
    printf '%s  %s\n' "$hash" "$file" | shasum -a 256 -c -
}
download "$archive_url" "$archive_sha" "$work_dir/qtbase.tar.xz"
download "$patch_url" "$patch_sha" "$work_dir/cocoa.patch"

source_dir="$work_dir/qtbase"
mkdir "$source_dir"
tar -xf "$work_dir/qtbase.tar.xz" -C "$source_dir" --strip-components=1
git -C "$source_dir" apply --include='src/plugins/platforms/cocoa/*' "$work_dir/cocoa.patch"

# The SDK already exports Qt6::QCocoaIntegrationPlugin. Give our build target
# its own name while keeping Qt's plugin class and filename.
python3 - "$source_dir/src/plugins/platforms/cocoa/CMakeLists.txt" <<'PY'
import sys
from pathlib import Path

path = Path(sys.argv[1])
text = path.read_text()
old = "qt_internal_add_plugin(QCocoaIntegrationPlugin\n"
if text.count(old) != 1:
    raise SystemExit("Unexpected Qt Cocoa plugin target")
text = text.replace(old, old + "    CLASS_NAME QCocoaIntegrationPlugin\n")
text = text.replace("QCocoaIntegrationPlugin", "MuggyRinoCocoaIntegrationPlugin")
text = text.replace("CLASS_NAME MuggyRinoCocoaIntegrationPlugin",
                    "CLASS_NAME QCocoaIntegrationPlugin")
path.write_text(text)
PY

# Command Line Tools can build the plugin without the full Xcode app.
# The package check still verifies the deployment target of both slices.
skip_xcode_check=OFF
if ! xcrun --find xcodebuild >/dev/null 2>&1; then
    skip_xcode_check=ON
fi
cmake -G Ninja -S "$script_dir/macos-cocoa" -B "$work_dir/build" \
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt_sdk" \
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=$deployment_target" \
    '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64' "-DQTBASE_SOURCE_DIR=$source_dir" \
    "-DQT_NO_APPLE_SDK_AND_XCODE_CHECK=$skip_xcode_check"
cmake --build "$work_dir/build" --target MuggyRinoCocoaIntegrationPlugin --parallel 4
test -f "$work_dir/build/plugins/platforms/libqcocoa.dylib"

cp "$source_dir/LICENSES/LGPL-3.0-only.txt" "$work_dir/Qt-Cocoa-LICENSE.txt"
cat > "$work_dir/Qt-Cocoa-source.txt" <<EOF
Qt Cocoa platform plugin, based on Qt Base 6.9.3 (LGPL-3.0-only)

Source archive: $archive_url
Upstream accessibility fix: $patch_url
Build script: https://github.com/MuggyWinner8149/MuggyRino/blob/main/.CI/build-muggyrino-cocoa.sh
EOF
