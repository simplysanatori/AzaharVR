#!/bin/bash
# Frame side of the headset hang test. start.sh copies this folder to ~/af-hangwatch and runs it
# detached (setsid), so it carries on without ssh. Usage: run.sh OUTDIR
#
# Two launches of Azahar for Frame through Steam, with afsample watching:
#   ramp     Kid Icarus, my quick save loaded at 2x, 3x, 4x, then twice at 5x (Load Anyway, as
#            every crash had it), about 7 min, then Azahar quits itself
#   fresh5x  a new launch straight at 5x, the save loaded 12 s in (crashes 1-3), about 2 min
# fresh5x is skipped when the ramp already lost SteamVR. Per-pass flushing is off in both
# (AZAHARFRAME_FLUSH_PASSES=0): the crashes happened without it.
# Gates: 45 s into each launch the run checks it is really testing (the save loaded, drawn at the
# factor asked, flushing off, FOCUSED, frames shown); if not, it stops as INCONCLUSIVE. The later
# checks in the ramp (at 5x, inside the 14-29 s after a load when it crashed) only log: they never
# stop a run that may be in the middle of a stall. The dongle's interrupt rate is logged at each.
# Nothing is kept: restore.sh puts back Kid Icarus's states, autosaves, save data and extdata,
# its save-backups, the config folder, mode/flat-running, session.queue/env and launch.log.
# HANGWATCH_DRY=1: backups, sampler and restore only, no launch.
set -u
D=$HOME/af-hangwatch
OUT=${1:?usage: run.sh OUTDIR}
DATA=$HOME/.local/share/AzaharFrame
U=$DATA/user
TID=0004000000030200
SAVE="$U/sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/title/00040000/00030200/data"
EXTDATA="$U/sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/extdata/00000000/00000302"
# The game: HANGWATCH_ROM, else the first Kid Icarus file in the 3DS ROM folder.
ROM=${HANGWATCH_ROM:-$(ls -d "$HOME"/Documents/Roms/3ds/Kid\ Icarus\ Uprising* 2>/dev/null | head -1)}
LIVE=$U/log/azahar_log.txt
GAMEID=16561801618949931008   # Azahar for Frame's Steam entry 3856094931: (appid << 32) | 0x02000000
mkdir -p "$OUT"
log() { echo "$(date +%T) $*" >> "$OUT/run.log"; sync -f "$OUT/run.log" 2>/dev/null; }
cef() { python3 -I "$D/steam-cef.py" "$1" > /dev/null 2>> "$OUT/run.log"; }
die() {
  log "stopped: $*"
  if [ -d "$OUT/backup" ]; then
    if "$D/restore.sh" "$OUT" >> "$OUT/run.log" 2>&1; then log "done (stopped), saves restored"
    else log "done (stopped), RESTORE FAILED (collect.sh tries again and keeps the Frame copy)"; fi
  else
    log "done (stopped), nothing was changed"
  fi
  exit 1
}

log "start $(date -Is)"
date +%s > "$OUT/start-epoch"
pgrep -x azahar > /dev/null && die "Azahar is already running"
pgrep -x vrserver > /dev/null || die "SteamVR is not running"
[ -f "$ROM" ] || die "no ROM at $ROM"
[ -f "$U/states/$TID.00.cst" ] || die "no quick save for Kid Icarus"
[ -d "$SAVE" ] || die "no save data at $SAVE"
# A run that never got restored (killed, or a freeze) still has its queue in place: its backup is
# the good one, so collect.sh first.
grep -q '^# hangwatch' "$DATA/session.queue" 2> /dev/null && die "a previous run was not restored; run collect.sh first"

# Backups (restore.sh puts them back). Each part writes a .ok marker once it is complete, and
# restore.sh touches only the parts with one, so a backup that stops halfway deletes nothing.
B=$OUT/backup
mkdir -p "$B/states" "$B/autosave"
cp -p "$U/states/$TID".* "$B/states/" || die "state backup failed"
: > "$B/states.ok"
if ls "$U/states/autosave/$TID"* > /dev/null 2>&1; then
  cp -p "$U/states/autosave/$TID"* "$B/autosave/" || die "autosave backup failed"
