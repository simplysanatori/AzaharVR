#!/usr/bin/env bash
# Builds Igor Pavlov's official 7-Zip command line (7zz) from its source with the NDK. The ready-made
# linux-arm64 program calls set_robust_list, which Android kills an app's programs for (SIGSYS).
# Pinned version and sha256; the program is cached.
#   android/build-7zip.sh <dest file> [<dest licenses dir>]
set -euo pipefail
VERSION=26.06
FILE=7z2606-src.tar.xz
URL=https://github.com/ip7z/7zip/releases/download/$VERSION/$FILE
SHA256=a4e374c8f864f51df48c2cfd0e1413ec3b2ea030deae852d6a655402ebb61ac4
DEST=${1:?usage: build-7zip.sh <dest file> [<licenses dir>]}
LIC=${2:-}
NDK_DIR="${ANDROID_NDK_ROOT:-$HOME/Android/android-ndk-r28c}"
BIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/bin"
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/azahar-quest-7zip/$VERSION-$(basename "$NDK_DIR")"
mkdir -p "$CACHE" "$(dirname "$DEST")"
if [[ ! -f "$CACHE/7zz" || ! -f "$CACHE/License.txt" ]]; then
    T=$(mktemp -d)
    trap 'rm -rf "$T"' EXIT
    curl -fsSL --retry 3 --max-time 300 -o "$T/$FILE" "$URL"
    [[ "$(sha256sum "$T/$FILE" | cut -d' ' -f1)" == "$SHA256" ]] ||
        { echo "build-7zip: $FILE does not match the pinned sha256" >&2; exit 1; }
    mkdir "$T/src"
    tar -xf "$T/$FILE" -C "$T/src"
    (cd "$T/src/CPP/7zip/Bundles/Alone2" && make -j"$(nproc)" -f ../../cmpl_clang_arm64.mak \
        CC="$BIN/aarch64-linux-android29-clang" CXX="$BIN/aarch64-linux-android29-clang++" \
        USE_ASM= LIB2= LDFLAGS_STATIC="-DNDEBUG -static-libstdc++ -Wl,-z,max-page-size=16384") \
        > "$T/build.log" 2>&1 || { tail -20 "$T/build.log" >&2; exit 1; }
    "$BIN/llvm-strip" "$T/src/CPP/7zip/Bundles/Alone2/b/c_arm64/7zz"
    cp "$T/src/DOC/License.txt" "$CACHE/License.txt"
    cp "$T/src/CPP/7zip/Bundles/Alone2/b/c_arm64/7zz" "$CACHE/7zz"
fi
install -m 755 "$CACHE/7zz" "$DEST"
if [[ -n "$LIC" ]]; then
    mkdir -p "$LIC"
    install -m 644 "$CACHE/License.txt" "$LIC/7zip-License.txt"
fi
echo "7-Zip $VERSION: $DEST"
