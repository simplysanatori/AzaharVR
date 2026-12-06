#!/bin/bash
# Installs Azahar for Frame on the Steam Frame: copies the emulator, the launch wrapper and
# the helper scripts to ~/Games/AzaharFrame/app and adds an "Azahar for Frame" entry to the
# Steam library, set to 120 Hz in SteamVR.  Safe to run again: it updates the same entry
# and leaves your games, saves, keys and settings alone.
#   steam-frame/install.sh [--dry-run] [azaharframe-*-linux-arm64.tar.gz]
# Without an argument it installs the folder it is in when that is an unpacked release
# (the tarball carries this script at its top level, which is how Frametanium runs it),
# else the newest tarball in steam-frame/release/, else the build in build/bin/Release/.
# --dry-run prints every file it would copy and every Steam / SteamVR call it would make
# (with the JavaScript for Steam's debugging port) and changes nothing.
# It never asks a question.  When Steam cannot be reached it installs the files, says
# that the Steam entry was skipped and exits 0; run it again with Steam up.
#
# For a trial install (checks, packaging) these environment variables redirect it:
#   AZAHARFRAME_APP=DIR        where the program goes (default ~/Games/AzaharFrame/app)
#   AZAHARFRAME_HOME=DIR       the data folder (default ~/.local/share/AzaharFrame)
#   AZAHARFRAME_BUILD=DIR      the build to install from a checkout (default <repo>/build/bin/Release)
#   AZAHARFRAME_SKIP_STEAM=1   leave Steam's library and SteamVR's settings alone
#   AZAHARFRAME_DRY_RUN=1      the same as --dry-run
#   AZAHARFRAME_CEF_PORT=N     Steam's debugging port (default 8080), for a stand-in Steam
#   AZAHARFRAME_VRCMD=FILE     SteamVR's vrcmd (default /opt/steamvr/bin/linuxarm64/vrcmd), for a stand-in
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
DEST=${AZAHARFRAME_APP:-$HOME/Games/AzaharFrame/app}
DATA=${AZAHARFRAME_HOME:-$HOME/.local/share/AzaharFrame}
SKIP_STEAM=${AZAHARFRAME_SKIP_STEAM:-}
NAME="Azahar for Frame"
VRCMD=${AZAHARFRAME_VRCMD:-/opt/steamvr/bin/linuxarm64/vrcmd}
DRY=${AZAHARFRAME_DRY_RUN:-}
case "$1" in -h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;; esac
if [ "$1" = --dry-run ]; then DRY=1; shift; fi
if [ "$DRY" = 0 ]; then DRY=; fi

# In a dry run these print instead of acting.  `act` runs (or prints) one command line,
# `put SRC DST` puts a file in place in one step (in case it is in use).
act() { if [ -n "$DRY" ]; then echo "[dry run] would run: $*"; else "$@"; fi; }
put() {
  if [ -n "$DRY" ]; then echo "[dry run] would copy $1 -> $2"; else cp "$1" "$2.new" && mv "$2.new" "$2"; fi
}
# cef_art APPID ARTDIR: the art step (portrait, hero, logo, wide, icon), done by the program itself
# (azahar --frame-steam-art).  A dry run runs the release's program with --dry-run, which lists each
# Steam call and does not connect.
cef_art() {
  if [ -n "$DRY" ]; then
    "$AZ" --frame-steam-art "$1" "$ART_SRC" --dry-run
    echo "[dry run]   (the icon would be read from $DEST/art/icon.png once the art is copied there)"
  else
    "$AZ" --frame-steam-art "$1" "$2"
  fi
}

TARBALL=$1
UNPACKED=
BUILD=
if [ -z "$TARBALL" ]; then
  if [ -x "$HERE/azahar" ] && [ -f "$HERE/azaharframe.sh" ]; then
    UNPACKED=$HERE                                         # an unpacked release (Frametanium)
  else
    TARBALL=$(ls "$HERE"/release/azaharframe-*-linux-arm64.tar.gz 2> /dev/null | sort -V | tail -1)
    if [ -z "$TARBALL" ]; then
      BUILD=${AZAHARFRAME_BUILD:-$HERE/../build/bin/Release}
      [ -x "$BUILD/azahar" ] || { echo "usage: $0 azaharframe-*-linux-arm64.tar.gz (from the Releases page), or build first with steam-frame/build.sh" >&2; exit 1; }
    fi
  fi
