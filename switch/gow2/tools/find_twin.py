"""Finds God of War's functions in God of War II by their instructions (same engine, other addresses).

    py switch/gow2/tools/find_twin.py 13da10 17ed88 ...

Compares the assembly comments of the generated code, without absolute addresses, gp/lui offsets and jump targets.
Prints the closest functions with their similarity.
"""
import difflib
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "build")


def code(path):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"\s+// 0x[0-9a-f]+: 0x([0-9a-f]+)\s+(\S+)\s*(.*)", line)
        if not m or m[2] == "nop":
            continue
        op, args = m[2], m[3].split("(Delay")[0]
        if op in ("jal", "j"):
            args = ""
        elif op == "lui" or "$gp" in args:
            args = re.sub(r"0x[0-9A-Fa-f]+", "#", args)
        elif op.startswith("b"):
            pass
        out.append((op, re.sub(r"\s+", "", args)))
    return out


def load(tree):
    res = {}
    for path in glob.glob(os.path.join(ROOT, tree, "recomp", "out", "*_0x*.cpp")):
        res[re.search(r"_0x([0-9a-f]+)\.cpp$", path)[1]] = path
    return res


one, two = load("gow-pc/data/gow1"), load("gow2-pc/data/gow2")
wanted = {a: code(one[a]) for a in sys.argv[1:] if a in one or print(a, "not in God of War")}
pool = {a: code(p) for a, p in two.items() if os.path.getsize(p) < 400000}
for a, c in wanted.items():
    ops = [x[0] for x in c]
    best = []
    for b, d in pool.items():
        if abs(len(d) - len(c)) > max(3, len(c) // 5):
            continue
        s = difflib.SequenceMatcher(None, ops, [x[0] for x in d], autojunk=False)
        if s.real_quick_ratio() > 0.8 and s.quick_ratio() > 0.8 and s.ratio() > 0.8:
            best.append((round(difflib.SequenceMatcher(None, c, d, autojunk=False).ratio(), 3), b, os.path.basename(two[b])))
    print(a, len(c), "instructions ->", sorted(best, reverse=True)[:5])
