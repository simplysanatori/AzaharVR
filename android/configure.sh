#!/usr/bin/env bash
# Configures the Android build of libazahar_quest.so (arm64-v8a) for android/build-apk.sh.
#   android/configure.sh [more CMake arguments]
# AZAHAR_ANDROID_FLAVOR: quest (default) or xrelite; AZAHAR_RELEASE=1: as a release is built.
# Needs the NDK (r28c), Qt for Android arm64-v8a and the same Qt for this machine (QT_HOST_PATH).
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
FLAVOR="${AZAHAR_ANDROID_FLAVOR:-quest}"
case "$FLAVOR" in
    quest) PLATFORM=android-32 ;;
    xrelite) PLATFORM=android-29 ;;
    *) echo "error: unknown AZAHAR_ANDROID_FLAVOR: $FLAVOR" >&2; exit 1 ;;
esac
BUILD_DIR="${AZAHAR_QUEST_BUILD_DIR:-/tmp/azahar-$FLAVOR-build}"
NDK_DIR="${ANDROID_NDK_ROOT:-$HOME/Android/android-ndk-r28c}"
QT_ANDROID="${QT_ANDROID_ROOT:-$HOME/Android/Qt/6.12.0/android_arm64_v8a}"
HOST_QT="${QT_HOST_PATH:-/usr}"

cmake -S "$ROOT_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK_DIR/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM="$PLATFORM" -DANDROID_STL=c++_shared \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$QT_ANDROID" -DCMAKE_FIND_ROOT_PATH="$QT_ANDROID" \
    -DQT_HOST_PATH="$HOST_QT" -DQT_HOST_PATH_CMAKE_DIR="$HOST_QT/lib/cmake" \
    -DAZAHARVR_QUEST=ON -DAZAHARVR_PC=OFF \
    -DAZAHARFRAME_RELEASE="$([[ -n "${AZAHAR_RELEASE:-}" ]] && echo ON || echo OFF)" \
    -DENABLE_QT=ON -DENABLE_FRAME_XR=ON -DENABLE_ALT_CORES=ON -DENABLE_VULKAN=ON \
    -DENABLE_CUBEB=ON -DENABLE_OPENGL=OFF -DENABLE_SDL2=OFF -DENABLE_OPENAL=OFF \
    -DENABLE_LIBUSB=OFF -DENABLE_FFMPEG=OFF -DENABLE_TESTS=OFF -DENABLE_ROOM=OFF \
    -DENABLE_WEB_SERVICE=OFF -DENABLE_DISCORD_RPC=OFF -DENABLE_QT_TRANSLATION=OFF \
    -DENABLE_QT_UPDATE_CHECKER=OFF -DENABLE_LTO=OFF -DENABLE_MICROPROFILE=OFF \
    -DENABLE_NATIVE_OPTIMIZATION=OFF -DCITRA_WARNINGS_AS_ERRORS=OFF \
    "$@"
