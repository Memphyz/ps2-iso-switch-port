#!/usr/bin/env python3
"""Visit every God of War II zone on the PC build and capture the VU1 microcode it uploads.

    py switch/gow2/tools/capture_zones.py <ps2EntryRunner.exe> <out dir> [--jobs 3] [--stay 20] [--zones A,B,...]

Each job runs hidden and muted, plays the opening with the pad script and then jumps with GOW_WARP (gow2_warp.h).
A zone that hangs or crashes is tried once more straight after the small zone BOG05 and then reported. Zones done are
kept in <out dir>/done.txt, so the run can be repeated to continue. <out dir>/dyn.txt gets the targets of the VU1 jumps
through a register (vu1_regions.py --dyn).
"""
import argparse
import os
import re
import struct
import subprocess
import threading
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
DATA = os.path.join(ROOT, "build", "gow2-pc", "data", "gow2")
GROUPS = ("RHOD", "PEGA", "BOG", "ISLE", "SPIR", "ATLAS", "PAL", "ZEUS", "FREE", "CMBT")
HUB = "BOG05"
PAD = ("15:start,20-170/3:x,180-9000/1:sq,180-9000/2.7:tri,180-9000/11:x,183-9000/13:o,185-9000/17:lup,"
       "190-9000/19:lright,195-9000/23:ldown,200-9000/29:lleft,187-9000/7:r1")


def zone_names():
    with open(os.path.join(DATA, "discs", "usa", "GODOFWAR.TOC"), "rb") as f:
        toc = f.read()
    names = [toc[4 + 36 * i:28 + 36 * i].split(b"\0")[0].decode("latin1") for i in range(struct.unpack_from("<I", toc)[0])]
    zones = [m.group(1) for m in (re.fullmatch(r"((?:%s)\d+)\.WAD" % "|".join(GROUPS), n.upper()) for n in names) if m]
    return sorted(set(zones), key=lambda z: (GROUPS.index(re.match(r"[A-Z]+", z).group()), int(re.search(r"\d+", z).group())))


class Queue:
    def __init__(self, zones, out):
        self.lock, self.out, self.done_path = threading.Lock(), out, os.path.join(out, "done.txt")
        done = set(open(self.done_path).read().split()) if os.path.exists(self.done_path) else set()
        self.zones, self.tries, self.failed = [z for z in zones if z not in done], {}, []

    def take(self, count):
        with self.lock:
            part, self.zones = self.zones[:count], self.zones[count:]
            return part

    def finish(self, zone):
        with self.lock, open(self.done_path, "a") as f:
            f.write(zone + "\n")

    def give_back(self, zones, culprit):
        with self.lock:
            rest = [z for z in zones if z != culprit]
            if culprit:
                self.tries[culprit] = self.tries.get(culprit, 0) + 1
                (self.failed if self.tries[culprit] > 1 else rest).append(culprit)
            self.zones = rest + self.zones


def run(args, queue, job):
    number = 0
    while True:
        zones = queue.take(args.batch)
        if not zones:
            return
        number += 1
        folder = os.path.join(args.out, "job%d" % job)
        os.makedirs(folder, exist_ok=True)
        log_path = os.path.join(folder, "run%d.log" % number)
        # RHOD30 is the one exit from the opening that always fits; the hub leaves most of the 20 MB level heap free
        plan = ["RHOD30@5", HUB + "@5"]
        for zone in zones:
            plan += ["%s@%d" % (zone, args.stay), HUB + "@4"]
        env = dict(os.environ, GOW_WINDOW_HIDDEN="1", GOW_AUDIO="0", PS2X_GS_WORKER="1", GOW_GS_FINISH_ASINCRONO="1",
                   GOW_GS_EARLY_FINISH="1", TOBIICHI_PANORAMICO="16:9", GOW_VU1N_X64="0", GOW_VU1_CAPTURE_MISSES="1",
                   GOW_VU1_CAPTURA=os.path.join(DATA, "vu1_capture"), GOW_VU1N_INLINE_CHAIN="0",
                   GOW_VU1_EDGES=os.path.join(folder, "edges.txt"), GOW_PERF_DIAG="1", GOW_PERF_FRAME_PC="0x14E380",
                   GOW_ICONOS="0", GOW2_PAD_SCRIPT=PAD, GOW_WARP=";".join(plan), GOW_WARP_DELAY="2")
        left, current, requested = list(zones), None, time.time()
        with open(log_path, "wb") as log:
            game = subprocess.Popen([args.exe, os.path.join(DATA, "discs", "usa", "SCUS_974.81")], cwd=folder, env=env,
                                    stdout=log, stderr=subprocess.STDOUT)
        try:
            with open(log_path, "r", encoding="utf-8", errors="replace") as log:
                failure = None
                while failure is None:
                    line = log.readline()
                    if not line:
                        if game.poll() is not None:
                            failure = "exit %s" % game.returncode
                        elif time.time() - requested > (420 if current is None else 110 + args.stay):
                            failure = "stuck"
                        time.sleep(0.5)
                        continue
                    if "missing-target" in line:
                        failure = "crash"
                    elif "[gow-warp] timeout" in line:
                        failure = "timeout"
                    elif "[gow-warp] done" in line:
                        break
                    elif (m := re.search(r"\[gow-warp\] (request|arrived) (\w+)", line)):
                        requested = time.time()
                        if m[1] == "request":
                            # the request for the next zone means the last one stayed up for its whole time
                            if current in left and current != m[2]:
                                left.remove(current)
                                queue.finish(current)
                                print("job%d %s ok" % (job, current), flush=True)
                            current = m[2]
        finally:
            game.kill()
            game.wait()
        if left or failure:
            culprit = current if current in left else (left[0] if left else None)
            print("job%d %s: %s (run%d)" % (job, culprit, failure, number), flush=True)
            queue.give_back(left, culprit)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("exe")
    parser.add_argument("out")
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--stay", type=int, default=20)
    parser.add_argument("--batch", type=int, default=14)
    parser.add_argument("--zones", default="")
    args = parser.parse_args()
    args.exe, args.out = os.path.abspath(args.exe), os.path.abspath(args.out)
    os.makedirs(args.out, exist_ok=True)
    queue = Queue(args.zones.split(",") if args.zones else zone_names(), args.out)
    captures = os.path.join(DATA, "vu1_capture")
    print("%d zones, %d captures" % (len(queue.zones), len(os.listdir(captures))), flush=True)
    jobs = [threading.Thread(target=run, args=(args, queue, n + 1)) for n in range(args.jobs)]
    for job in jobs:
        job.start()
    for job in jobs:
        job.join()
    edges = set()
    for n in range(args.jobs):
        path = os.path.join(args.out, "job%d" % (n + 1), "edges.txt")
        if os.path.exists(path):
            edges.update(open(path).read().splitlines())
    with open(os.path.join(args.out, "dyn.txt"), "w") as f:
        f.write("".join(line + "\n" for line in sorted(edges)))
    print("%d VU1 jump targets" % len(edges))
    print("failed:", " ".join(queue.failed) or "none")
    print("%d captures" % len(os.listdir(captures)))


if __name__ == "__main__":
    main()
