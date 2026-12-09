#!/usr/bin/env python3
"""Reads a hangwatch run (collect.sh's folder) and prints:
  1. the curve: per launch and drawn factor, the worst of each measure (how close each step came
     to the cliff);
  2. each window (a stall Azahar saw, or the sampler, or SteamVR gone): who stopped first, and
     what they were waiting on.
Usage: analyse.py RUN_DIR
"""
import glob
import os
import re
import statistics
import sys

KEY = [
    "vrserver:CRoyDongle::Spi", "vrserver:posePreDriverCV", "vrserver:vrserver",
    "vrserver:ThreadWatchdog", "vrcompositor:RenderThread", "vrcompositor:vrcompositor",
    "XRService:HmdTrackerQ", "k:gpu-worker", "k:ring0", "k:spi0", "k:ksoftirqd/0",
    "azahar:FrameXR", "azahar:VulkanWorker",
]
STALL_MS = 50


def short(label):
    if label.startswith("k:kworker/") and "ring0" in label:
        return "k:ring0"
    return label


def read_events(run):
    """{launch: [(t_ms, kind, fields)]}"""
    out = {}
    for path in sorted(glob.glob(os.path.join(run, "events-*.txt"))):
        launch = os.path.basename(path)[7:-4]
        rows = []
        for line in open(path, errors="replace"):
            parts = line.split()
            if len(parts) < 2:
                continue
            try:
                t = float(parts[0])
            except ValueError:
                continue
            fields = dict(p.split("=", 1) for p in parts[2:] if "=" in p)
            rows.append((t, parts[1], parts[2:], fields))
        out[launch] = rows
    return out


def read_curve(run):
    rows = []
    path = os.path.join(run, "sampler", "curve.txt")
    if not os.path.exists(path):
        return rows
    for line in open(path, errors="replace"):
        parts = line.split()
        if len(parts) < 3 or parts[1] != "sec":
            continue
        row = {"t": float(parts[0]), "threads": {}}
        for p in parts[2:]:
            k, _, v = p.partition("=")
            if k in ("gpu_mhz", "gcool", "roy", "gpi", "gpuirq"):
                row[k] = int(float(v))
            elif k in ("gpu_c", "ddr_c", "late"):
                row[k] = float(v)
            elif k == "stuck":
                row[k] = [int(x) for x in v.split(",")]
            else:
                m = re.match(r"w([\d.]+)/s([\d.]+)/r(\d+)/d(\d+)", v)
                if m:
                    lab = short(k)
                    w, s, r, d = float(m[1]), float(m[2]), int(m[3]), int(m[4])
                    old = row["threads"].get(lab)
                    if old:  # several ring0 kworkers: the worst
                        w, s, r, d = max(w, old[0]), max(s, old[1]), max(r, old[2]), max(d, old[3])
                    row["threads"][lab] = (w, s, r, d)
        rows.append(row)
    return rows


def step_of(t, events):
    """(launch, factor) in effect at t, from Azahar's per-second lines."""
    best = None
    for launch, rows in events.items():
        secs = [r for r in rows if r[1] == "sec"]
        if not secs or t < secs[0][0] - 1500 or t > secs[-1][0] + 1500:
            continue
        prior = [r for r in secs if r[0] <= t + 500]
        if prior:
            best = (launch, int(prior[-1][3].get("res", 0)))
    return best


def curve_report(events, curve):
    groups = {}
    for row in curve:
        step = step_of(row["t"], events)
        if step:
            groups.setdefault(step, []).append(row)
    print("== Curve: the worst second of each step (w: most a thread waited for a CPU in one 10 ms "
          "sample; s: its total wait in a second; r: longest stretch it ran without a break; "
          "d: time in D state; all ms)")
    for (launch, res), rows in groups.items():
        evs = [e for e in events.get(launch, []) if e[1] == "pre"]
        pres = []
        for e in evs:
            st = step_of(e[0], {launch: events[launch]})
            if st and st[1] == res:
                pres.append(float(e[2][1]))
        waits = [float(e[3].get("wait", 0)) for e in events.get(launch, []) if e[1] == "sec"
                 and int(e[3].get("res", 0)) == res]
        stuck = max((max(r.get("stuck", [0])) for r in rows), default=0)
        roy = [r.get("roy", 0) for r in rows]
        print(f"\n-- {launch} at {res}x: {len(rows)} s")
        print(f"   Azahar: XR calls >= {STALL_MS} ms: {len(pres)}"
              + (f" (worst {max(pres):.0f} ms)" if pres else "")
              + (f"; slowest xrWaitFrame a second: median {statistics.median(waits):.1f}, max {max(waits):.1f} ms"
                 if waits else ""))
        print(f"   sampler late max {max(r.get('late', 0) for r in rows):.1f} ms; a CPU with no tick: "
              f"{stuck} ms{'  <-- STALL' if stuck >= STALL_MS else ''}")
        print(f"   controller IRQs/s min {min(roy)} median {statistics.median(roy):.0f}; GPU "
              f"{statistics.median([r.get('gpu_mhz', 0) for r in rows]):.0f} MHz median, "
              f"{max(r.get('gpu_c', 0) for r in rows):.1f} C max, GPU cooling max {max(r.get('gcool', 0) for r in rows)}")
        if not pres and len(rows) >= 20 and statistics.median(roy) == 0:
            print("   INCONCLUSIVE: no controller dongle interrupts in this step")
        for lab in KEY:
            vals = [r["threads"][lab] for r in rows if lab in r["threads"]]
            if not vals:
                continue
            w = max(v[0] for v in vals)
            s = max(v[1] for v in vals)
            r = max(v[2] for v in vals)
            d = max(v[3] for v in vals)
            flag = "  <--" if w >= 20 or r >= 50 or d >= 100 else ""
            print(f"   {lab:28s} w{w:6.1f} s{s:6.0f} r{r:5d} d{d:5d}{flag}")


