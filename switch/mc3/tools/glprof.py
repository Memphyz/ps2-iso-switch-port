"""Where the GL thread's time goes, from nx_gl.c's samples (MC3_GL_SAMPLE=1).

    py switch/mc3/tools/glprof.py <elf> <glprof-N.txt>... [--callers NAME]

Each function's share of the samples; with --callers, who called NAME (by the
link register, so only right for a function that calls nothing itself) and the
eight above.
"""
import argparse
import bisect
import collections
import subprocess

NM = "C:/devkitPro/devkitA64/bin/aarch64-none-elf-nm.exe"

parser = argparse.ArgumentParser()
parser.add_argument("elf")
parser.add_argument("samples", nargs="+")
parser.add_argument("--callers")
parser.add_argument("--under", help="only samples with this function among the callers")
parser.add_argument("--depth", type=int, default=9, help="callers shown")
parser.add_argument("-n", type=int, default=45)
args = parser.parse_args()

symbols = []
for line in subprocess.run([NM, "-n", args.elf], capture_output=True, text=True, check=True).stdout.splitlines():
    part = line.split()
    if len(part) == 3 and part[1] in "tTwW" and not part[2].startswith("$"):
        symbols.append((int(part[0], 16), part[2]))
starts = [s[0] for s in symbols]


def name(offset):
    if offset == 0xFFFFFFFF:
        return "(outside)"
    i = bisect.bisect_right(starts, offset) - 1
    return symbols[i][1] if i >= 0 else hex(offset)


own, callers = collections.Counter(), collections.Counter()
for path in args.samples:
    for line in open(path):
        count, pc, lr, *up = line.split()
        function = name(int(pc, 16))
        if args.under and args.under not in [name(int(a, 16)) for a in (lr, *up) if int(a, 16)]:
            continue
        own[function] += int(count)
        if function == args.callers:
            chain = [int(lr, 16)] + [int(a, 16) for a in up if int(a, 16)]
            callers[" < ".join(name(a) for a in chain[:args.depth])] += int(count)
total = sum(own.values())
for function, count in (callers if args.callers else own).most_common(args.n):
    print(f"{100 * count / total:5.1f}%  {function}")
