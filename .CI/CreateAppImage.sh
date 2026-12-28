#!/bin/sh

set -eu

# Print all commands as they are run
set -x

_QT_DIR=""

if [ -x ./bin/MuggyRino ]; then
    app_binary="./bin/MuggyRino"
    app_executable="MuggyRino"
elif [ -x ./bin/Moltorino7 ]; then
    app_binary="./bin/Moltorino7"
    app_executable="Moltorino7"
elif [ -f ./bin/chatterino ] && [ -x ./bin/chatterino ]; then
    app_binary="./bin/chatterino"
    app_executable="chatterino"
else
    echo "ERROR: No built app binary found. This script must be run in the build folder after the Linux app build succeeds."
    exit 1
fi

if [ "${QT_ROOT_DIR:-}" != "" ]; then
    echo "Using Qt root from QT_ROOT_DIR: $QT_ROOT_DIR"
    _QT_DIR="$QT_ROOT_DIR"
elif [ "${Qt5_DIR:-}" != "" ]; then
    echo "Using Qt DIR from Qt5_DIR: $Qt5_DIR"
    _QT_DIR="$(dirname "$(dirname "$(dirname "$Qt5_DIR")")")"
elif [ "${Qt6_DIR:-}" != "" ]; then
    echo "Using Qt DIR from Qt6_DIR: $Qt6_DIR"
    if [ -x "$Qt6_DIR/bin/qmake" ]; then
        _QT_DIR="$Qt6_DIR"
    else
        _QT_DIR="$(dirname "$(dirname "$(dirname "$Qt6_DIR")")")"
    fi
fi

if [ -n "$_QT_DIR" ]; then
    export LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}:${_QT_DIR}/lib"
    export PATH="${_QT_DIR}/bin:$PATH"
else
    echo "No Qt environment variable set, assuming system-installed Qt"
fi

if [ -n "${OPENSSL_1_1_1_DIR:-}" ]; then
    export LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}:$OPENSSL_1_1_1_DIR/lib"
    export PATH="$OPENSSL_1_1_1_DIR/bin:$PATH"
else
    echo "No OpenSSL environment variable set, assuming system-installed OpenSSL"
fi

echo "Running LDD on app binary:"
ldd "$app_binary"
echo ""

rm -rf appdir

echo "Running cmake install into appdir"
cmake --install . --prefix "$PWD/appdir/usr"
find appdir/
echo ""

desktop_file_name=$(find "$PWD/appdir/usr/share/applications" -maxdepth 1 -name '*.desktop' | head -n 1)
if [ -z "$desktop_file_name" ]; then
    echo "ERROR: No installed desktop file found in appdir/usr/share/applications/"
    exit 1
fi
desktop_file_base=$(basename "$desktop_file_name")

icon_name=$(sed -n 's/^Icon=//p' "$desktop_file_name")
case "$icon_name" in
    "" | *[!A-Za-z0-9._-]*)
        echo "ERROR: Invalid desktop icon name." >&2
        exit 1
        ;;
esac
cp "appdir/usr/share/icons/hicolor/256x256/apps/$icon_name.png" "appdir/$icon_name.png"

# Pin the tools by release and content. Overrides let offline package builds use
# a pre-provisioned local executable.
download_tool() {
    tool_path=$1
    tool_url=$2
    tool_hash=$3
    if [ ! -f "$tool_path" ]; then
        curl --proto '=https' --proto-redir '=https' --location --fail --silent --show-error \
            --retry 2 --connect-timeout 20 --max-time 180 "$tool_url" -o "$tool_path.download"
        mv "$tool_path.download" "$tool_path"
    fi
    printf '%s  %s\n' "$tool_hash" "$tool_path" | sha256sum -c -
    chmod a+x "$tool_path"
}

package_arch=$(uname -m)
case "$package_arch" in
    x86_64)
        linuxdeployqt_hash=65192b29bee5f8da8820672aeee91f217896b08ca6236c84d996813129fb3510
        appimagetool_hash=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
        ;;
    aarch64)
        linuxdeployqt_hash=c6c078d9ceb90e78bdcf099fd31805715ac6a5ad362fb824d0edeff7f4c869f7
        appimagetool_hash=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158
        ;;
    *)
        echo "Unsupported AppImage architecture: $package_arch" >&2
        exit 1
        ;;
