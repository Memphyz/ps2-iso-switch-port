#!/usr/bin/env python3
"""Repair a function map: switches cut in pieces, and functions that start one instruction late.

1. Join functions that the map cuts after the `jr $reg` of a switch statement.

Map exporters often take the first case of a jump table for a new function, because a data word points to it. The
recompiler only resolves a table whose targets are inside the function, so the other cases end in "no function at pc" and
the guest thread dies without a message.

2. Move a start back when the map begins at `addiu $sp, $sp, -n` but one instruction comes before it (the compiler
schedules some there). Only calls through a pointer hit this: the pointer names an address outside every function.

fix_funcmap.py <elf> <funcmap.csv> [--write]   (without --write it only lists)
"""
import csv
import struct
import sys

JR_RA = 0x03E00008


def load(path):
    data = open(path, 'rb').read()
    offset, count = struct.unpack_from('<I', data, 28)[0], struct.unpack_from('<H', data, 44)[0]
    words = {}
    for i in range(count):
        kind, off, vaddr, _, size = struct.unpack_from('<5I', data, offset + i * 32)
        if kind == 1:
            for a in range(0, size - 3, 4):
                words[vaddr + a] = struct.unpack_from('<I', data, off + a)[0]
    return words


def is_jr(x):
    return x & 0xFC1FFFFF == 8 and x != JR_RA


def switch_jr(words, address, start):
    """`jr $r` that jumps through a table: $r was loaded by `lw` from a sum with an index, and the frame is still open."""
    reg = words[address] >> 21 & 31
    loaded = None
    for a in range(address - 4, max(start, address - 48) - 4, -4):
        x = words[a]
        if x >> 16 == 0x27BD and not x & 0x8000:  # addiu $sp, $sp, +n: a tail call
            return False
        if loaded is None and x >> 26 == 0x23 and x >> 16 & 31 == reg:
            loaded = x >> 21 & 31
        elif loaded is not None and x & 0xFC0007FF == 0x21 and x >> 11 & 31 == loaded:  # addu base, index, table
            return True
    return False


def main():
    words = load(sys.argv[1])
    with open(sys.argv[2], newline='') as f:
        rows = list(csv.reader(f))
    head, rows = rows[0], sorted(([r[0], int(r[1], 16), int(r[2], 16)] for r in rows[1:] if r), key=lambda r: r[1])
    called = {(a + 4 & 0xF0000000) | (x & 0x3FFFFFF) << 2 for a, x in words.items() if x >> 26 == 3}
    late = 0
    for before, row in zip([None] + rows, rows):
        first = row[1] - 4
        if (row[1] & 7 == 4 and words.get(row[1], 0) >> 16 == 0x27BD and words.get(row[1], 0) & 0x8000 and
                words.get(first, 0) and (before is None or before[2] <= first)):
            row[1] = first
            row[0] = 'FUN_%08x' % first if row[0].startswith('FUN_') else row[0]
            late += 1
    print(late, 'starts moved back one instruction')
    out, merged, kept = [], 0, []
    for row in rows:
        if out:
            name, start, end = out[-1]
            jr = next((a for a in (end - 8, end - 12, end - 16) if a >= start and is_jr(words.get(a, 0))), None)
            if jr is not None and 0 <= row[1] - (jr + 8) <= 12:
                if row[1] not in called and switch_jr(words, jr, start):
                    out[-1][2] = row[2]
                    merged += 1
                    continue
                kept.append((name, jr, row[0]))
        out.append(list(row))
    print(merged, 'pieces joined;', len(kept), 'other jr ends kept')
    for name, jr, following in kept:
        print('  kept: %s jr at 0x%x, then %s' % (name, jr, following))
    open_ends = [r for r, n in zip(out, out[1:]) if n[1] not in called and n[1] - r[2] < 8 and
                 not any(words.get(a, 0) == JR_RA or words.get(a, 0) >> 26 == 2 or is_jr(words.get(a, 0)) or words.get(a, 0) >> 16 == 0x1000
                         for a in (r[2] - 8, r[2] - 12, r[2] - 16))]
    print(len(open_ends), 'functions still end without a jump:', ' '.join('0x%x' % r[1] for r in open_ends[:40]))
    if '--write' in sys.argv:
        with open(sys.argv[2], 'w', newline='') as f:
            writer = csv.writer(f, lineterminator='\n')
            writer.writerow(head)
            for name, start, end in out:
                writer.writerow([name, '0x%08X' % start, '0x%08X' % end, end - start])


if __name__ == '__main__':
    main()
