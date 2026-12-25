#!/bin/bash
# Checks a staged Linux PC package (pc/stage-bundle.sh): every library a file in it needs is in its lib/
# or on pc/host-libs.allow, the program takes Qt from its own lib/, and it starts.
#   pc/check-bundle.sh <package dir> [allowlist]
set -euo pipefail
OUT="$(cd "${1:?usage: pc/check-bundle.sh <package dir> [allowlist]}" && pwd)"
HERE="$(cd "$(dirname "$0")" && pwd)"
ALLOW="${2:-$HERE/host-libs.allow}"
mapfile -t PATS < <(sed -e 's/#.*//' -e 's/[[:space:]]//g' "$ALLOW" | grep .)
allowed() { local p; for p in "${PATS[@]}"; do [[ "$1" == $p ]] && return 0; done; return 1; }
bad=0
while IFS= read -r -d '' f; do
    [ "$(head -c 4 "$f" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || continue
    for s in $(objdump -p "$f" | awk '$1 == "NEEDED" { print $2 }'); do
        [ -e "$OUT/lib/$s" ] || allowed "$s" || { echo "${f#"$OUT"/} needs $s: not carried, not on the list"; bad=1; }
    done
done < <(find "$OUT" -type f -print0)
# Qt from the package, not from the machine this runs on (which has the same Qt installed)
while read -r name _ path _; do
    case "$name" in libQt6*|libicu*)
        case "$path" in "$OUT"/lib/*) ;; *) echo "$name comes from $path"; bad=1 ;; esac ;;
    esac
done < <(ldd "$OUT/azahar")
[ "$bad" = 0 ] || exit 1
# nothing carried may have a RUNPATH: LD_LIBRARY_PATH would be read before it
while IFS= read -r -d '' f; do
    [ "$(head -c 4 "$f" | od -An -tx1 | tr -d ' \n')" = 7f454c46 ] || continue
    if readelf -d "$f" | grep -q '(RUNPATH)'; then echo "${f#"$OUT"/} has a RUNPATH"; exit 1; fi
done < <(find "$OUT" -type f -print0)
# It starts, with nothing of Qt's in the environment and no sound, also when LD_LIBRARY_PATH names the
# system's folders (as Steam's does).
HOME_TMP="$(mktemp -d)"
run() {
    (cd / && env -i HOME="$HOME_TMP" QT_QPA_PLATFORM=offscreen SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy \
        ALSOFT_DRIVERS=null "$@")
}
SYS_DIRS="$(ldconfig -p | awk '/x86-64/ { print $NF }' | xargs -r -n1 dirname | sort -u | tr '\n' ':')"
out="$(run "$OUT/azahar" -v 2>&1)" || { echo "$out" | tail -20; echo "the program did not start"; exit 1; }
echo "$out" | tail -1
out="$(run env LD_LIBRARY_PATH="$SYS_DIRS" "$OUT/azahar" -v 2>&1)" \
    || { echo "$out" | tail -20; echo "the program did not start with LD_LIBRARY_PATH=$SYS_DIRS"; exit 1; }
# The window: still up when it is stopped after 15 seconds (137), its platform plugin loaded from the
# package (so qt.conf was read).
rc=0
out="$(run env QT_DEBUG_PLUGINS=1 QT_FORCE_STDERR_LOGGING=1 LD_LIBRARY_PATH="$SYS_DIRS" timeout -s KILL 15 "$OUT/azahar" 2>&1)" || rc=$?
rm -rf "$HOME_TMP"
[ "$rc" = 137 ] || { echo "$out" | grep -v 'qt.core' | tail -20; echo "the window did not stay up (exit $rc)"; exit 1; }
echo "$out" | grep -q "$OUT/plugins/platforms/" || { echo "$out" | tail -20; echo "the platform plugin was not loaded from the package"; exit 1; }
if echo "$out" | grep 'loaded library' | grep -E 'libQt6|libicu' | grep -v "$OUT/"; then echo "Qt loaded from outside the package"; exit 1; fi
# the oldest glibc and libstdc++ the package starts on
need() { find "$OUT" -type f -exec objdump -T {} + 2> /dev/null | grep -oE "$1[0-9.]+" | sort -V -u | tail -1; }
echo "needs $(need 'GLIBC_2\.') and $(need 'GLIBCXX_3\.4\.') or later"
echo "bundle ok: $(ls "$OUT/lib" | wc -l) libraries, $(find "$OUT/plugins" -name '*.so' | wc -l) plugins, $(du -sh "$OUT" | cut -f1)"