fi
[ -z "$TARBALL" ] || [ -f "$TARBALL" ] || { echo "no such file: $TARBALL" >&2; exit 1; }

if pgrep -f "^$DEST/azahar" > /dev/null 2>&1; then
  echo "Azahar for Frame is running. Quit it and run install.sh again." >&2
  exit 1
fi

[ -z "$DRY" ] || echo "[dry run] nothing below is done; HOME=$HOME DEST=$DEST DATA=$DATA"
act mkdir -p "$DEST" "$DATA/user"

FILES="azahar azaharframe.sh uninstall.sh install.sh VERSION LICENSE.txt THIRD_PARTY_NOTICES.md"
# The Steam library art (portrait, wide, hero, logo) and the icon in the sizes the dock and the
# window need; the program also reads art/logo.png (in-VR picker) and art/icon.png (window icon).
ARTFILES="portrait.png wide.png hero.png logo.png icon.png icon-64.png icon-128.png icon-256.png"
ART_SRC=
SRC_DIR=
if [ -n "$UNPACKED" ]; then
  echo "installing the unpacked release in $UNPACKED"
  ART_SRC=$UNPACKED/art
  SRC_DIR=$UNPACKED
  if [ "$(readlink -f "$UNPACKED")" != "$(readlink -f "$DEST")" ]; then
    for f in $FILES; do if [ -f "$UNPACKED/$f" ]; then put "$UNPACKED/$f" "$DEST/$f"; fi; done
    act mkdir -p "$DEST/art"
    for f in $ARTFILES; do if [ -f "$ART_SRC/$f" ]; then put "$ART_SRC/$f" "$DEST/art/$f"; else echo "warning: art/$f is not in the release"; fi; done
  else
    ART_SRC=$DEST/art
    SRC_DIR=$DEST
  fi
elif [ -n "$TARBALL" ]; then
  echo "installing $TARBALL"
  STAGE=$(mktemp -d)
  trap 'rm -rf "$STAGE"' EXIT
  tar -xzf "$TARBALL" -C "$STAGE"
  [ -x "$STAGE/azahar" ] || { echo "$TARBALL has no azahar program" >&2; exit 1; }
  ART_SRC=$STAGE/art
  SRC_DIR=$STAGE
  for f in $FILES; do if [ -f "$STAGE/$f" ]; then put "$STAGE/$f" "$DEST/$f"; fi; done
  act mkdir -p "$DEST/art"
  for f in $ARTFILES; do if [ -f "$ART_SRC/$f" ]; then put "$ART_SRC/$f" "$DEST/art/$f"; else echo "warning: art/$f is not in the release"; fi; done
