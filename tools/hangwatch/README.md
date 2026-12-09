# Headset hang test

The Kid Icarus crash at 5x: SteamVR's compositor stops, the controller data stops, and vrserver
dies about a second later. This test runs the crash's conditions with nobody in the headset and
measures how close each resolution gets, without root (kernel tracing needs root on the Frame).

## What it runs

- `ramp`: my quick save loaded (Load Anyway) at 2x, 3x, 4x, then twice at 5x, about 7 min.
- `fresh5x`: a new launch straight at 5x, the save loaded 12 s in (crashes 1-3), about 2 min.
  Skipped when the ramp already lost SteamVR.
- Per-pass flushing off and the 12-07 pass-end barrier in both (`AZAHARFRAME_FLUSH_PASSES=0`,
  `AZAHARFRAME_PASS_BARRIER=open`), as when it crashed.
- `afsample` on CPU 7 reads, every 10 ms, the wait state and run/wait times of SteamVR's,
  XRService's, Azahar's and the GPU/SPI kernel threads, plus each CPU's tick and the controller
  dongle's interrupt. It writes 30 s windows when Azahar sees an XR call of 50 ms or more, when it
  wakes late itself, when vrserver goes, or when a crash dump lands.
- Checks at 45 s, 225 s and 340 s (and 45 s into `fresh5x`): the save loaded, the factor asked
  for, flushing off, FOCUSED, frames shown. A failed check stops the run as INCONCLUSIVE.
- Nothing is kept: `restore.sh` puts back Kid Icarus's states, autosaves, save data, extdata and
  save-backups, the config folder, `mode`, `session.queue` and the launch logs. It only touches what
  was fully backed up, then compares checksums. `HANGWATCH_DRY=1` runs backup, sampler and restore
  without a launch.

Needs a test-hooks build of Azahar installed (its launcher lets the switches through).

## Running it

Headset on the desk with the proximity sensor covered, both controllers on and in view, SteamVR
running, Azahar closed. Then on the desktop:

```sh
tools/hangwatch/start.sh      # about 10 min; carries on without ssh
tools/hangwatch/collect.sh    # after: copies the run to ~/frame-build/hangwatch-results/
python3 -I tools/hangwatch/analyse.py ~/frame-build/hangwatch-results/out-...
```

If it crashes, the Frame may freeze and need a hold-power reboot. After that, run `collect.sh`
before opening Azahar: until then the test's queue is still in place and the next launch would run
it. `collect.sh` puts the saves back and keeps the frozen boot's journal and SteamVR logs.
`start.sh` refuses while an earlier run is still on the Frame.
