"""Shown frames per second and busy threads per zone, from a live log with GOW_WARP, GOW_PERF_DIAG and GOW_GL_READBACK_DIAG.

    py switch/gow2/tools/zone_report.py [log]          the last launch in the log (build/gow2-live.log)

One line per stay: the game's own pace (guest_flip_hz), frames that reached the screen, and how full each thread was.
The first window after an arrival is left out: it holds part of the loading.
"""
import re
import sys

path = sys.argv[1] if len(sys.argv) > 1 else "build/gow2-live.log"
text = open(path, encoding="utf-8", errors="replace").read()
text = text[text.rfind("=== connection"):]
stays, zone, rows, shown = [], "opening", [], []


def flush():
    if len(rows) > 1:
        stays.append((zone, rows[1:], shown[1:]))


for line in text.splitlines():
    if m := re.search(r"\[gow-warp\] (request|arrived) (\w+)", line):
        flush()
        zone, rows, shown = (m[2] if m[1] == "arrived" else "(loading)"), [], []
    elif "[gow-perf]" in line:
        rows.append({k: float(v) for k, v in re.findall(r"(\w+)=([\d.]+)", line)})
    elif m := re.search(r"host frames=(\d+)", line):
        shown.append(int(m[1]) / 5)
flush()
print(f"{'zone':10} {'n':>3} {'fps':>5} {'min':>5} {'shown':>6} {'min':>5} {'VU1':>4} {'EE':>4} {'GS':>4}")
for name, r, s in stays:
    if name == "(loading)":
        continue
    fps = [x["guest_flip_hz"] for x in r]
    seconds = sum(x["window"] for x in r)
    busy = [sum(x[k] for x in r) / seconds / 10 for k in ("vu_ms", "ee_ms", "gs_ms")]
    s = s or [0]
    print(f"{name:10} {len(r):3} {sum(fps)/len(fps):5.1f} {min(fps):5.1f} {sum(s)/len(s):6.1f} {min(s):5.1f} "
          + " ".join(f"{b:3.0f}%" for b in busy))
