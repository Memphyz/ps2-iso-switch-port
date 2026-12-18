#!/usr/bin/env python3
"""Where the VU1 regions spend their time, by block and by kind of work.

    py switch/ghostrider/tools/region_hot.py <elf> <regions dir> <t1-N.txt>... [--region NAME]

Maps GOW_NX_PROFILE's VU1 samples (t1-*.txt) to the generated region source
lines. Without --region: the regions' share and the kinds of work. With it: the
region's blocks, with their VU1 address and the lines that cost most."""
import argparse, collections, re, subprocess

TOOL = "C:/devkitPro/devkitA64/bin/aarch64-none-elf-addr2line.exe"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("elf"); ap.add_argument("regions"); ap.add_argument("samples", nargs="+")
    ap.add_argument("--region"); ap.add_argument("--top", type=int, default=25)
    a = ap.parse_args()
    count = collections.Counter()
    for path in a.samples:
        for line in open(path):
            p = line.split()
            if len(p) > 1 and p[1].lower() != "ffffffff":
                count[int(p[1], 16)] += int(p[0])
    total = sum(count.values())
    out = subprocess.run([TOOL, "-e", a.elf, "-i", "-a"], input="\n".join(map(hex, sorted(count))),
                         capture_output=True, text=True).stdout.splitlines()
    frames, cur = {}, None
    for line in out:
        if re.match(r"0x[0-9a-f]+$", line):
            cur = int(line, 16); frames[cur] = []
        else:
            frames[cur].append(line.split(" (")[0].replace("\\", "/"))
    files, where = {}, {}

    def load(name):
        text = open(f"{a.regions}/{name}", errors="replace").read().splitlines()
        region = block = pc = None; index = [None]
        for t in text:
            if m := re.search(r"uint32_t (r\w+)_run\(", t): region, block, pc = m[1], "entry", None
            elif m := re.match(r"\s*(B\d+):", t): block, pc = m[1], None
            elif m := re.search(r"// pair \d+ pc=(0x\w+)", t): pc = m[1]
            elif re.match(r"\s*leave:", t): block, pc = "leave", None
            index.append((region, block, pc, t.strip()))
        files[name] = index

    regions, blocks, lines, first = (collections.Counter() for _ in range(4))
    first = {}
    for addr, fr in frames.items():
        hit = [x for x in fr if "vu1n_region" in x]
        m = re.search(r"(vu1n_region\d+\.cpp):(\d+)", hit[-1]) if hit else None
        if not m: regions["(outside)"] += count[addr]; continue
        if m[1] not in files: load(m[1])
        region, block, pc, text = files[m[1]][int(m[2])]
        regions[region] += count[addr]
        if region == a.region:
            blocks[block] += count[addr]; lines[block, pc, text[:120]] += count[addr]
    if not a.region:
        for k, v in regions.most_common(a.top): print(f"{100*v/total:5.1f}%  {k}")
        return
    for index in files.values():
        for e in index[1:]:
            if e[0] == a.region and e[2]: 
                lo, hi = first.get(e[1], (e[2], e[2])); first[e[1]] = (lo, e[2])
    whole = sum(blocks.values()); print(f"{a.region}: {100*whole/total:.1f}% of the thread")
    for k, v in blocks.most_common(a.top): print(f"{100*v/whole:5.1f}%  {k:6} {first.get(k, '')}")
    print("lines:")
    for (b, pc, t), v in lines.most_common(a.top): print(f"{100*v/whole:5.1f}%  {b} {pc} {t}")


main()
