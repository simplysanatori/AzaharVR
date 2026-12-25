#!/bin/bash
# Gives the Linux PC package a Qt of its own, so that it starts whatever Qt the player's system has: lib/
# (the Qt libraries, ICU and whatever else pc/host-libs.allow does not list), plugins/ (the Qt plugins),
# qt.conf (Qt's prefix is the package's folder) and licenses/. Runs where the program was built, after
# the build; the Qt is the one it was built against.
#   pc/stage-bundle.sh <package dir with azahar in it> [allowlist]
# QT_LIBS and QT_PLUGINS name Qt's folders when they aren't found (the program's own libQt6Core, and
# qtpaths6 or qmake6). Needs objdump, readelf, ldconfig and patchelf; the release
# build image has no patchelf of its own, so the one inside its linuxdeploy is used (PATCHELF names another).
#
# The Frame package's steam-frame/portable/stage-bundle.sh is the model. Different here: the plugins a
# desktop needs (the GL integrations for the OpenGL renderer, the Wayland decorations), the list of
# system libraries, and the licence texts, which come from the build machine's packages.
set -euo pipefail
OUT="$(cd "${1:?usage: pc/stage-bundle.sh <package dir> [allowlist]}" && pwd)"
HERE="$(cd "$(dirname "$0")" && pwd)"
ALLOW="${2:-$HERE/host-libs.allow}"
BIN="$OUT/azahar"
for t in objdump readelf strip ldconfig ldd; do
    command -v "$t" > /dev/null || { echo "missing tool: $t"; exit 1; }
done
PATCHELF="${PATCHELF:-$(command -v patchelf || true)}"
if [ -z "$PATCHELF" ] && [ -x /linuxdeploy-x86_64.AppImage ]; then
    PE_TMP="$(mktemp -d)"
    (cd "$PE_TMP" && /linuxdeploy-x86_64.AppImage --appimage-extract > /dev/null)
    PATCHELF="$PE_TMP/squashfs-root/usr/bin/patchelf"
fi
[ -n "$PATCHELF" ] && "$PATCHELF" --version > /dev/null || { echo "missing tool: patchelf (PATCHELF)"; exit 1; }
[ -f "$BIN" ] || { echo "no program at $BIN"; exit 1; }
mapfile -t PATS < <(sed -e 's/#.*//' -e 's/[[:space:]]//g' "$ALLOW" | grep .)
allowed() { local p; for p in "${PATS[@]}"; do [[ "$1" == $p ]] && return 0; done; return 1; }

QTLIB="${QT_LIBS:-$(ldd "$BIN" | awk '$1 == "libQt6Core.so.6" { print $3 }' | xargs -r dirname)}"
[ -n "$QTLIB" ] && [ -f "$QTLIB/libQt6Core.so.6" ] || { echo "no Qt libraries found (QT_LIBS)"; exit 1; }
QTPLUG="${QT_PLUGINS:-}"
if [ -z "$QTPLUG" ]; then
    for q in qtpaths6 qmake6 "$QTLIB/qt6/bin/qtpaths" "$QTLIB/qt6/bin/qmake"; do
        command -v "$q" > /dev/null || continue
        QTPLUG="$("$q" -query QT_INSTALL_PLUGINS 2> /dev/null || true)"
        [ -d "$QTPLUG/platforms" ] && break
        QTPLUG=""
    done
fi
[ -n "$QTPLUG" ] || for d in "$QTLIB/qt6/plugins" "$QTLIB/../plugins" /usr/lib/qt6/plugins; do
    [ -d "$d/platforms" ] && { QTPLUG="$d"; break; }
done
[ -n "$QTPLUG" ] && [ -d "$QTPLUG/platforms" ] || { echo "no Qt plugins found (QT_PLUGINS)"; exit 1; }
echo "Qt libraries: $QTLIB"
echo "Qt plugins:   $QTPLUG"

# without the symbol table, the same as the Frame package: 4 MB less to download
strip "$BIN"

rm -rf "$OUT/lib" "$OUT/plugins" "$OUT/licenses" "$OUT/qt.conf"
mkdir -p "$OUT/lib" "$OUT/plugins" "$OUT/licenses"
cat > "$OUT/qt.conf" << 'CONF'
; Azahar VR: its own Qt (pc/stage-bundle.sh), never the system's
[Paths]
Prefix = .
Libraries = lib
Plugins = plugins
CONF

# The plugins: the platforms a desktop runs (xcb, Wayland; offscreen for the tests), their GL and shell
# integrations and window decorations, image formats, icon engines, input methods, and the desktop
# portal's file dialogs.
echo "== plugins"
for d in platforms xcbglintegrations wayland-shell-integration wayland-graphics-integration-client \
         wayland-decoration-client imageformats iconengines platforminputcontexts platformthemes; do
    [ -d "$QTPLUG/$d" ] && cp -rL "$QTPLUG/$d" "$OUT/plugins/"
done
find "$OUT/plugins/platforms" -name '*.so' ! -name 'libqxcb.so' ! -name 'libqwayland*.so' \
    ! -name 'libqoffscreen.so' -delete
# the GTK theme needs GTK 3, which a KDE desktop may not have, and would bring it all along
find "$OUT/plugins/platformthemes" -name '*.so' ! -name 'libqxdgdesktopportal.so' -delete 2> /dev/null || true
find "$OUT/plugins/wayland-shell-integration" -name '*.so' ! -name 'libxdg-shell.so' -delete 2> /dev/null || true
# what Qt itself ships and the program can meet: no PDF, TIFF or other readers that bring a library
# family along, no input methods from outside Qt
find "$OUT/plugins/imageformats" -name '*.so' ! -name 'libqjpeg.so' ! -name 'libqsvg.so' ! -name 'libqgif.so' \
    ! -name 'libqico.so' -delete 2> /dev/null || true
