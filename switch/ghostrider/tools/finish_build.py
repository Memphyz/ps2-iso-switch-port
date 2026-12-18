#!/usr/bin/env python3
"""Finishes a Ninja build whose dependency log was lost (two ninjas in one
folder, or a kill): Ninja would rebuild every object without a record.

    py switch/ghostrider/tools/finish_build.py <build dir> <target> [-j N] [--newer-than FILE]... [--list]

Runs the target's own commands (ninja -t commands) and skips the objects that
are whole and newer than their source and than each --newer-than file. Name
there every header changed since the first object: nothing else checks headers."""
import argparse, concurrent.futures, os, re, subprocess, sys

BASH = "C:/devkitPro/msys2/usr/bin/bash.exe"
READELF = "C:/devkitPro/devkitA64/bin/aarch64-none-elf-readelf.exe"


def win(path, root):
    m = re.match(r"/([a-zA-Z])/(.*)", path)
    return f"{m[1]}:/{m[2]}" if m else os.path.join(root, path)


def shell(command, root):
    r = subprocess.run([BASH, "-l", "-s"], input=f"cd '{posix(root)}' && {command}\n", capture_output=True, text=True, errors="replace")
    return r.returncode, r.stdout + r.stderr


def posix(path):
    path = os.path.abspath(path).replace("\\", "/")
    return f"/{path[0].lower()}{path[2:]}"


def whole(path):
    r = subprocess.run([READELF, "-SW", path], capture_output=True, text=True, errors="replace")
    return r.returncode == 0 and not r.stderr.strip() and ".text" in r.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("build"); ap.add_argument("target"); ap.add_argument("-j", type=int, default=5)
    ap.add_argument("--newer-than", action="append", default=[]); ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    root = os.path.abspath(a.build)
    code, text = shell(f"ninja -t commands {a.target}", root)
    if code: sys.exit(text)
    floor = max([os.path.getmtime(p) for p in a.newer_than], default=0)
    compile_, rest, kept = [], [], 0
    for line in text.splitlines():
        m = re.search(r" -o (\S+\.o(?:bj)?) -c (\S+)", line)
        if not m:
            if line.startswith(("/", ": ", "cd ")): rest.append(line)
            continue
        obj, src = win(m[1], root), win(m[2], root)
        if os.path.exists(obj) and os.path.getmtime(obj) > max(floor, os.path.getmtime(src)) and whole(obj): kept += 1
        else: compile_.append((m[1], line))
    print(f"{kept} objects kept, {len(compile_)} to compile, {len(rest)} other commands", flush=True)
    if a.list:
        for o, _ in compile_: print("  ", o[-90:])
        for r in rest: print("  *", r[:150])
        return
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(a.j) as pool:
        jobs = {pool.submit(shell, c, root): o for o, c in compile_}
        for i, job in enumerate(concurrent.futures.as_completed(jobs), 1):
            code, out = job.result(); failed += code != 0
            print(f"[{i}/{len(jobs)}] {'FAILED ' if code else ''}{jobs[job][-70:]}", out[-1500:] if code else "", flush=True)
    if failed: sys.exit(f"{failed} failed")
    for command in rest:
        code, out = shell(command, root)
        if code: sys.exit(f"FAILED: {command[:300]}\n{out[-3000:]}")
    print("DONE", flush=True)


main()
