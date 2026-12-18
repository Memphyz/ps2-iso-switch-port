"""Share of one thread's busy samples per real function (symbol table, not inlined names), self and inclusive.

    py switch/ghostrider/tools/profile_symbols.py <gow.elf> <t5-1.txt> [t5-2.txt ...] [--top n] [--lines symbol]

profile_report.py names the innermost inlined helper (vld1q_f32...); this one says which function it was inlined in.
Samples stopped in a kernel wait are left out of the percentages. --lines splits one function by source line.
"""
import bisect
import collections
import re
import subprocess
import sys

BIN = "C:/devkitPro/devkitA64/bin/aarch64-none-elf-"
args = sys.argv[1:]
top, lines = 40, None
if "--top" in args:
    i = args.index("--top"); top = int(args[i + 1]); del args[i:i + 2]
if "--lines" in args:
    i = args.index("--lines"); lines = args[i + 1]; del args[i:i + 2]
elf, files = args[0], args[1:]
starts, names = [], []
for line in subprocess.run([BIN + "nm", "-nC", "--defined-only", elf], capture_output=True, text=True, errors="replace").stdout.splitlines():
    m = re.match(r"([0-9a-f]+) [tTwWiu] (.*)", line)
    if m and not m[2].startswith("$"):
        starts.append(int(m[1], 16)); names.append(m[2])


def name(a):
    i = bisect.bisect_right(starts, a) - 1
    return re.sub(r"\(.*", "", names[i]) if i >= 0 else "?"


self_, incl, hot, busy, waits = collections.Counter(), collections.Counter(), collections.Counter(), 0, 0
for path in files:
    for line in open(path):
        p = line.split()
        if not p:
            continue
        n, chain = int(p[0]), [int(x, 16) for x in p[1:] if x.lower() != "ffffffff"]
        if not chain:
            continue
        fn = [name(a) for a in chain]
        if re.match(r"svc(Wait|Sleep|Arbitrate)", fn[0]):
            waits += n
            continue
        busy += n
        self_[fn[0]] += n
        for f in set(fn):
            incl[f] += n
        if lines and fn[0] == lines:
            hot[chain[0]] += n
print(f"busy {busy}, waiting {waits} ({100 * waits / max(1, busy + waits):.0f}%)")
print("== self"); [print(f"{100 * n / busy:5.1f}%  {f[:110]}") for f, n in self_.most_common(top)]
print("== inclusive"); [print(f"{100 * n / busy:5.1f}%  {f[:110]}") for f, n in incl.most_common(top)]
if hot:
    a = [x for x, _ in hot.most_common(14)]
    out = subprocess.run([BIN + "addr2line", "-e", elf] + [hex(x) for x in a], capture_output=True, text=True).stdout.split("\n")
    print("== lines"); [print(f"{100 * hot[x] / busy:5.1f}%  {l[-100:]}") for x, l in zip(a, out)]
