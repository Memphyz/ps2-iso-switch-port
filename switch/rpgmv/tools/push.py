#!/usr/bin/env python3
"""Sends a folder to the console's SD card in one nxagent session (USB).

    py switch/rpgmv/tools/push.py <folder> <remote folder>

Development only: the NSP carries the game in its romfs. Only files that are
missing there, or of another size, are sent.
"""
import pathlib
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[3] / "nxagent"))
import nxagent  # noqa: E402


def main():
    local, remote = pathlib.Path(sys.argv[1]), "sdmc:" + sys.argv[2].rstrip("/")
    agent = nxagent.Agent(None, usb=True, key=nxagent.load_key())
    files = sorted(p for p in local.rglob("*") if p.is_file())
    folders = sorted({p.parent.relative_to(local).as_posix() for p in files})
    agent.text("MKDIR", remote)
    for f in folders:
        if f != ".":
            agent.text("MKDIR", f"{remote}/{f}")
    start, sent, skipped = time.time(), 0, 0
    for p in files:
        to = f"{remote}/{p.relative_to(local).as_posix()}"
        size = p.stat().st_size
        try:
            if str(size) in agent.text("STAT", to).split():
                skipped += 1
                continue
        except nxagent.AgentError:
            pass
        agent.put(str(p), to)
        sent += size
    agent.close()
    took = max(time.time() - start, 0.1)
    print(f"{len(files) - skipped} files sent, {skipped} already there, {sent / 1048576:.0f} MB in {took:.0f} s")


main()
