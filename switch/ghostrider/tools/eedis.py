"""Disassemble the EE executable or an IRX.
usage: python eedis.py <elf> <start hex> <end hex>      EE virtual addresses, or IRX module offsets (--irx)
       python eedis.py <elf> --callers <addr hex>       jal sites of an EE function
"""
import struct, sys
from capstone import Cs, CS_ARCH_MIPS, CS_MODE_MIPS64, CS_MODE_MIPS32, CS_MODE_LITTLE_ENDIAN
d = open(sys.argv[1], 'rb').read()
phoff, = struct.unpack_from('<I', d, 0x1C); phent, phnum = struct.unpack_from('<HH', d, 0x2A)
segs = [struct.unpack_from('<8I', d, phoff + i * phent) for i in range(phnum)]
irx = '--irx' in sys.argv
def read(a, n):
    for t, off, va, _, fs, *_r in segs:
        if t == 1 and va <= a < va + fs: return d[off + a - va:off + a - va + n]
    raise SystemExit('address outside the file')
md = Cs(CS_ARCH_MIPS, (CS_MODE_MIPS32 if irx else CS_MODE_MIPS64) | CS_MODE_LITTLE_ENDIAN)
if '--callers' in sys.argv:
    want = int(sys.argv[3], 16)
    for t, off, va, _, fs, *_r in segs:
        if t != 1: continue
        for i in range(0, fs - 3, 4):
            w, = struct.unpack_from('<I', d, off + i)
            if w >> 26 in (2, 3) and (w & 0x3FFFFFF) << 2 == want: print('%08x %s' % (va + i, 'j' if w >> 26 == 2 else 'jal'))
    raise SystemExit
a, e = int(sys.argv[2], 16), int(sys.argv[3], 16)
while a < e:
    raw = read(a, 4); w, = struct.unpack('<I', raw)
    ins = next(md.disasm(raw, a), None)
    op = w >> 26
    txt = f'{ins.mnemonic} {ins.op_str}' if ins else '.word'
    if op in (0x1E, 0x1F): # lq / sq, which capstone does not know
        txt = '%s $%d, %d($%d)' % ('lq' if op == 0x1E else 'sq', w >> 16 & 31, (w & 0xFFFF) - (0x10000 if w & 0x8000 else 0), w >> 21 & 31)
    print('%08x %08x  %s' % (a, w, txt)); a += 4
