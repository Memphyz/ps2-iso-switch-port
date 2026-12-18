#!/usr/bin/env python3
"""Write every VU1 program of the executable as a micro memory image, without playing.

    vu1_programs.py <executable> <out folder> [--check <folder of captured images>]

The executable holds its microcode ready to send: runs of VIF MPG codes, each followed by its data. A program starts at
address 0 and goes on while each piece continues the one before. Those of up to 4 KB belong to VU0, which runs the same
native blocks. The images (elfprog_NN.bin and elfvu0_NN.bin, the rest of the 16 KB zero) go to the folder vu1n_gen.py and vu1_regions.py read. --check says whether each
image captured in the game holds one of the programs whole.
"""
import glob
import os
import struct
import sys

SIZE = 16384


def main():
    data = open(sys.argv[1], 'rb').read()
    words = struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])

    def piece(i):  # (destination, pairs) when words[i] is an MPG code with VU code behind it
        w = words[i]
        if w >> 24 != 0x4A or i % 2 == 0:  # the code ends a quadword half: its data is aligned to 8 bytes
            return None
        destination, pairs = (w & 0xFFFF) * 8, (w >> 16 & 0xFF) or 256
        if destination + pairs * 8 > SIZE or i + 1 + pairs * 2 > len(words):
            return None
        uppers = [words[i + 2 + 2 * k] for k in range(pairs)]
        good = sum((u >> 25) & 3 == 0 and u & 0x7FF != 0 for u in uppers)
        return (destination, pairs) if good >= 0.95 * pairs else None

    programs, current, expected = [], b'', None
    i = 0
    while i < len(words):
        found = piece(i)
        if not found:
            i += 1
            continue
        destination, pairs = found
        code = data[(i + 1) * 4:(i + 1 + pairs * 2) * 4]
        if destination == expected:
            current += code
        else:
            if current:
                programs.append(current)
            current = code
        expected = destination + pairs * 8
        i += 1 + pairs * 2
    if current:
        programs.append(current)
    programs = sorted(dict.fromkeys(programs), key=lambda p: len(p) <= 4096)  # VU1 first, each group in file order
    os.makedirs(sys.argv[2], exist_ok=True)
    for number, program in enumerate(programs):
        with open(os.path.join(sys.argv[2], ('elfprog_%02d.bin' if len(program) > 4096 else 'elfvu0_%02d.bin') % number), 'wb') as f:
            f.write(program.ljust(SIZE, b'\0'))
    print(len(programs), 'programs')
    if '--check' in sys.argv:
        seen, without = set(), []
        for path in glob.glob(os.path.join(sys.argv[sys.argv.index('--check') + 1], '*.bin')):
            image = open(path, 'rb').read()
            whole = [n for n, p in enumerate(programs) if len(p) > 4096 and image.startswith(p)]
            seen.update(whole)
            if not whole:
                without.append(os.path.basename(path))
        print('seen in the game:', len(seen), '| images without a whole program:', without)


if __name__ == '__main__':
    main()
