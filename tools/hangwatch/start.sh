#!/bin/bash
# Desktop: copies the test to ~/af-hangwatch on the Frame and starts run.sh there, detached (it
# carries on without ssh). Prints the run's folder on the Frame. Then: collect.sh, analyse.py.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
# The Frame: the ssh alias "frame"; HANGWATCH_SSH_OPTS adds options (e.g. -o HostName=<its address>).
SSH_OPTS=${HANGWATCH_SSH_OPTS:-}
F() { timeout 30 ssh -o BatchMode=yes $SSH_OPTS frame "$@"; }
[ -x "$HERE/afsample-aarch64" ] || "$HERE/build.sh"
if F 'pgrep -x azahar > /dev/null'; then echo "start: Azahar is running on the Frame; quit it first"; exit 1; fi
if ! F 'pgrep -x vrserver > /dev/null'; then echo "start: SteamVR is not running on the Frame"; exit 1; fi
if F 'pgrep -f "[a]f-hangwatch/run.sh" > /dev/null'; then echo "start: a run is already going"; exit 1; fi
if F 'ls -d ~/af-hangwatch/out-* > /dev/null 2>&1'; then
  echo "start: an earlier run is still on the Frame; run tools/hangwatch/collect.sh first"; exit 1
fi
F 'mkdir -p ~/af-hangwatch'
scp -q $SSH_OPTS "$HERE/afsample-aarch64" frame:af-hangwatch/afsample
scp -q $SSH_OPTS "$HERE/run.sh" "$HERE/restore.sh" frame:af-hangwatch/
F 'chmod +x ~/af-hangwatch/afsample ~/af-hangwatch/*.sh && cp ~/Games/KartFrame/app/steam-cef.py ~/af-hangwatch/'
OUT=$(F 'echo $HOME')/af-hangwatch/out-$(date +%Y%m%d-%H%M%S)
F "HANGWATCH_DRY=${HANGWATCH_DRY:-0} HANGWATCH_DRY_SECONDS=${HANGWATCH_DRY_SECONDS:-5} HANGWATCH_FLUSH=${HANGWATCH_FLUSH:-0} HANGWATCH_BARRIER=${HANGWATCH_BARRIER:-open} setsid nohup ~/af-hangwatch/run.sh $OUT > /dev/null 2>&1 < /dev/null &"
sleep 5
F "cat $OUT/run.log"
echo "start: running in $OUT (about 10 min)"
