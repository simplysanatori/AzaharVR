#!/bin/bash
# Desktop: copies the newest run back to ~/frame-build/hangwatch-results/ and removes
# ~/af-hangwatch from the Frame. A run that never finished (the Frame froze) gets restore.sh
# first. Usage: collect.sh [--keep]
set -eu
# The Frame: the ssh alias "frame"; HANGWATCH_SSH_OPTS adds options (e.g. -o HostName=<its address>).
SSH_OPTS=${HANGWATCH_SSH_OPTS:-}
F() { timeout 60 ssh -o BatchMode=yes $SSH_OPTS frame "$@"; }
RUNS=$(F 'ls -d ~/af-hangwatch/out-* 2> /dev/null' || true)
[ -n "$RUNS" ] || { echo "collect: no run on the Frame"; exit 1; }
if [ "$(printf '%s\n' "$RUNS" | wc -l)" != 1 ]; then
  echo "collect: more than one run on the Frame; the oldest one's backup is the good one:"
  printf '%s\n' "$RUNS"
  echo "restore by hand: ssh frame ~/af-hangwatch/restore.sh <oldest>"; exit 1
fi
OUT=$RUNS
KEEP=${1:-}
if ! F "grep -q '^[0-9:]* done.*saves restored\$\|^[0-9:]* done (stopped), nothing was changed\$' $OUT/run.log"; then
  if F 'pgrep -f "[a]f-hangwatch/run.sh" > /dev/null || pgrep -x azahar > /dev/null'; then
    echo "collect: the run is still going:"; F "tail -3 $OUT/run.log"; exit 1
  fi
  echo "collect: the run did not finish; putting the saves back"
  if F "~/af-hangwatch/restore.sh $OUT >> $OUT/restore-collect.log 2>&1"; then
    echo "collect: saves put back"
  else
    echo "collect: RESTORE NOT CLEAN; the run and its backup stay on the Frame in $OUT:"
    F "tail -5 $OUT/restore-collect.log"
    KEEP=--keep
  fi
  # After a freeze and a hold-power reboot: the boot it froze in, and SteamVR's logs since the start.
  F "S=\$(cat $OUT/start-epoch); mkdir -p $OUT/logs-after; cd $OUT/logs-after
     journalctl --list-boots --no-pager > boots.txt 2>&1
     journalctl -b -1 --since @\$S -o short-monotonic > journal-boot-before.txt 2>&1
     journalctl -k -b -1 --since @\$S -o short-monotonic > kernel-boot-before.txt 2>&1
     journalctl -b 0 -o short-monotonic > journal-this-boot.txt 2>&1
     L=~/.local/share/Steam/logs
     find \$L -maxdepth 2 -newermt @\$S \( -name 'vr*.txt' -o -name 'XRService-*.log' -o -name 'controller*.txt' \) -exec cp -p {} . \\; 2> /dev/null
     cp -p ~/.local/share/AzaharFrame/user/log/azahar_log*.txt . 2> /dev/null; true" || true
fi
DEST=$HOME/frame-build/hangwatch-results/$(basename "$OUT")
mkdir -p "$DEST"
# The backup (Kid Icarus's states, ~140 MB) only when the restore was not clean.
EXCL=--exclude=./backup
[ "$KEEP" = --keep ] && [ "${1:-}" != --keep ] && EXCL=
timeout 600 ssh -o BatchMode=yes $SSH_OPTS frame "tar -C $OUT $EXCL -cf - ." | tar -C "$DEST" -xf -
echo "collect: $DEST ($(du -sh "$DEST" | cut -f1))"
[ "$KEEP" = --keep ] || { F 'rm -rf ~/af-hangwatch' && echo "collect: removed ~/af-hangwatch from the Frame"; }
