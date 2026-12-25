#!/bin/bash
# Packages a finished build for the Releases page, into an output folder outside the repository:
#   azaharframe-<version>-linux-arm64.tar.gz            what Frametanium installs (install.sh and uninstall.sh at the top)
#   azaharframe-<version>-framedrop-linux-arm64.zip     what FrameDrop installs (run.sh at the top)
#   azaharframe.framedrop.json                          FrameDrop's manifest: the zip's release url and sha256
#   SHA256SUMS                                          of the three
# The tarball holds the stripped emulator (azahar), the launch wrapper, and at the top
# level install.sh and uninstall.sh, plus the art in art/ (Steam library art, the
# icon in four sizes, and logo.png and icon.png, which the program itself shows in VR and in its window), and the
# texture pack converter is part of the program (astcenc is linked in; its licence ships in licenses/), so the unpacked archive installs itself
# (this is how Frametanium runs it).  Files are packed by name, so settings, saves, keys,
# logs and game files cannot end up in it.  The zip is the same files plus run.sh (framedrop-run.sh).
#   steam-frame/release/make-release.sh [version [build-dir [out-dir]]]
# The version defaults to 1.2.1.  The build directory defaults to <repo>/build/bin/Release
# (AZAHARFRAME_BUILD names it as well).  The output folder defaults to ~/Games/AzaharFrame/release-out
# (AZAHARFRAME_OUT names it as well) and must not be inside the repository.
# It refuses to package a program that has a home folder path ("/home/...") inside it: such a build names
# the machine it was made on.  Build with steam-frame/build.sh, which maps the paths away.
# Needs no headset and no Steam.  Then check the result with steam-frame/privacy-check.sh and test-release.sh.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SF=$(cd "$HERE/.." && pwd)
REPO=$(cd "$SF/.." && pwd)
VERSION=${1:-1.2.1}
BUILD=${2:-${AZAHARFRAME_BUILD:-$REPO/build/bin/Release}}
OUT=${3:-${AZAHARFRAME_OUT:-$HOME/Games/AzaharFrame/release-out}}
OUT=$(readlink -m "$OUT")
case "$OUT/" in "$REPO"/*) echo "the output folder $OUT is inside the repository; name one outside it" >&2; exit 1 ;; esac
mkdir -p "$OUT"
[ -x "$BUILD/azahar" ] || { echo "no azahar program in $BUILD (run steam-frame/build.sh first)" >&2; exit 1; }
for f in "$SF/art/portrait.png" "$SF/art/wide.png" "$SF/art/hero.png" "$SF/art/logo.png" "$SF/art/icon.png" "$SF/art/icon-64.png" "$SF/art/icon-128.png" "$SF/art/icon-256.png" "$SF/azaharframe.sh" "$SF/install.sh" "$SF/uninstall.sh" "$SF/framedrop-run.sh" "$SF/release/make-framedrop-zip.py" "$REPO/LICENSE.txt" "$REPO/THIRD_PARTY_NOTICES.md" "$REPO/src/frame_xr/menu/licenses/GoogleSansFlex-OFL.txt" "$REPO/src/frame_xr/menu/licenses/MaterialSymbols-LICENSE.txt"; do
  [ -f "$f" ] || { echo "missing $f" >&2; exit 1; }
done

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
strip --strip-unneeded -o "$STAGE/azahar" "$BUILD/azahar"
# A program built with absolute paths carries the builder's home folder in its assertions and debug strings.
if HOMES=$(strings -a "$STAGE/azahar" | grep -F '/home/' | sort -u | head -n 5) && [ -n "$HOMES" ]; then
  echo "refusing to package $BUILD/azahar: it has /home/ paths inside it, for example:" >&2
  echo "$HOMES" | cut -c1-120 | sed 's/^/  /' >&2
  echo "Build it with steam-frame/build.sh, which maps the checkout and build folders out of the paths (-ffile-prefix-map)." >&2
  exit 1
fi
# AzaharFrame crashreport: the unstripped program's symbols to Sentry, only when SENTRY_AUTH_TOKEN is set
# (with SENTRY_ORG and SENTRY_PROJECT, or the CLI's defaults); a failed upload does not stop the release.
if [ -n "${SENTRY_AUTH_TOKEN:-}" ]; then
  "$HERE/upload-symbols.sh" "$BUILD/azahar" || echo "warning: the symbols were not uploaded to Sentry" >&2
fi
cp "$SF/azaharframe.sh" "$SF/install.sh" "$SF/uninstall.sh" "$STAGE/"
cp "$REPO/LICENSE.txt" "$REPO/THIRD_PARTY_NOTICES.md" "$STAGE/"
# the in-game menu's font (OFL) and icons (Apache 2.0), embedded in the program
mkdir -p "$STAGE/licenses"
cp "$REPO/src/frame_xr/menu/licenses/GoogleSansFlex-OFL.txt" "$REPO/src/frame_xr/menu/licenses/MaterialSymbols-LICENSE.txt" "$STAGE/licenses/"
mkdir -p "$STAGE/art"
cp "$SF/art/portrait.png" "$SF/art/wide.png" "$SF/art/hero.png" "$SF/art/logo.png" "$SF/art/icon.png" "$SF/art/icon-64.png" "$SF/art/icon-128.png" "$SF/art/icon-256.png" "$STAGE/art/"
if [ -d "$SF/shaders" ]; then
  mkdir -p "$STAGE/shaders"
  cp "$SF/shaders/"*.slang "$SF/shaders/"*.slangp "$STAGE/shaders/"
fi
mkdir -p "$STAGE/tools"
# AzaharFrame cppconv: astcenc (Apache-2.0) is linked into the program; its licence ships with it
ASTCLIC=$SF/../externals/astcenc/LICENSE.txt
[ -f "$ASTCLIC" ] || { echo "make-release: $ASTCLIC is missing (git submodule update --init externals/astcenc)" >&2; exit 1; }
mkdir -p "$STAGE/licenses"; cp "$ASTCLIC" "$STAGE/licenses/astcenc-LICENSE.txt"
# the DS, GBA and Game Boy cores (linked into the program) and the parts they carry
cp "$SF"/portable/licenses/{melonDS,gba-ds,mGBA,picojson}-*.txt "$STAGE/licenses/"
"$SF/tools/fetch-7zip.sh" "$STAGE/tools" "$STAGE/licenses" # 7zz: the fallback extractor (pinned, sha256 checked)
chmod +x "$STAGE/azahar" "$STAGE/azaharframe.sh" "$STAGE/install.sh" "$STAGE/uninstall.sh"
echo "$VERSION" > "$STAGE/VERSION"
FILES="azahar azaharframe.sh install.sh uninstall.sh VERSION LICENSE.txt THIRD_PARTY_NOTICES.md licenses art tools"
[ -d "$STAGE/shaders" ] && FILES="$FILES shaders"
# the program's own Qt and libraries (portable.sh; steam-frame/build-portable.sh)
. "$HERE/portable.sh"
portable_stage "$STAGE"
FILES="$FILES $PORTABLE_FILES"

NAME=azaharframe-$VERSION-linux-arm64.tar.gz
ZIP=azaharframe-$VERSION-framedrop-linux-arm64.zip
tar --owner=0 --group=0 --numeric-owner --sort=name -cf - -C "$STAGE" $FILES | gzip -n > "$OUT/$NAME"
portable_verify "$OUT/$NAME"
python3 -I "$HERE/make-framedrop-zip.py" "$OUT/$NAME" --version "$VERSION" --out "$OUT" --run-sh "$SF/framedrop-run.sh" > /dev/null
(cd "$OUT" && sha256sum "$NAME" "$ZIP" azaharframe.framedrop.json | tee SHA256SUMS)
echo "wrote $OUT/$NAME, $OUT/$ZIP, $OUT/azaharframe.framedrop.json and $OUT/SHA256SUMS"