else
  echo "installing the build in $BUILD"
  ART_SRC=$HERE/art
  SRC_DIR=$HERE
  if [ -n "$DRY" ]; then
    echo "[dry run] would copy $BUILD/azahar (stripped) -> $DEST/azahar"
  else
    strip --strip-unneeded -o "$DEST/azahar.new" "$BUILD/azahar" && mv "$DEST/azahar.new" "$DEST/azahar"
  fi
  for f in azaharframe.sh uninstall.sh install.sh; do put "$HERE/$f" "$DEST/$f"; done
  # AzaharFrame fixes11: write VERSION from the build itself (an old release's VERSION used to stay
  # and the install said "1.1.1 installed"): AZAHARFRAME_VERSION, else GIT_TAG in the build's
  # CMakeCache.txt, else the checkout's GIT-TAG file, else git describe, else "dev".
  BVER=${AZAHARFRAME_VERSION:-}
  BLDROOT=$(cd "$BUILD/../.." 2> /dev/null && pwd)
  if [ -z "$BVER" ] && [ -f "$BLDROOT/CMakeCache.txt" ]; then
    BVER=$(sed -n 's/^GIT_TAG:[A-Z]*=//p' "$BLDROOT/CMakeCache.txt" | head -n 1)
  fi
  if [ -z "$BVER" ] && [ -f "$HERE/../GIT-TAG" ]; then BVER=$(head -n 1 "$HERE/../GIT-TAG"); fi
  if [ -z "$BVER" ]; then BVER=$(git -C "$HERE" describe --tags --always --dirty 2> /dev/null); fi
  BVER=${BVER#v}
  [ -n "$BVER" ] && [ "$BVER" != "unknown" ] || BVER=dev
  if [ -n "$DRY" ]; then echo "[dry run] would write VERSION $BVER"; else echo "$BVER" > "$DEST/VERSION"; fi
  if [ -f "$HERE/../LICENSE.txt" ]; then put "$HERE/../LICENSE.txt" "$DEST/LICENSE.txt"; fi
  if [ -f "$HERE/../THIRD_PARTY_NOTICES.md" ]; then put "$HERE/../THIRD_PARTY_NOTICES.md" "$DEST/THIRD_PARTY_NOTICES.md"; fi
  act mkdir -p "$DEST/art"
  for f in $ARTFILES; do if [ -f "$ART_SRC/$f" ]; then put "$ART_SRC/$f" "$DEST/art/$f"; else echo "warning: art/$f is missing"; fi; done
fi
# The program that does the helper jobs below (Steam library entry and art, dock icon, controller
# models): the one being installed in a dry run, else the installed one.
if [ -n "$DRY" ]; then
  if [ -n "$UNPACKED" ]; then AZ=$UNPACKED/azahar; elif [ -n "$TARBALL" ]; then AZ=$STAGE/azahar; else AZ=$BUILD/azahar; fi
else
  AZ=$DEST/azahar
fi
# Files older releases installed and this one does not ship: removed (never one this release ships).
# $DATA/tools/af-ktxenc and $DATA/tools/src are the old on-device texture encoder build.
for f in steam-cef.py dock-icon.py tools/emerald3ds-build.py tools/frame-controller-models.py \
         tools/convert-texture-pack.sh tools/convert_texture_pack.py tools/build-astcenc.sh \
         tools/af-ktxenc.cpp tools/af-ktxenc; do
  if [ -e "$DEST/$f" ] && [ ! -e "$SRC_DIR/$f" ]; then act rm -f "$DEST/$f"; fi
done
case "$DATA" in
  "" | / | "$HOME" | "$HOME/") ;;
  *) if [ -d "$DATA/user" ]; then
       for f in tools/af-ktxenc tools/src; do
         if [ -e "$DATA/$f" ]; then act rm -rf "${DATA:?}/$f"; fi
       done
     fi ;;
esac
# Tools of the release: only 7zz, the fallback extractor (the texture pack converter is part of the
# program since AzaharFrame cppconv; the other helpers are azahar --frame-* modes).
TOOLFILES="7zz"
TOOLS_SRC=$SRC_DIR/tools
if [ "$(readlink -f "$TOOLS_SRC")" != "$(readlink -f "$DEST/tools")" ]; then
  act mkdir -p "$DEST/tools"
  for f in $TOOLFILES; do if [ -f "$TOOLS_SRC/$f" ]; then put "$TOOLS_SRC/$f" "$DEST/tools/$f"; fi; done
fi
for f in 7zz; do
  if [ -n "$DRY" ] || [ -f "$DEST/tools/$f" ]; then act chmod +x "$DEST/tools/$f"; fi
done
# The licences of the in-game menu's font and icons (THIRD_PARTY_NOTICES.md).
LICENSEFILES="GoogleSansFlex-OFL.txt MaterialSymbols-LICENSE.txt 7zip-License.txt astcenc-LICENSE.txt"
LICENSES_SRC=$SRC_DIR/licenses
[ -d "$LICENSES_SRC" ] || LICENSES_SRC=$HERE/../src/frame_xr/menu/licenses
if [ "$(readlink -f "$LICENSES_SRC")" != "$(readlink -f "$DEST/licenses")" ]; then
  act mkdir -p "$DEST/licenses"
  for f in $LICENSEFILES; do if [ -f "$LICENSES_SRC/$f" ]; then put "$LICENSES_SRC/$f" "$DEST/licenses/$f"; fi; done
  # the DS, GBA and Game Boy cores' licences
  for f in "$LICENSES_SRC"/melonDS-*.txt "$LICENSES_SRC"/gba-ds-*.txt "$LICENSES_SRC"/mGBA-*.txt; do
    if [ -f "$f" ]; then put "$f" "$DEST/licenses/$(basename "$f")"; fi
  done