find "$OUT/plugins/platforminputcontexts" -name '*.so' ! -name 'libcomposeplatforminputcontextplugin.so' \
    ! -name 'libibusplatforminputcontextplugin.so' -delete 2> /dev/null || true
# No Qt Multimedia: its FFmpeg and GStreamer backends need the system's FFmpeg or GStreamer in the versions
# of the build machine, and it alone brings 33 more libraries. The program is built without it
# (ENABLE_QT_CAMERA=OFF in pc/build-linux.sh), so the 3DS camera has Blank and Still Image only.
if objdump -p "$BIN" | grep -q 'NEEDED.*libQt6Multimedia'; then
    echo "the program needs Qt Multimedia: build it with -DENABLE_QT_CAMERA=OFF"; exit 1
fi
for d in "$OUT"/plugins/*/; do echo "  ${d#"$OUT"/}: $(cd "$d" && ls | tr '\n' ' ')"; done
FROM_SYSTEM=()
while IFS= read -r f; do FROM_SYSTEM+=("$(readlink -f "$QTPLUG/$f")"); done < <(cd "$OUT/plugins" && find . -type f -name '*.so')

echo "== libraries"
LDC="$(ldconfig -p)"
# every library the program, the plugins and the carried libraries need, until nothing new comes in
while :; do
    added=0
    while IFS= read -r -d '' f; do
        [ "$(head -c 4 "$f" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || continue
        for s in $(objdump -p "$f" | awk '$1 == "NEEDED" { print $2 }'); do
            [ -e "$OUT/lib/$s" ] && continue
            allowed "$s" && continue
            if [ -e "$QTLIB/$s" ]; then
                p="$QTLIB/$s"
            else
                p="$(awk -v s="$s" '$1 == s && /x86-64/ { print $NF; exit }' <<< "$LDC")"
                # (a library in a folder of its own, found through the search path of the one that needs it)
                [ -n "$p" ] || p="$(ldd "$f" 2> /dev/null | awk -v s="$s" '$1 == s && $3 ~ /^\// { print $3; exit }')"
                [ -n "$p" ] || { echo "${f#"$OUT"/} needs $s: not on this machine, not on the list"; exit 1; }
            fi
            cp -L "$p" "$OUT/lib/$s"
            chmod 755 "$OUT/lib/$s"
            FROM_SYSTEM+=("$(readlink -f "$p")")
            added=1
        done
    done < <({ printf '%s\0' "$BIN"; find "$OUT/lib" "$OUT/plugins" -type f -print0; })
    [ "$added" = 1 ] || break
done

# Search paths: the program is linked with an RPATH of $ORIGIN/lib (src/citra_meta/CMakeLists.txt);
# libraries find their neighbours, plugins lib/ two folders up. All of them the old kind (RPATH, not
# RUNPATH): it is read before LD_LIBRARY_PATH, which Steam sets to the system's folders for every program
# it starts, and the system's Qt is there. (No strip after this: strip after patchelf can damage a file.)
readelf -d "$BIN" | grep -q '(RPATH).*\[\$ORIGIN/lib\]' || { echo "the program has no RPATH of \$ORIGIN/lib"; exit 1; }
for f in "$OUT"/lib/*; do
    "$PATCHELF" --remove-rpath "$f"
    "$PATCHELF" --force-rpath --set-rpath '$ORIGIN' "$f"
done
while IFS= read -r -d '' f; do
    [ "$(head -c 4 "$f" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || continue
    "$PATCHELF" --remove-rpath "$f"
    "$PATCHELF" --force-rpath --set-rpath '$ORIGIN/../../lib' "$f"
done < <(find "$OUT/plugins" -type f -name '*.so' -print0)
[ -z "${PE_TMP:-}" ] || rm -rf "$PE_TMP"

# The licence texts: Qt's and ICU's from this tree, and for every carried library the copyright file of
# the package it came from (a Debian or Ubuntu build machine has them in /usr/share/doc).
echo "== licences"
for f in Qt-LGPL-3.0.txt Qt-GPL-3.0.txt ICU-LICENSE.txt; do
    cp "$HERE/../steam-frame/portable/licenses/$f" "$OUT/licenses/$f"
done
if command -v dpkg-query > /dev/null; then
    : > "$OUT/licenses/PACKAGES.txt"
    for p in $(printf '%s\n' "${FROM_SYSTEM[@]}" | sort -u); do
        pkg="$(dpkg-query -S "$p" 2> /dev/null | head -1 | cut -d: -f1)"
        [ -n "$pkg" ] || { echo "$(basename "$p"): no package owns it, so no licence text"; exit 1; }
        ver="$(dpkg-query -W -f '${Version}' "$pkg")"
        echo "$(basename "$p")  $pkg $ver" >> "$OUT/licenses/PACKAGES.txt"
        [ -f "/usr/share/doc/$pkg/copyright" ] || { echo "$pkg has no copyright file"; exit 1; }
        cp "/usr/share/doc/$pkg/copyright" "$OUT/licenses/$pkg.copyright.txt"
    done
    echo "  $(wc -l < "$OUT/licenses/PACKAGES.txt") libraries from $(ls "$OUT/licenses" | grep -c 'copyright.txt$') packages"
else
    echo "no dpkg here: licenses/ has Qt's and ICU's only"
    [ -n "${ALLOW_NO_PACKAGE_LICENCES:-}" ] || exit 1
fi

echo "  lib/: $(ls "$OUT/lib" | wc -l) files"
echo "staged $OUT ($(du -sh "$OUT" | cut -f1))"
