#!/bin/bash
# Synthetic 3D check on the mock headset: Off, Depth Shift and True 3D on a game that draws one eye
# (the game sees its 3D slider down). Pass a 3DS ROM via --rom or AZAHARVR_TEST_ROM.
#
#   tools/test-synthetic-3d.sh --bin PATH --rom PATH [--out DIR] [--seconds N]
#
# Fails when:
#   - Off shows two different eyes,
#   - Depth Shift or True 3D never shows two different eyes,
#   - the middle of the picture sits at the near limit in every frame with depth (the old
#     inverted Depth Shift, or a screen plane taken from a 2D layer), or none has it near the screen,
#   - True 3D with HUD Depth 50 (a last run) doesn't put the text box behind the screen,
#   - the log has a Vulkan error.
# Uses copies of ~/.config/azahar-vr and an empty data folder: the real ones are never touched.
# Needs the x86 OpenXR loader (set AZAHARVR_XR_LOADER to its directory).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
BIN=""; ROM="${AZAHARVR_TEST_ROM:-}"; OUT=""; SECS=80
while [ $# -gt 0 ]; do
    case $1 in
        --bin) BIN=$2; shift 2 ;;
        --rom) ROM=$2; shift 2 ;;
        --out) OUT=$2; shift 2 ;;
        --seconds) SECS=$2; shift 2 ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done
[ -x "$BIN" ] || { echo "--bin: no binary" >&2; exit 2; }
[ -f "$ROM" ] || { echo "--rom: no file $ROM" >&2; exit 2; }
OUT=${OUT:-$(mktemp -d "${TMPDIR:-/tmp}/synthetic-3d.XXXXXX")}
LOADER=${AZAHARVR_XR_LOADER:-}
mkdir -p "$OUT/config"
cp -a "$HOME/.config/azahar-vr" "$OUT/config/" 2>/dev/null || mkdir -p "$OUT/config/azahar-vr"

# The Frame's B is the 3DS's A: through the intro's text
SCRIPT=$OUT/press-b.txt
: > "$SCRIPT"
for ((t = 20; t < SECS; t += 2)); do
    echo "$t /user/hand/right/input/b/click 1" >> "$SCRIPT"
    echo "$t.2 /user/hand/right/input/b/click 0" >> "$SCRIPT"
done

FAIL=0
for MODE in 0 1 2 hud; do
    HUD=""
    if [ $MODE = hud ]; then HUD=50; fi
    rm -rf "$OUT/data$MODE" "$OUT/run$MODE"; mkdir -p "$OUT/data$MODE"
    XDG_CONFIG_HOME=$OUT/config XDG_DATA_HOME=$OUT/data$MODE LD_LIBRARY_PATH=$LOADER \
        MOCK_XR_DUMP_SHOWN=40,45,50,55,60,65,70,75 AZAHARFRAME_TEST_SYNTHETIC_3D="${MODE/hud/2}::mono" \
        AZAHARFRAME_TEST_HUD_DEPTH=$HUD \
        "$HERE/mockrun.sh" --bin "$BIN" --rom "$ROM" --seconds "$SECS" --display offscreen \
        --script "$SCRIPT" --out "$OUT/run$MODE" > "$OUT/run$MODE.log" 2>&1
    LOG=$OUT/data$MODE/azahar-vr/log/azahar_log.txt
    if grep -a -q -E 'VUID-|DEVICE_LOST|Render.Vulkan <Critical>' "$LOG" 2>/dev/null; then
        echo "mode $MODE: Vulkan error in the log"; FAIL=1
    fi
    python3 - "$OUT/run$MODE/dumps" "$MODE" <<'P' || FAIL=1
import glob, re, sys
import numpy as np
from PIL import Image
folder, mode = sys.argv[1], 3 if sys.argv[2] == "hud" else int(sys.argv[2])
names = ["Off", "Depth Shift", "True 3D", "True 3D, HUD Depth 50"]
frames = []
for name in sorted(glob.glob(folder + "/sc*_shown_f*.png"), key=lambda f: int(re.search(r"f(\d+)", f).group(1))):
    im = Image.open(name)
    w, h = im.size
    half = (h - 8) // 2
    if abs(w / max(half, 1) - 5 / 3) > 0.03:  # the top screen: 5:3 eyes, one above the other
        continue
    a = np.asarray(im.convert("L"), dtype=float)
    left, right = a[:half], a[h - half:]
    diff = np.abs(left - right).mean()
    y0, y1, x0, x1 = int(half * .3), int(half * .6), int(w * .38), int(w * .56)
    s_lo = max(-80, -x0)
    s_hi = min(80, w - x1)
    errs = {s: np.abs(left[y0:y1, x0:x1] - right[y0:y1, x0 + s:x1 + s]).mean() for s in range(s_lo, s_hi + 1)}
    b0, b1, c0, c1 = int(half * .78), int(half * .9), int(w * .1), int(w * .5)  # the text box
    bs_lo = max(-80, -c0)
    bs_hi = min(80, w - c1)
    box = {s: np.abs(left[b0:b1, c0:c1] - right[b0:b1, c0 + s:c1 + s]).mean() for s in range(bs_lo, bs_hi + 1)}
    frames.append((name.split("/")[-1], diff, min(errs, key=errs.get), w, min(box, key=box.get)))
if not frames:
    print(f"{names[mode]}: no top screen pictures"); sys.exit(1)
for f in frames:
    print(f"{names[mode]}: {f[0]} eyes differ {f[1]:.1f}, middle {f[2]:+d} px, box {f[4]:+d} px")
if mode == 3:  # HUD Depth 50: 1.5% of the width each eye, behind the screen (top half the left eye)
    want = 0.03 * frames[0][3]
    ok = [f for f in frames if abs(f[4] - want) <= 3]
    if not ok:
        print(f"{names[mode]}: the text box never {want:+.0f} px"); sys.exit(1)
    sys.exit(0)
if mode == 0:
    sys.exit(0 if all(f[1] < 0.5 for f in frames) else 1)
deep = [f for f in frames if f[1] >= 1.0]
if not deep:
    print(f"{names[mode]}: never two different eyes"); sys.exit(1)
limit = 0.03 * deep[0][3]  # the near limit: 1.5 x 1.25% of the width, both eyes
at_limit = [f for f in deep if abs(f[2]) >= 0.9 * limit]
near_screen = [f for f in deep if abs(f[2]) <= 0.4 * limit]
if len(at_limit) == len(deep):
    print(f"{names[mode]}: the middle at the near limit in every frame"); sys.exit(1)
if not near_screen:
    print(f"{names[mode]}: the middle never near the screen"); sys.exit(1)
P
done
echo "pictures and logs: $OUT"
if [ $FAIL = 0 ]; then echo "RESULT: PASS"; else echo "RESULT: FAIL"; fi
exit $FAIL