fi
# The program's own Qt and libraries (a portable release): lib/, plugins/ and qt.conf beside the program.
# They replace the old ones as a whole (an old library must not stay), and a program installed without them
# (a local build) must not find the old qt.conf, which would send Qt to the plugins of another version.
if [ "$(readlink -f "$SRC_DIR")" != "$(readlink -f "$DEST")" ]; then
  if [ -d "$SRC_DIR/lib" ] && [ -f "$SRC_DIR/qt.conf" ]; then
    for t in lib plugins; do
      if [ -n "$DRY" ]; then
        echo "[dry run] would copy $SRC_DIR/$t -> $DEST/$t"
      else
        rm -rf "$DEST/$t.new" && cp -a "$SRC_DIR/$t" "$DEST/$t.new" && rm -rf "$DEST/$t" && mv "$DEST/$t.new" "$DEST/$t"
      fi
    done
    put "$SRC_DIR/qt.conf" "$DEST/qt.conf"
  else
    act rm -rf "$DEST/lib" "$DEST/plugins" "$DEST/qt.conf"
  fi
fi
act chmod +x "$DEST/azahar" "$DEST/azaharframe.sh" "$DEST/install.sh" "$DEST/uninstall.sh"

# The Steam Frame controllers drawn in VR (Show Controllers): converted from SteamVR's own models on
# this Frame (Valve's, so never shipped) into $DATA/user/frame-models (azahar --frame-controller-models).
# Without SteamVR the beams still show; azaharframe.sh tries again in the background on a later start.
MODELS=$DATA/user/frame-models
if [ -f "$MODELS/frame_controller_left.model" ] && [ -f "$MODELS/frame_controller_right.model" ]; then
  echo "controller models: already in $MODELS"
elif [ -d /opt/steamvr/drivers/frame_controller/resources/rendermodels ]; then
  act timeout 300 "$AZ" --frame-controller-models "$MODELS" ||
    echo "warning: the controller models could not be made (the beams still show)"
else
  echo "note: SteamVR's Frame controller models are not here; the controllers are not drawn in VR"
fi

# Starter RetroArch-compatible .slang / .slangp shaders (only copy missing files so user edits stay)
if [ -d "$SRC_DIR/shaders" ]; then
  SHADERS_DIR=$DATA/user/shaders
  act mkdir -p "$SHADERS_DIR"
  for sf in "$SRC_DIR/shaders/"*.slang "$SRC_DIR/shaders/"*.slangp; do
    [ -f "$sf" ] || continue
    base=$(basename "$sf")
    if [ ! -f "$SHADERS_DIR/$base" ]; then
      put "$sf" "$SHADERS_DIR/$base"
    fi
  done
fi

# A portable release carries its own Qt (lib/, found through the program's RUNPATH); a local build uses the system's Qt 6 and SDL2.
MISSING=$(ldd "$DEST/azahar" 2> /dev/null | grep 'not found' || true)
[ -z "$MISSING" ] || echo "warning: libraries the emulator needs are missing:
$MISSING"

APPID=none
STEAM_NOTE=
# Steam picks the appid itself when AddShortcut creates the entry; it is not crc32(Exe + AppName)
# (that is only what Steam computes for an entry read from shortcuts.vdf), so a dry run cannot
# know it.  It shows this placeholder (the smallest id a shortcut can have) in its place.
DRY_APPID=2147483648
# The shortcut calls are made by the program (azahar --frame-steam-shortcut), which JSON-encodes every
# name and path it puts into the JavaScript for Steam.  AddShortcut puts the quotes around the program
# and folder itself; the update call gives them to SetShortcutExe and SetShortcutStartDir.
SC=("$AZ" --frame-steam-shortcut)
if [ -n "$SKIP_STEAM" ]; then
  STEAM_NOTE="AZAHARFRAME_SKIP_STEAM is set: Steam and SteamVR were left alone."
