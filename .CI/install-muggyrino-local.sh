#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 2 ]; then
    echo "Usage: $0 path/to/verified-MuggyRino.dmg version" >&2
    exit 1
fi

image=$1
version=$2
installed=/Applications/MuggyRino.app
executable=Contents/MacOS/MuggyRino
bundle_id=app.muggyrino.chat
lock=/Applications/.muggyrino-install-lock

if ! mkdir "$lock"; then
    echo "Another MuggyRino install may be in progress." >&2
    exit 1
fi

mount_root=
rollback_dir=
committed=false
cleanup() {
    local status=$?
    if [ "$committed" = false ] && [ -n "$rollback_dir" ] &&
        [ -d "$rollback_dir/Previous/MuggyRino.app" ]; then
        if [ -e "$installed" ]; then
            mv "$installed" "$rollback_dir/New/failed-MuggyRino.app" ||
                status=1
        fi
        if [ -e "$installed" ] ||
            ! mv "$rollback_dir/Previous/MuggyRino.app" "$installed"; then
            echo "Previous MuggyRino is saved in $rollback_dir/Previous" >&2
            status=1
        fi
    fi
    if [ -n "$mount_root" ]; then
        hdiutil detach "$mount_root" >/dev/null 2>&1 || true
        rmdir "$mount_root" 2>/dev/null || true
    fi
    rmdir "$lock" || status=1
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

check_bundle() {
    local app=$1
    local plist="$app/Contents/Info.plist"
    local architectures
    architectures=$(lipo -archs "$app/$executable") || return 1
    test -x "$app/$executable" &&
        test "$(plutil -extract CFBundleIdentifier raw "$plist")" = "$bundle_id" &&
        test "$(plutil -extract CFBundleShortVersionString raw "$plist")" = "$version" &&
        [[ " $architectures " == *" arm64 "* && " $architectures " == *" x86_64 "* ]] &&
        codesign --verify --deep --strict "$app"
}

if [ -L "$installed" ] ||
    [ "$(plutil -extract CFBundleIdentifier raw "$installed/Contents/Info.plist")" != "$bundle_id" ]; then
    echo "Expected the existing MuggyRino app at $installed." >&2
    exit 1
fi

if pgrep -fx "$installed/$executable" >/dev/null; then
    echo "Quit MuggyRino normally before replacing its app bundle." >&2
    exit 2
fi

mount_root=$(mktemp -d "${TMPDIR:-/tmp}/muggyrino-mount.XXXXXX")
hdiutil attach -readonly -nobrowse -mountpoint "$mount_root" "$image" >/dev/null
app="$mount_root/MuggyRino.app"
check_bundle "$app"

rollback_dir=$(mktemp -d /Applications/.muggyrino-upgrade.XXXXXX)
mkdir "$rollback_dir/New" "$rollback_dir/Previous"
ditto "$app" "$rollback_dir/New/MuggyRino.app"
check_bundle "$rollback_dir/New/MuggyRino.app"
if pgrep -fx "$installed/$executable" >/dev/null; then
    echo "MuggyRino reopened while the replacement was being prepared." >&2
    exit 2
fi

mv "$installed" "$rollback_dir/Previous/MuggyRino.app"
mv "$rollback_dir/New/MuggyRino.app" "$installed"
check_bundle "$installed"
cmp -s "$app/$executable" "$installed/$executable"
committed=true
printf 'Installed MuggyRino %s at %s\n' "$version" "$installed"
printf 'Previous app bundle saved at %s/Previous/MuggyRino.app\n' "$rollback_dir"