fi
: > "$B/autosave.ok"
SAVEDIRS=("${SAVE#/}")
[ -d "$EXTDATA" ] && SAVEDIRS+=("${EXTDATA#/}")
tar -C / -cpf "$B/savedata.tar" "${SAVEDIRS[@]}" || die "save data backup failed"
: > "$B/savedata.ok"
if [ -d "$U/save-backups/$TID" ]; then
  tar -C "$U/save-backups" -cpf "$B/save-backups.tar" "$TID" || die "save-backups backup failed"
fi
ls -1 "$U/save-backups" > "$B/save-backups.list" 2> /dev/null
: > "$B/save-backups.ok"
tar -C "$U" -cpf "$B/config.tar" config || die "config backup failed"
: > "$B/config.ok"
: > "$B/absent.list"
for f in session.queue session.env mode flat-running launch.log launch.log.prev; do
  if [ -f "$DATA/$f" ]; then cp -p "$DATA/$f" "$B/$f" || die "backup of $f failed"
  else echo "$f" >> "$B/absent.list"; fi
done
: > "$B/files.ok"
ls -1 "$DATA/ab-logs" > "$B/ab-logs.list" 2> /dev/null
(cd "$U/states" && md5sum "$TID".*; cd "$SAVE" && find . -type f -exec md5sum {} +) 2> /dev/null | sort > "$B/checksums.txt"
sync
log "backed up"

# Settings: the crashes were at 5x (Kid Icarus's Internal Resolution 3 + immersive's 2 steps) with
# Dynamic Resolution off. The config folder is restored afterwards.
K=$U/config/custom/$TID.ini
G=$U/config/qt-config.ini
if grep -q '^vr_dynamic_resolution\\use_global=false' "$K"; then
  grep -q '^vr_dynamic_resolution=true' "$K" && die "Dynamic Resolution is on for Kid Icarus; turn it off first"
else
  grep -q '^vr_dynamic_resolution=true' "$G" && die "Dynamic Resolution is on; turn it off first"
fi
if grep -q '^resolution_factor\\use_global=false' "$K"; then
  RES=$(sed -n 's/^resolution_factor=@Variant(.*\\x\([0-9a-f]*\))$/\1/p' "$K")
  if [ "$RES" != 3 ]; then
    sed -i 's/^\(resolution_factor=@Variant(.*\\x\)[0-9a-f]*)$/\13)/' "$K"
    log "Kid Icarus's Internal Resolution was $RES; set to 3 (5x) for the test"
  fi
else
  die "Kid Icarus uses the global Internal Resolution; set it to 3 for the game first"
fi
RES=$(sed -n 's/^resolution_factor=@Variant(.*\\x\([0-9a-f]*\))$/\1/p' "$K")
[ "$RES" = 3 ] || die "could not set Kid Icarus's Internal Resolution (it reads $RES)"

ln -sfn "$ROM" "$D/kiu.3ds"
# HANGWATCH_FLUSH / HANGWATCH_BARRIER: 0 / open (the default) are the 12-07 conditions the crashes
# happened in; 1 / both are the build's own defaults.
FLUSH=${HANGWATCH_FLUSH:-0}
BARRIER=${HANGWATCH_BARRIER:-open}
case "$FLUSH$BARRIER" in 0open|1open|0both|1both) ;; *) die "HANGWATCH_FLUSH 0/1, HANGWATCH_BARRIER open/both";; esac
log "settings: flush passes $FLUSH, pass barrier $BARRIER"
COMMON="AZAHARFRAME_FLAT=0 AZAHARFRAME_FLUSH_PASSES=$FLUSH AZAHARFRAME_PASS_BARRIER=$BARRIER AZAHARFRAME_TEST_BOOTS=$D/kiu.3ds"
cat > "$DATA/session.queue" << EOF
# hangwatch (restore.sh puts the old file back)
ramp: $COMMON AZAHARFRAME_TEST_FACTOR_CAPS=0:2,74:3,139:4,204:5 AZAHARFRAME_TEST_STATES=12:loadany0,75:loadany0,140:loadany0,205:loadany0,320:loadany0,430:quit AZAHARFRAME_HANG_EVENTS=$OUT/events-ramp.txt
fresh5x: $COMMON AZAHARFRAME_TEST_STATES=12:loadany0,110:quit AZAHARFRAME_HANG_EVENTS=$OUT/events-fresh.txt
EOF

