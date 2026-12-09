#!/bin/bash
# Desktop: builds afsample for the Frame (aarch64) against the frame-build sysroot.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
clang --target=aarch64-unknown-linux-gnu --sysroot="$HOME/frame-build/sysroot" -fuse-ld=lld -O2 -Wall \
  -o "$HERE/afsample-aarch64" "$HERE/afsample.c"
echo "built $HERE/afsample-aarch64"
