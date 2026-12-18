"""Disassemble an IRX range with imports named and relocated data addresses resolved.
usage: python irx_dis.py <irx> <start hex> <end hex> | --imports lib#n  (call sites) | --callers <offset hex> | --word <offset hex> <count>"""
import struct, sys
from capstone import Cs, CS_ARCH_MIPS, CS_MODE_MIPS32, CS_MODE_LITTLE_ENDIAN
d = open(sys.argv[1], 'rb').read()
phoff, = struct.unpack_from('<I', d, 0x1C); phent, phnum = struct.unpack_from('<HH', d, 0x2A)
seg = [s for s in (struct.unpack_from('<8I', d, phoff + i * phent) for i in range(phnum)) if s[0] == 1][0]
img = d[seg[1]:seg[1] + seg[4]]
u = lambda o: struct.unpack_from('<I', img, o)[0]
stubs, i = {}, 0
while i < len(img) - 20:
    if u(i) == 0x41E00000:
        name = img[i + 12:i + 20].rstrip(b'\0').decode('latin1'); j = i + 20
        while u(j) == 0x03E00008: stubs[j] = '%s#%d' % (name, u(j + 4) & 0xFFFF); j += 8
        i = j
    else: i += 4
md = Cs(CS_ARCH_MIPS, CS_MODE_MIPS32 | CS_MODE_LITTLE_ENDIAN)
def jal(o):
    w = u(o); return (w & 0x3FFFFFF) << 2 if w >> 26 in (2, 3) else None
if sys.argv[2] in ('--imports', '--callers'):
    for o in range(0, len(img) - 3, 4):
        t = jal(o)
        if t is not None and (stubs.get(t) == sys.argv[3] if sys.argv[2] == '--imports' else t == int(sys.argv[3], 16)): print('%05x' % o)
    raise SystemExit
if sys.argv[2] == '--word':
    b = int(sys.argv[3], 16)
    for k in range(int(sys.argv[4])): print('%05x %08x' % (b + k * 4, u(b + k * 4)))
    raise SystemExit
hi = {}
for o in range(int(sys.argv[2], 16), int(sys.argv[3], 16), 4):
    w = u(o); ins = next(md.disasm(img[o:o + 4], o), None); t = jal(o); note = ''
    if t in stubs: note = '  ; ' + stubs[t]
    op, rs, rt, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, (w & 0xFFFF) - ((w & 0x8000) << 1)
    if op == 15: hi[rt] = (w & 0xFFFF) << 16
    elif op in (9, 0x23, 0x2B, 0x21, 0x25, 0x20, 0x24, 0x28, 0x29) and rs in hi: note = '  ; =%05x' % (hi[rs] + imm & 0xFFFFFFFF)
    print('%05x %08x  %s%s' % (o, w, '%s %s' % (ins.mnemonic, ins.op_str) if ins else '.word', note))