"$D/afsample" "$OUT/sampler" 900 "$OUT/events-ramp.txt" "$OUT/events-fresh.txt" &
SAMPLER=$!
log "sampler pid $SAMPLER"

# gate EVENTS FACTOR: is this run really testing? Prints what is wrong (nothing: all good).
gate() {
  local ev=$1 factor=$2 bad= last
  grep -q " sec res=$factor " "$ev" 2> /dev/null || bad="$bad no ${factor}x seconds in Azahar's events;"
  grep -aq "Load completed" "$LIVE" || bad="$bad the save did not load;"
  grep -aq "the game is drawn at ${factor}x" "$LIVE" || bad="$bad not drawn at ${factor}x ($(grep -ao 'the game is drawn at [0-9]*x' "$LIVE" | tail -1));"
  local want="once per frame"
  [ "$FLUSH" = 1 ] && want="after each major render pass"
  grep -aq "flushpass: commands go to the GPU $want" "$LIVE" || bad="$bad flushing is not as asked ($want);"
  local wantb="its own images only"
  [ "$BARRIER" = both ] && wantb="its own images and the next pass's"
  grep -aq "passbarrier: a pass end waits on $wantb" "$LIVE" || bad="$bad pass barrier is not as asked;"
  last=$(grep -a "LogSummary:[0-9]*: xr: [0-9.]*s display" "$LIVE" | tail -1)
  echo "$last" | grep -q "state FOCUSED" || bad="$bad the session is not FOCUSED (headset asleep? proximity sensor);"
  echo "$last" | grep -Eq "releases TL/TR/B [1-9]" || bad="$bad no game frames shown;"
  printf '%s' "$bad"
}

# launch LABEL LIMIT EVENTS "SECONDS:FACTOR ...": RunGame, wait for azahar, run the gates at
# those seconds, wait for it to quit (it quits itself), TerminateApp past the deadline.
# Returns 0 when it ran, 2 when a gate failed (INCONCLUSIVE), 1 when it did not start.
# The game's own process: an azahar that is not one of the launcher's --frame- helpers.
app_pid() {
  local p
  for p in $(pgrep -x azahar); do
    tr '\0' ' ' < "/proc/$p/cmdline" 2> /dev/null | grep -q -- '--frame-' || { echo "$p"; return 0; }
  done
  return 1
}
stop_azahar() {
  cef "SteamClient.Apps.TerminateApp(\"$GAMEID\",false)"
  local i
  for i in $(seq 20); do pgrep -x azahar > /dev/null || return 0; sleep 1; done
  log "still running after TerminateApp: SIGTERM"
  pkill -TERM -x azahar
  for i in $(seq 10); do pgrep -x azahar > /dev/null || return 0; sleep 1; done
  log "still running after SIGTERM: SIGKILL"
  pkill -KILL -x azahar
  sleep 2
}
launch() {
  local label=$1 limit=$2 ev=$3 gates=$4 i g bad first=1
  log "$label: RunGame"
  cef "SteamClient.Apps.RunGame(\"$GAMEID\",\"\",-1,100)" || { log "$label: RunGame failed"; return 1; }
  # The launcher runs short `azahar --frame-...` helpers first (Steam entry, dock): the game is
  # up once its hang watch has written its start line, and it is followed by its own pid.
  local pid=
  for i in $(seq 90); do
    grep -q " start guard=" "$ev" 2> /dev/null && pid=$(app_pid) && break
    sleep 1
  done
  [ -n "$pid" ] || { log "$label: Azahar did not start (no start line in 90 s)"; return 1; }
  log "$label: Azahar up (pid $pid)"
  for i in $(seq "$limit"); do
    kill -0 "$pid" 2> /dev/null || { log "$label: Azahar quit after ${i} s"; return 0; }
    # A Steam launch leaves the dashboard up, which keeps the session VISIBLE (no input, no
    # FOCUSED). Close it a few times early on; closing an already closed dashboard does nothing.
    case "$i" in 8|20|35) cef "SteamClient.OpenVR.VROverlay.HideDashboard()" ;; esac
    for g in $gates; do
      [ "$i" = "${g%%:*}" ] || continue
      if grep -q " lost" "$ev" 2> /dev/null; then
        log "$label: SteamVR lost before the ${g#*:}x check"
      else
        bad=$(gate "$ev" "${g#*:}")
        roy=$(tail -5 "$OUT/sampler/curve.txt" 2> /dev/null | grep -o ' roy=[0-9]*' | tr '\n' ' ')
        if [ -n "$bad" ] && [ $first = 1 ]; then
          log "$label: INCONCLUSIVE at ${i} s:$bad"
          stop_azahar
          return 2
        elif [ -n "$bad" ]; then
          log "$label: check at ${i} s (${g#*:}x) FAILED (log only):$bad dongle interrupts/s:$roy"
        else
          log "$label: check at ${i} s (${g#*:}x) passed; dongle interrupts/s:$roy"
        fi
      fi
      first=0
    done
    sleep 1
  done
  log "$label: still running after $limit s, TerminateApp"
  stop_azahar
  return 0
}

