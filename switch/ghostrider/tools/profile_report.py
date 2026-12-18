"""Names the samples of switch/ghostrider/src/gow_nx_profile.cpp.

    py switch/ghostrider/tools/profile_report.py <gow.elf> <tN.txt> [top]

Prints the functions where the thread was (self) and the callers one and two
levels up, each with its share of the samples. addr2line comes from
devkitA64 (DEVKITPRO, else C:/devkitPro).
"""
import collections
import os
import subprocess
import sys

elf, path = sys.argv[1], sys.argv[2]
top = int(sys.argv[3]) if len(sys.argv) > 3 else 15
tool = "C:/devkitPro/devkitA64/bin/aarch64-none-elf-addr2line.exe"
if not os.path.exists(tool):
    tool = os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitA64/bin/aarch64-none-elf-addr2line")
rows = []
for line in open(path):
    parts = line.split()
    if parts:
        rows.append((int(parts[0]), [int(x, 16) for x in parts[1:]]))
addresses = sorted({a for _, chain in rows for a in chain[:3] if a != 0xFFFFFFFF})
names = {}
# addresses go through stdin: on Windows a command line holds at most 32 K characters
if addresses:
    out = subprocess.run([tool, "-f", "-C", "-e", elf], input="\n".join(hex(a) for a in addresses) + "\n",
                         capture_output=True, text=True).stdout.splitlines()
    for i, a in enumerate(addresses):
        names[a] = out[2 * i][:110]
total = sum(count for count, _ in rows)
for depth, title in ((0, "self"), (1, "caller"), (2, "caller 2")):
    sums = collections.Counter()
    for count, chain in rows:
        a = chain[depth] if len(chain) > depth else None
        sums["(outside gow)" if a in (None, 0xFFFFFFFF) else names.get(a, hex(a))] += count
    print(f"== {title} ({total} samples)")
    for name, count in sums.most_common(top):
        print(f"{100.0 * count / total:5.1f}%  {name}")
