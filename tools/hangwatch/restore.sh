#!/bin/bash
# Puts back what run.sh backed up, exactly. Each part is touched only when run.sh finished backing
# it up (its .ok marker), so a run stopped halfway through its backups deletes nothing.
# Parts: Kid Icarus's state files and autosaves (files the test made are removed), its save data
# and extdata, its save-backups folder (the test's Load Anyway backups go), the config folder,
# mode/flat-running/session.queue/session.env/launch.log(.prev), and the ab-logs the test's launches
# added. Safe to run again (collect.sh runs it when a run never got to the end).
# Usage: restore.sh OUTDIR
set -u
OUT=${1:?usage: restore.sh OUTDIR}
B=$OUT/backup
DATA=$HOME/.local/share/AzaharFrame
U=$DATA/user
TID=0004000000030200
SAVE="$U/sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/title/00040000/00030200/data"
EXTDATA="$U/sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/extdata/00000000/00000302"
[ -d "$B" ] || { echo "restore: no backup in $B"; exit 1; }
if pgrep -x azahar > /dev/null; then echo "restore: Azahar is running, not touching its files"; exit 1; fi
rc=0
try() { "$@" && return 0; echo "restore: FAILED: $*"; rc=1; return 1; }

if [ -f "$B/states.ok" ]; then
  for f in "$U/states/$TID".*; do
    [ -e "$f" ] || continue
    [ -e "$B/states/$(basename "$f")" ] || { rm -f "$f"; echo "restore: removed $(basename "$f")"; }
  done
  try cp -p "$B/states/"* "$U/states/" && echo "restore: states back"
fi
if [ -f "$B/autosave.ok" ]; then
  for f in "$U/states/autosave/$TID"*; do
    [ -e "$f" ] || continue
    [ -e "$B/autosave/$(basename "$f")" ] || { rm -f "$f"; echo "restore: removed autosave $(basename "$f")"; }
  done
  if ls "$B/autosave/"* > /dev/null 2>&1; then try cp -p "$B/autosave/"* "$U/states/autosave/"; fi
fi
if [ -f "$B/savedata.ok" ] && tar -tf "$B/savedata.tar" > "$B/savedata.list" 2> /dev/null; then
  rm -rf "${SAVE:?}"
  grep -q '/extdata/00000000/00000302' "$B/savedata.list" && rm -rf "${EXTDATA:?}"
  try tar -C / -xpf "$B/savedata.tar" && echo "restore: save data and extdata back"
fi
if [ -f "$B/save-backups.ok" ]; then
  if [ -f "$B/save-backups.tar" ]; then
    rm -rf "${U:?}/save-backups/$TID"
    try tar -C "$U/save-backups" -xpf "$B/save-backups.tar" && echo "restore: save-backups/$TID back"
  fi
  comm -13 "$B/save-backups.list" <(ls -1 "$U/save-backups" 2> /dev/null) | while read -r f; do
    [ -n "$f" ] && rm -rf "${U:?}/save-backups/$f" && echo "restore: removed save-backups/$f"
  done
fi
if [ -f "$B/config.ok" ] && tar -tf "$B/config.tar" > /dev/null 2>&1; then
  rm -rf "${U:?}/config"
  try tar -C "$U" -xpf "$B/config.tar" && echo "restore: config back"
fi
if [ -f "$B/files.ok" ]; then
  for f in session.queue session.env mode flat-running launch.log launch.log.prev; do
    if [ -f "$B/$f" ]; then try cp -p "$B/$f" "$DATA/$f"
    elif grep -qx "$f" "$B/absent.list"; then rm -f "$DATA/$f"; fi
  done
  echo "restore: launcher files back"
fi
# The ab-logs the test's launches added (run.sh copies them into the run first).
if [ -f "$B/ab-logs.list" ]; then
  comm -13 "$B/ab-logs.list" <(ls -1 "$DATA/ab-logs" 2> /dev/null) | while read -r f; do
    [ -n "$f" ] || continue
    mkdir -p "$OUT/logs"
    [ -e "$OUT/logs/$f" ] || cp -p "$DATA/ab-logs/$f" "$OUT/logs/"
    rm -f "$DATA/ab-logs/$f"
  done
fi
rm -f "$HOME/af-hangwatch/kiu.3ds"
sync
if [ -f "$B/states.ok" ] && [ -f "$B/savedata.ok" ] && [ -f "$B/checksums.txt" ]; then
  now=$( (cd "$U/states" && md5sum "$TID".*; cd "$SAVE" && find . -type f -exec md5sum {} +) 2> /dev/null | sort)
  if [ "$now" = "$(cat "$B/checksums.txt")" ]; then echo "restore: states and save data match the backup"
  else echo "restore: WARNING: states or save data differ from the backup"; rc=2; fi
fi
if [ $rc = 0 ]; then echo "restore: done"; else echo "restore: NOT CLEAN (exit $rc)"; fi
exit $rc
