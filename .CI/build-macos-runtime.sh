#!/usr/bin/env bash
set -euo pipefail

# Homebrew bottles can target the runner's OS rather than the app's deployment
# target. Build the runtime libraries with the same minimum as the app.
deployment_target=${MACOSX_DEPLOYMENT_TARGET:?Set the macOS deployment target}
work=${RUNNER_TEMP:-${TMPDIR:-/tmp}}
work="${work%/}/muggyrino-macos-runtime"
mkdir -p "$work"
work="$(cd "$work" && pwd -P)"
prefix=$work/install
mkdir -p "$prefix/lib" "$prefix/include" "$prefix/licenses"

fetch() {
    local name=$1 url=$2 hash=$3 unpacked
    if [ ! -f "$work/$name.tar.gz" ]; then
        curl --proto '=https' --proto-redir '=https' --fail --location \
            --retry 2 --connect-timeout 20 --max-time 240 "$url" -o "$work/$name.tar.gz.partial"
        mv "$work/$name.tar.gz.partial" "$work/$name.tar.gz"
    fi
    printf '%s  %s\n' "$hash" "$work/$name.tar.gz" | shasum -a 256 -c -
    if [ ! -d "$work/$name" ]; then
        unpacked="$(mktemp -d "$work/$name.XXXXXX")"
        tar -xzf "$work/$name.tar.gz" --strip-components=1 -C "$unpacked"
        mv "$unpacked" "$work/$name"
    fi
}

fetch openssl \
    https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz \
    809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
fetch webp https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz \
    e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564

for arch in arm64 x86_64; do
    arch_prefix="$work/install-$arch"
    mkdir -p "$work/openssl-$arch"
    (
        cd "$work/openssl-$arch"
        export CC=clang
        perl "$work/openssl/Configure" "darwin64-$arch-cc" \
            --prefix="$arch_prefix" --libdir=lib --openssldir=/etc/ssl \
            shared no-apps no-tests no-docs no-legacy \
            "-mmacosx-version-min=$deployment_target"
        make -s -j4
        make -s install_sw
    )
done

# OpenSSL selects generated definitions per slice. Verify the common header
# set matches before reusing it for the universal application build.
diff -qr "$work/install-arm64/include" "$work/install-x86_64/include"
cp -R "$work/install-arm64/include/." "$prefix/include/"
for library in ssl crypto; do
    file="lib$library.3.dylib"
    lipo -create "$work/install-arm64/lib/$file" "$work/install-x86_64/lib/$file" \
        -output "$prefix/lib/$file"
    install_name_tool -id "@rpath/$file" "$prefix/lib/$file"
    ln -sfn "$file" "$prefix/lib/lib$library.dylib"
done
ssl="$prefix/lib/libssl.3.dylib"
otool -L "$ssl" |
    sed -n -E 's|^[[:space:]]+(/.+/libcrypto[.]3[.]dylib) [(]compatibility version .*|\1|p' |
    sort -u | while IFS= read -r path; do
        install_name_tool -change "$path" "@loader_path/libcrypto.3.dylib" "$ssl"
    done
test "$(otool -L "$ssl" | grep -c '@loader_path/libcrypto[.]3[.]dylib')" -eq 2
cp "$work/openssl/LICENSE.txt" "$prefix/licenses/OpenSSL.txt"

# WebP's SIMD flags are architecture-specific, so build each slice with its
# native settings and merge the libraries afterwards.
for arch in arm64 x86_64; do
    webp_prefix="$work/webp-install-$arch"
    cmake -S "$work/webp" -B "$work/webp-build-$arch" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$webp_prefix" \
        -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET="$deployment_target" \
        -DBUILD_SHARED_LIBS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF \
        -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_EXTRAS=OFF -DWEBP_BUILD_GIF2WEBP=OFF \
        -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF \
        -DWEBP_BUILD_WEBPMUX=OFF
    cmake --build "$work/webp-build-$arch" --parallel 4
    cmake --install "$work/webp-build-$arch"
done
cp -R "$work/webp-install-arm64/include/." "$prefix/include/"
cp -R "$work/webp-install-arm64/share" "$prefix/"
for library in "$work"/webp-install-arm64/lib/*.a; do
    name="$(basename "$library")"
    lipo -create "$library" "$work/webp-install-x86_64/lib/$name" -output "$prefix/lib/$name"
done
cp "$work/webp/COPYING" "$prefix/licenses/WebP.txt"
cp "$work/webp/PATENTS" "$prefix/licenses/WebP-PATENTS.txt"

if [ -n "${GITHUB_ENV:-}" ]; then
    printf 'MUGGYRINO_MAC_RUNTIME=%s\n' "$prefix" >> "$GITHUB_ENV"
fi
echo "Universal macOS runtime: $prefix"
