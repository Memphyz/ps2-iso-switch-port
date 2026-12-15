"""God of War II's GODOFWAR.TOC: list it, and point placeholder widescreen movies at the 4:3 ones.

usage: python -I switch/gow/tools/gow2_toc.py <extracted disc folder>          lists the movies
       python -I switch/gow/tools/gow2_toc.py <extracted disc folder> --fix    rewrites GODOFWAR.TOC (.orig kept)

Layout (God of War's is another one, gow-native-pc tools/disc/discfs.py):
  u32 count; count * {char name[24]; u32 size; u32 copies; u32 first}; u32 sectors[]
`first` indexes sectors[], `copies` consecutive ones hold the same data; a sector counts from the start of PART1.PAK.
A single-layer disc may carry its .PSW movies as one small clip repeated; with the widescreen option on (the port
always has it) the game plays those. Only clips shared byte for byte by several movies are taken as placeholders.
"""
import collections
import hashlib
import os
import shutil
import struct
import sys

SECTOR = 2048
ENTRY = struct.Struct('<24sIII')


def parse(raw):
    count, = struct.unpack_from('<I', raw, 0)
    entries = [list(ENTRY.unpack_from(raw, 4 + i * ENTRY.size)) for i in range(count)]
    start = 4 + count * ENTRY.size
    return entries, struct.unpack_from(f'<{(len(raw) - start) // 4}I', raw, start)


def name_of(entry):
    return entry[0].split(b'\0')[0].decode('latin1')


def main():
    folder, fix = sys.argv[1], '--fix' in sys.argv[2:]
    toc = os.path.join(folder, 'GODOFWAR.TOC')
    orig = toc + '.orig'
    raw = bytearray(open(orig if os.path.isfile(orig) else toc, 'rb').read())
    entries, sectors = parse(raw)
    index = {name_of(e): i for i, e in enumerate(entries)}
    digests = {}
    with open(os.path.join(folder, 'PART1.PAK'), 'rb') as pak:
        for name, i in index.items():
            if name.endswith('.PSW'):
                pak.seek(sectors[entries[i][3]] * SECTOR)
                digests[name] = hashlib.sha1(pak.read(entries[i][1])).hexdigest()
    shared = collections.Counter(digests.values())
    mapped = 0
    for name, digest in digests.items():
        movie = name[:-4] + '.PSS'
        placeholder = shared[digest] > 1
        print(f'{name:28} {entries[index[name]][1]:>11} {digest[:12]} {"placeholder" if placeholder else "real"}'
              f'{"" if movie in index else "  (no .PSS)"}')
        if placeholder and movie in index:
            struct.pack_into('<III', raw, 4 + index[name] * ENTRY.size + 24, *entries[index[movie]][1:])
            mapped += 1
    print(f'{len(entries)} entries, {len(digests)} widescreen movies, {mapped} placeholders' + (' mapped to .PSS' if fix else ''))
    if fix:
        if not os.path.isfile(orig):
            shutil.copy2(toc, orig)
        with open(toc, 'wb') as out:
            out.write(raw)


if __name__ == '__main__':
    main()