esac

linuxdeployqt_path=${LINUXDEPLOYQT_PATH:-./linuxdeployqt-$package_arch.AppImage}
if [ -z "${LINUXDEPLOYQT_PATH:-}" ]; then
    download_tool "$linuxdeployqt_path" \
        "https://github.com/probonopd/linuxdeployqt/releases/download/11/linuxdeployqt-continuous-$package_arch.AppImage" \
        "$linuxdeployqt_hash"
fi
linuxdeployqt_path="$(readlink -f "$linuxdeployqt_path")"

appimagetool_path=${APPIMAGETOOL_PATH:-./appimagetool-$package_arch.AppImage}
if [ -z "${APPIMAGETOOL_PATH:-}" ]; then
    download_tool "$appimagetool_path" \
        "https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-$package_arch.AppImage" \
        "$appimagetool_hash"
fi
appimagetool_path="$(readlink -f "$appimagetool_path")"

# For some reason, the copyright file for libc was not found. We need to manually copy it from the host system
mkdir -p appdir/usr/share/doc/libc6/
cp /usr/share/doc/libc6/copyright appdir/usr/share/doc/libc6/

echo "Run LinuxDeployQT"
helper_args=""
if [ -x appdir/usr/libexec/moltorino/moltorino-tiktok-browser ]; then
    helper_args="-executable=$PWD/appdir/usr/libexec/moltorino/moltorino-tiktok-browser"
fi
host_runtime_exclude_libs="libglib-2.0.so.0,libgobject-2.0.so.0,libgio-2.0.so.0,libgmodule-2.0.so.0,libgthread-2.0.so.0,libffi.so.8,libpcre.so.3,libpcre2-8.so.0,libselinux.so.1,libmount.so.1,libsystemd.so.0,libgcrypt.so.20,libgpg-error.so.0,libcap.so.2,liblz4.so.1,liblzma.so.5,libzstd.so.1,libdbus-1.so.3,libblkid.so.1"
"$linuxdeployqt_path" \
    --appimage-extract-and-run \
    "appdir/usr/share/applications/$desktop_file_base" \
    -no-translations \
    -bundle-non-qt-libs \
    ${helper_args:+"$helper_args"} \
    -exclude-libs="$host_runtime_exclude_libs" \
    -unsupported-allow-new-glibc

rm -rf appdir/home
rm -f appdir/AppRun

if ! command -v strip >/dev/null 2>&1; then
    echo "ERROR: strip was not found; refusing to package an unstripped AppImage."
    exit 1
fi
strip --strip-unneeded "appdir/usr/bin/$app_executable"
find appdir/usr/bin appdir/usr/lib appdir/usr/plugins \
    -type f ! -path "appdir/usr/bin/$app_executable" \
    \( -perm -111 -o -name '*.so' -o -name '*.so.*' \) \
    -exec strip --strip-unneeded {} + 2>/dev/null || true

echo "Run AppImageTool"

# The Qt PCRE2 JIT can crash at startup in the x64 MuggyRino package.
# Keep regular-expression matching on the interpreter for that package.
regexp_environment=
if [ "$app_executable" = MuggyRino ] && [ "$package_arch" = x86_64 ]; then
    regexp_environment='export QT_ENABLE_REGEXP_JIT=0'
fi

# shellcheck disable=SC2016
echo '#!/bin/sh
here="$(dirname "$(readlink -f "${0}")")"
export QT_QPA_PLATFORM_PLUGIN_PATH="$here/usr/plugins"
'"$regexp_environment"'
cd "$here/usr"
exec "$here/usr/bin/'"$app_executable"'" "$@"' > appdir/AppRun
chmod a+x appdir/AppRun

if [ "$app_executable" = MuggyRino ]; then
    output_path="MuggyRino-linux-$package_arch.AppImage"
else
    output_path="${app_executable}-$package_arch.AppImage"
fi
export ARCH="$package_arch"
"$appimagetool_path" \
    --appimage-extract-and-run \
    appdir "$output_path"
test -s "$output_path"
rm -rf appdir
