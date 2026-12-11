"""One benchmark run on the console, through nxagent.

    py switch/bench/bench.py <name> [--elf build/nx/ghclassic.elf]
    py switch/bench/bench.py --cleanup

The build must be configured with -DGHC_BENCH=ON (CMakeLists.txt). It runs as
the installed GH II complete edition, whose disc stays in the NSP's romfs:
its ELF, made an NSO, goes in Atmosphère's exefs override,
sdmc:/atmosphere/contents/<id>/exefs/main, and the title is opened from the
HOME menu. The bench build keeps its data in sdmc:/switch/ghc-bench (emptied
before each run, settings.ini from switch/bench/) and plays
switch/bench/song.dta by itself. The player's folders are never touched.
--cleanup takes the override away: the edition is the player's own again.

Time comes from the game's log: [diag] is written once a second, so the
seconds between two lines are the [diag] lines between them. Writes
build/bench/<name>.log and prints a summary.
"""
import argparse
import os
import re
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
AGENT = [sys.executable, str(ROOT / "nxagent" / "nxagent.py")]
if os.environ.get("BENCH_USB"):  # the agent over the cable (BENCH_USB=1)
    AGENT.append("--usb")
TITLE = "01004748C1A52000"  # GH Classic: Guitar Hero II (0500000047481000 before 2026-12-11)
OVERRIDE = f"/atmosphere/contents/{TITLE}"
REMOTE = "/switch/ghc-bench"
OUT = ROOT / "build" / "bench"
ELF2NSO = "C:/devkitPro/tools/bin/elf2nso.exe"
MARKS = ("main menu", "song loading", "song start", "song end", "score ok")


def agent(*args, check=True):
    env = dict(os.environ, MSYS_NO_PATHCONV="1")
    r = subprocess.run(AGENT + list(args), capture_output=True, env=env)
    if check and r.returncode:
        sys.exit(f"nxagent {' '.join(args)}: {r.stderr.decode(errors='replace').strip()}")
    return r.stdout.decode(errors="replace").replace("\r", "")


def prepare(elf, profile=False):
    OUT.mkdir(parents=True, exist_ok=True)
    nso = OUT / "main"
    subprocess.run([ELF2NSO, str(elf), str(nso)], check=True, capture_output=True)
    agent("put", str(nso), f"{OVERRIDE}/exefs/")
    for line in agent("ls", REMOTE, check=False).splitlines():
        # The cache (fonts baked, made_cache) stays: the boot measured is
        # the everyday one, not the first.
        if line.count("\t") == 2 and line.split("\t")[2] != "cache":
            agent("rm", f"{REMOTE}/{line.split(chr(9))[2]}")
    bench = Path(__file__).parent
    agent("put", str(bench / "settings.ini"), f"{REMOTE}/")
    if profile:  # switch/src/nx_profile.cpp: samples in profile/
        agent("put", str(bench / "settings.ini"), f"{REMOTE}/profile.on")
    agent("put", str(bench / "song.dta"), f"{REMOTE}/bench/")


def launch():
    agent("launch", "--title", TITLE)


def running():
    out = agent("app", check=False)
    return TITLE.lower() in out.lower()


def wait(timeout):
    t0 = time.time()
    time.sleep(20)
    while time.time() - t0 < timeout:
        log = agent("get", f"{REMOTE}/GHClassic.log", "-", check=False)
        if "[bench] score ok" in log or "[log] closed" in log or not running():
            break
        time.sleep(10)
    time.sleep(3)
    log = agent("get", f"{REMOTE}/GHClassic.log", "-", check=False)
    agent("close", check=False)
    return log


def summarize(name, log):
    lines = log.splitlines()
    second = 0
    mark = {}
    pace = []
    for line in lines:
        if line.startswith("[diag]"):
            second += 1
        m = re.search(r"\[bench\] (.+)$", line)
        if m and m.group(1).strip() not in mark:
            mark[m.group(1).strip()] = second
        m = re.search(r"\[pace\] presents (\d+): new (\d+), shown again (\d+), game frames skipped (\d+), "
                      r"hitches (\d+) \| gpu ([\d.]+)", line)
        if m and "song start" in mark and "song end" not in mark:
            pace.append(tuple(float(x) for x in m.groups()))
    r = {"name": name, "boot": mark.get("main menu")}
    print(f"\n== {name}")
    for k in MARKS:
        print(f"  {k:13} {mark.get(k, '-')!s:>5} s")
    if "song loading" in mark and "song start" in mark:
        r["loading"] = mark["song start"] - mark["song loading"]
    if pace:
        new = [p[1] for p in pace]
        r.update(fps=statistics.mean(new), below27=sum(n < 27 for n in new), min=min(new),
                 hitches=sum(p[4] for p in pace), gpu=statistics.mean(p[5] for p in pace))
        print(f"  song: {len(pace)} s, new frames/s {r['fps']:.2f}, below 27 fps {r['below27']} s, "
              f"worst {r['min']:.0f}, hitches {r['hitches']:.0f}, gpu {r['gpu']:.1f} ms")
    print(f"  boot (to main menu) {r['boot']} s, song loading {r.get('loading')} s, "
          f"score {'ok' if 'score ok' in mark else 'NOT CHECKED'}")
    clocks = re.findall(r"clocks: cpu (\d+) MHz, gpu (\d+)", log)
    print(f"  clocks at start {clocks[:1]}, raised again {len(re.findall('clocks raised again', log))} times")
    for line in lines:
        if "[scenario]" in line and "[bench]" not in line:
            print("  " + line)
    return r


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("name", nargs="?")
    ap.add_argument("--elf", default=str(ROOT / "build" / "nx" / "ghclassic.elf"))
    ap.add_argument("--timeout", type=float, default=600)
    ap.add_argument("--cleanup", action="store_true")
    ap.add_argument("--profile", action="store_true", help="liga o profiler e baixa as amostras")
    a = ap.parse_args()
    if a.cleanup:
        agent("rm", OVERRIDE, check=False)
        print("exefs override removed")
        return
    prepare(a.elf, a.profile)
    launch()
    log = wait(a.timeout)
    (OUT / f"{a.name}.log").write_text(log, encoding="utf-8")
    summarize(a.name, log)
    if a.profile:
        dest = OUT / f"{a.name}-profile"
        dest.mkdir(exist_ok=True)
        for line in agent("ls", f"{REMOTE}/profile").splitlines():
            if line.count("\t") == 2:
                name = line.split("\t")[2]
                agent("get", f"{REMOTE}/profile/{name}", str(dest / name))
        print(f"  profile in {dest}")


if __name__ == "__main__":
    main()