lost() { grep -q " lost" "$OUT/events-$1.txt" 2> /dev/null || grep -q "vrserver gone\|crash dump" "$OUT/sampler/sampler.log" 2> /dev/null; }

if [ "${HANGWATCH_DRY:-0}" = 1 ]; then
  log "dry run: no launches"
  sleep "${HANGWATCH_DRY_SECONDS:-5}"
else
  launch ramp 520 "$OUT/events-ramp.txt" "45:2 225:5 340:5"
  rc=$?
  if [ $rc != 0 ]; then
    log "fresh5x skipped (the ramp did not run through)"
  elif lost ramp; then
    log "SteamVR was lost in the ramp: fresh5x skipped"
  else
    sleep 15
    if pgrep -x vrserver > /dev/null; then
      launch fresh5x 200 "$OUT/events-fresh.txt" "45:5"
    else
      log "SteamVR is not running: fresh5x skipped"
    fi
  fi
fi

kill -TERM "$SAMPLER" 2> /dev/null
wait "$SAMPLER" 2> /dev/null
log "sampler stopped"

# Logs of the run.
S=$(cat "$OUT/start-epoch")
mkdir -p "$OUT/logs"
comm -13 "$B/ab-logs.list" <(ls -1 "$DATA/ab-logs" 2> /dev/null) > "$OUT/ab-logs.new"
while read -r f; do [ -n "$f" ] && cp -p "$DATA/ab-logs/$f" "$OUT/logs/"; done < "$OUT/ab-logs.new"
cp -p "$DATA/launch.log" "$DATA/launch.log.prev" "$OUT/logs/" 2> /dev/null
SL=$HOME/.local/share/Steam/logs
cp -p "$SL"/vrserver.txt "$SL"/vrserver.previous.txt "$SL"/vrcompositor.txt "$SL"/vrcompositor.previous.txt "$OUT/logs/" 2> /dev/null
find "$SL" -name 'XRService-*.log' -newermt "@$S" -exec cp -p {} "$OUT/logs/" \; 2> /dev/null
find /tmp/dumps -type f -newermt "@$S" -exec cp -p {} "$OUT/logs/" \; 2> /dev/null
journalctl -k -b --since "@$S" -o short-monotonic > "$OUT/logs/kernel.txt" 2>&1
journalctl -b --since "@$S" -o short-monotonic > "$OUT/logs/journal.txt" 2>&1
sync
pgrep -x azahar > /dev/null && stop_azahar
if "$D/restore.sh" "$OUT" >> "$OUT/run.log" 2>&1; then
  log "done, saves restored"
else
  log "done, RESTORE FAILED (collect.sh tries again and keeps the Frame copy)"
fi