def window_report(path):
    lines = open(path, errors="replace").read().splitlines()
    trigger = lines[0][len("# trigger: "):]
    labels = {}
    for item in lines[1].split()[2:]:
        i, _, lab = item.partition("=")
        labels[int(i)] = lab
    samples = []
    for line in lines[3:]:
        head, *rest = line.split("|")
        t, late = (float(x) for x in head.split()[:2])
        timer = [int(x) for x in rest[0].split()]
        idle = [int(x) for x in rest[1].split()]
        busy = [int(x) for x in rest[2].split()]
        roy = int(rest[3].split()[0])
        threads = []
        for tok in rest[4].split():
            st = tok[0]
            cpu, run, wait, wchan = tok[1:].split(":", 3)
            threads.append((st, int(cpu), int(run), int(wait), wchan))
        samples.append((t, late, timer, idle, busy, roy, threads))
    if len(samples) < 2:
        return
    trig_i = max(0, len(samples) - 300)  # afsample writes 3 s after the trigger
    t0 = samples[trig_i][0]
    print(f"\n== {os.path.basename(path)}: {trigger}")
    # Who stopped first: for each key thread, when it last made progress before going quiet for
    # 200 ms or more around the trigger.
    keys = [i for i, lab in labels.items() if short(lab) in KEY]
    print("   last time each thread ran before a 200 ms+ gap (ms from the trigger; wchan while stopped):")
    order = []
    for i in keys:
        quiet_from = None
        for k in range(1, len(samples)):
            a, b = samples[k - 1][6], samples[k][6]
            if i >= len(a) or i >= len(b) or a[i][0] == "-" or b[i][0] == "-":
                continue
            ran = b[i][2] - a[i][2] > 200_000
            if ran:
                if quiet_from is not None and samples[k][0] - quiet_from >= 200 and quiet_from >= t0 - 2000:
                    break
                quiet_from = None
            elif quiet_from is None:
                quiet_from = samples[k - 1][0]
        else:
            if quiet_from is not None and samples[-1][0] - quiet_from < 200:
                quiet_from = None
        if quiet_from is not None and quiet_from >= t0 - 2000:
            k = min(range(len(samples)), key=lambda j: abs(samples[j][0] - quiet_from - 100))
            th = samples[k][6][i] if i < len(samples[k][6]) else ("?", 0, 0, 0, "?")
            order.append((quiet_from - t0, labels[i], th[0], th[4]))
    for dt, lab, st, wchan in sorted(order):
        print(f"     {dt:+8.0f}  {lab:32s} {st} {wchan}")
    if not order:
        print("     none of them stopped for 200 ms")
    # CPUs with no tick, and the sampler's own lateness, around the trigger.
    ncpu = len(samples[0][2])
    for c in range(ncpu):
        run = best = 0
        best_at = None
        for k in range(1, len(samples)):
            a, b = samples[k - 1], samples[k]
            none = a[2][c] == b[2][c] and a[3][c] == b[3][c] and a[4][c] == b[4][c]
            run = run + (b[0] - a[0]) if none else 0
            if run > best:
                best, best_at = run, b[0] - t0
        if best >= STALL_MS:
            print(f"   CPU{c}: no tick for {best:.0f} ms (ending {best_at:+.0f} ms)  <-- STALL")
    late = max(samples, key=lambda s: s[1])
    print(f"   sampler (CPU 7) woke {late[1]:.0f} ms late at {late[0] - t0:+.0f} ms")
    roys = [(samples[k][0] - t0, samples[k][5] - samples[k - 1][5]) for k in range(1, len(samples))]
    gap = run = 0
    gap_at = None
    for dt, d in roys:
        run = run + 10 if d == 0 else 0
        if run > gap:
            gap, gap_at = run, dt
    print(f"   controller IRQ: longest gap {gap} ms (ending {gap_at:+.0f} ms)" if gap_at is not None else "")


def main():
    run = sys.argv[1] if len(sys.argv) > 1 else "."
    events = read_events(run)
    curve = read_curve(run)
    log = os.path.join(run, "run.log")
    if os.path.exists(log):
        print("== run.log\n" + open(log).read().rstrip())
    curve_report(events, curve)
    for path in sorted(glob.glob(os.path.join(run, "sampler", "window-*.txt"))):
        window_report(path)


if __name__ == "__main__":
    main()