elif [ -n "$DRY" ]; then
  echo "[dry run] Steam is not contacted; its debugging port (127.0.0.1:8080) is assumed reachable"
  echo "[dry run] would call Steam (CEF) to look for an existing entry:"
  "${SC[@]}" find "$NAME" --dry-run
  echo "[dry run] if '$NAME' exists it would be updated (applied to its appid):"
  "${SC[@]}" update "$DRY_APPID" "$DEST/azaharframe.sh" "$DEST" --dry-run
  echo "[dry run] otherwise it would be added:"
  "${SC[@]}" add "$NAME" "$DEST/azaharframe.sh" "$DEST" --dry-run
  APPID=$DRY_APPID
  echo "[dry run] the entry's appid would be whatever Steam assigns when it adds the entry (shown below as the placeholder $APPID)"
else
  EXISTING=$("${SC[@]}" find "$NAME" 2> /dev/null || echo 0)
  if [ -n "$EXISTING" ] && [ "$EXISTING" != "0" ]; then
    APPID=$EXISTING
    echo "Steam already has a '$NAME' entry (appid $APPID), updating it"
    "${SC[@]}" update "$APPID" "$DEST/azaharframe.sh" "$DEST" > /dev/null
  else
    APPID=$("${SC[@]}" add "$NAME" "$DEST/azaharframe.sh" "$DEST" 2> /dev/null || echo 0)
  fi
  case "$APPID" in '' | 0 | *[!0-9]*)
    echo "note: Steam did not return an appid for the entry, so the library entry, its art and the dock icon were skipped; run install.sh again with Steam up"
    APPID=none
    STEAM_NOTE="Steam was not reachable, so the library entry, its art and the dock icon were skipped. Run install.sh again with Steam up."
    ;;
  esac
fi

if [ "$APPID" != none ]; then
  # Library art: portrait, wide, hero, logo (SetCustomArtworkForApp) and the icon the library and
  # SteamVR's dock show (SetShortcutIcon, art/icon.png: a full-bleed 512 px square).  Set live
  # through Steam; run again to set it again.
  if [ -f "$ART_SRC/portrait.png" ]; then
    cef_art "$APPID" "$DEST/art" || echo "note: could not set the library art; run install.sh again with Steam up"
  else
    echo "warning: no art in the release ($ART_SRC/portrait.png), the library entry has no artwork"
  fi
  # SteamVR's dock and dashboard: the VR app's name and icon (an app manifest for steam.app.<appid>)
  # and the flat window's icon-theme PNGs and desktop file (azahar --frame-dock-icon).
  "$AZ" --frame-dock-icon install "$DEST" --appid "$APPID" --art "$ART_SRC" ${DRY:+--dry-run} ||
    echo "note: the dock icon was not set up (see above); run install.sh again"
  # 120 Hz, no throttling, no motion smoothing: the 3DS's 60 frames a second are
  # shown on every other refresh.  azaharframe.sh sets these again at every launch.
  if [ -n "$DRY" ]; then
    for kv in preferredRefreshRate=120 framesToThrottle=0 additionalFramesToPredict=0 motionSmoothingOverride=2; do
      echo "[dry run] would run: $VRCMD --set-settings-int steam.app.$APPID.${kv%=*} ${kv#*=}"
    done
  elif [ -x "$VRCMD" ]; then
    for kv in preferredRefreshRate=120 framesToThrottle=0 additionalFramesToPredict=0 motionSmoothingOverride=2; do
      "$VRCMD" --set-settings-int "steam.app.$APPID.${kv%=*}" "${kv#*=}" > /dev/null 2>&1 ||
        echo "note: could not set SteamVR's ${kv%=*} for the entry (is SteamVR running?); azaharframe.sh sets it at each launch"
    done
  fi
  STEAM_NOTE="Steam library entry \"$NAME\" (appid $APPID) runs $DEST/azaharframe.sh.
Its artwork and icon are set. SteamVR's dock reads the icon when Steam starts: if it still shows
a question mark, restart Steam once."
fi

if [ -n "$DRY" ]; then
  echo
  echo "[dry run] done: nothing was changed."
  exit 0
fi
cat << MSG

Azahar for Frame $(cat "$DEST/VERSION" 2> /dev/null | head -n 1) installed in $DEST.
Your games, saves, keys and settings are in $DATA/user (kept on every update).
$STEAM_NOTE
MSG
