#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 2 ]; then
    echo "Usage: $0 path/to/MuggyRino.app path/to/MuggyRino-macos-universal.dmg" >&2
    exit 1
fi
bundle=$1
output=$2
runtime=${MUGGYRINO_MAC_RUNTIME:?Set the universal runtime path}
deployment_target=${MACOSX_DEPLOYMENT_TARGET:?Set the macOS deployment target}
script_dir="$(cd "$(dirname "$0")" && pwd)"
sign_identity=${MUGGYRINO_MAC_SIGN_IDENTITY:-}
notary_profile=${MUGGYRINO_MAC_NOTARY_PROFILE:-}
if { [ -n "$sign_identity" ] && [ -z "$notary_profile" ]; } ||
    { [ -z "$sign_identity" ] && [ -n "$notary_profile" ]; }; then
    echo "Set both MUGGYRINO_MAC_SIGN_IDENTITY and MUGGYRINO_MAC_NOTARY_PROFILE for distribution." >&2
    exit 1
fi
test -x "$bundle/Contents/MacOS/MuggyRino"

staging_root="$(mktemp -d)"
trap 'rm -rf "$staging_root"' EXIT
qt_sdk="$(qtpaths --query QT_INSTALL_PREFIX)"
bash "$script_dir/build-muggyrino-cocoa.sh" "$qt_sdk" "$staging_root/qt-cocoa"

plist="$bundle/Contents/Info.plist"
plutil -replace LSMinimumSystemVersion -string "$deployment_target" "$plist" 2>/dev/null ||
    plutil -insert LSMinimumSystemVersion -string "$deployment_target" "$plist"
cp "$script_dir/../LICENSE" "$bundle/Contents/Resources/Upstream-LICENSE.txt"
cp "$runtime/licenses/"*.txt "$bundle/Contents/Resources/"
macdeployqt "$bundle" "-libpath=$runtime/lib"
cp "$staging_root/qt-cocoa/build/plugins/platforms/libqcocoa.dylib" \
    "$bundle/Contents/PlugIns/platforms/"
cp "$staging_root/qt-cocoa/"Qt-Cocoa-*.txt "$bundle/Contents/Resources/"
# The app uses only SQLite. Vendor Qt also includes database plugins linked
# against client libraries that are absent on normal Macs.
find "$bundle/Contents/PlugIns/sqldrivers" -name '*.dylib' ! -name libqsqlite.dylib -delete
test -f "$bundle/Contents/PlugIns/sqldrivers/libqsqlite.dylib"
cp "$runtime/lib/"lib{ssl,crypto}.3.dylib "$bundle/Contents/Frameworks/"
python3 "$script_dir/verify-macos-package.py" "$bundle" "$deployment_target"
if [ -n "$sign_identity" ]; then
    sign_binary() {
        codesign --force --options runtime --timestamp --sign "$sign_identity" "$1"
    }
    while IFS= read -r -d '' path; do
        sign_binary "$path"
    done < <(find "$bundle/Contents/Frameworks" "$bundle/Contents/PlugIns" -depth \
        \( -type d -name '*.framework' -o -type f -name '*.dylib' \) -print0)
    for tool in ffmpeg ffprobe; do
        sign_binary "$bundle/Contents/MacOS/support/media/$tool"
    done
    sign_binary "$bundle"
else
    codesign --force --deep --sign - "$bundle"
fi
codesign --verify --deep --strict "$bundle"

python3 -m venv "$staging_root/dmgbuild"
dmg_python="$staging_root/dmgbuild/bin/python"
"$dmg_python" -m pip install --disable-pip-version-check --require-hashes \
    --only-binary=:all: --timeout 25 --retries 2 -r "$script_dir/dmgbuild-requirements.txt"
"$dmg_python" "$script_dir/muggyrino-dmg.py" "$bundle" "$output"
if [ -n "$sign_identity" ]; then
    codesign --force --timestamp --sign "$sign_identity" "$output"
    xcrun notarytool submit "$output" --keychain-profile "$notary_profile" --wait --timeout 20m
    xcrun stapler staple "$output"
    xcrun stapler validate "$output"
fi
hdiutil verify "$output"
