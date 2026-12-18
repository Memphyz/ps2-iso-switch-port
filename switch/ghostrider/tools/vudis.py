"""VU1 disassembler: vudis.py <16 KB microcode image> <start> <end> (byte addresses)"""
import struct
import sys

F = lambda m: ''.join(c for c, b in zip('xyzw', (8, 4, 2, 1)) if m & b)
S = lambda v, b: v - (1 << b) if v >> (b - 1) & 1 else v
U6 = {0x1c: 'MULq', 0x1d: 'MAXi', 0x1e: 'MULi', 0x1f: 'MINIi', 0x20: 'ADDq', 0x21: 'MADDq', 0x22: 'ADDi', 0x23: 'MADDi', 0x24: 'SUBq',
      0x25: 'MSUBq', 0x26: 'SUBi', 0x27: 'MSUBi', 0x28: 'ADD', 0x29: 'MADD', 0x2a: 'MUL', 0x2b: 'MAX', 0x2c: 'SUB', 0x2d: 'MSUB', 0x2e: 'OPMSUB', 0x2f: 'MINI'}
for i, n in enumerate(('ADD', 'SUB', 'MADD', 'MSUB', 'MAX', 'MINI', 'MUL')):
    for k in range(4):
        U6[i * 4 + k] = n + 'xyzw'[k]
UX = {}
for i, n in enumerate(('ADDA', 'SUBA', 'MADDA', 'MSUBA', None, None, 'MULA')):
    if n:
        for k in range(4):
            UX[(i, k)] = n + 'xyzw'[k]
UX.update({(4, 0): 'ITOF0', (4, 1): 'ITOF4', (4, 2): 'ITOF12', (4, 3): 'ITOF15', (5, 0): 'FTOI0', (5, 1): 'FTOI4', (5, 2): 'FTOI12', (5, 3): 'FTOI15',
           (7, 0): 'MULAq', (7, 1): 'ABS', (7, 2): 'MULAi', (7, 3): 'CLIP', (8, 0): 'ADDAq', (8, 1): 'MADDAq', (8, 2): 'ADDAi', (8, 3): 'MADDAi',
           (9, 0): 'SUBAq', (9, 1): 'MSUBAq', (9, 2): 'SUBAi', (9, 3): 'MSUBAi', (10, 0): 'ADDA', (10, 1): 'MADDA', (10, 2): 'MULA',
           (11, 0): 'SUBA', (11, 1): 'MSUBA', (11, 2): 'OPMULA', (11, 3): 'NOP'})


def upper(w):
    fs, ft, fd, m, op = w >> 11 & 31, w >> 16 & 31, w >> 6 & 31, w >> 21 & 15, w & 63
    fl = ''.join(c for c, b in zip('IEMDT', (31, 30, 29, 28, 27)) if w >> b & 1)
    if op >= 0x3c:
        n, d = UX.get((w >> 6 & 31, w & 3), '?'), 'ACC'
        if n == 'NOP':
            return 'nop' + ('[%s]' % fl if fl else '')
    else:
        n, d = U6.get(op, '?'), 'vf%d' % fd
    if n[:4] in ('ITOF', 'FTOI') or n == 'ABS':
        s = f'{n}.{F(m)} vf{ft}, vf{fs}'
    else:
        s = f'{n}.{F(m)} {d}, vf{fs}, vf{ft}'
    return s + ('[%s]' % fl if fl else '')


LO = {0: 'LQ', 1: 'SQ', 4: 'ILW', 5: 'ISW', 8: 'IADDIU', 9: 'ISUBIU', 0x10: 'FCEQ', 0x11: 'FCSET', 0x12: 'FCAND', 0x13: 'FCOR', 0x14: 'FSEQ', 0x15: 'FSSET',
      0x16: 'FSAND', 0x17: 'FSOR', 0x18: 'FMEQ', 0x1a: 'FMAND', 0x1b: 'FMOR', 0x1c: 'FCGET', 0x20: 'B', 0x21: 'BAL', 0x24: 'JR', 0x25: 'JALR', 0x28: 'IBEQ',
      0x29: 'IBNE', 0x2c: 'IBLTZ', 0x2d: 'IBGTZ', 0x2e: 'IBLEZ', 0x2f: 'IBGEZ'}
L6 = {0x30: 'IADD', 0x31: 'ISUB', 0x32: 'IADDI', 0x34: 'IAND', 0x35: 'IOR'}
LX = {(12, 0): 'MOVE', (12, 1): 'MR32', (13, 0): 'LQI', (13, 1): 'SQI', (13, 2): 'LQD', (13, 3): 'SQD', (14, 0): 'DIV', (14, 1): 'SQRT', (14, 2): 'RSQRT',
      (14, 3): 'WAITQ', (15, 0): 'MTIR', (15, 1): 'MFIR', (15, 2): 'ILWR', (15, 3): 'ISWR', (16, 0): 'RNEXT', (16, 1): 'RGET', (16, 2): 'RINIT', (16, 3): 'RXOR',
      (25, 0): 'MFP', (26, 0): 'XTOP', (26, 1): 'XITOP', (27, 0): 'XGKICK', (30, 3): 'WAITP', (28, 0): 'ESADD', (28, 1): 'ERSADD', (28, 2): 'ELENG', (28, 3): 'ERLENG',
      (30, 0): 'ESQRT', (30, 1): 'ERSQRT', (30, 2): 'ERCPR'}


def lower(w, pc):
    op, t, s, d, m = w >> 25, w >> 16 & 31, w >> 11 & 31, w >> 6 & 31, w >> 21 & 15
    if op == 0x40:
        f = w & 63
        if f in L6:
            return f'{L6[f]} vi{t}, vi{s}, {S(d, 5)}' if f == 0x32 else f'{L6[f]} vi{d}, vi{s}, vi{t}'
        n = LX.get((w >> 6 & 31, w & 3), '?%x' % w)
        if w == 0x8000033c:
            return 'nop'
        if n == 'DIV' or n == 'RSQRT':
            return f'{n} Q, vf{s}.{"xyzw"[w >> 21 & 3]}, vf{t}.{"xyzw"[w >> 23 & 3]}'
        return f'{n}.{F(m)} t{t}, s{s}'
    n = LO.get(op, '?%x' % op)
    if n in ('LQ', 'SQ', 'ILW', 'ISW'):
        i = S(w & 0x7ff, 11)
        return f'SQ.{F(m)} vf{s}, {i}(vi{t})' if n == 'SQ' else f'{n}.{F(m)} {"vf" if n == "LQ" else "vi"}{t}, {i}(vi{s})'
    if n in ('IADDIU', 'ISUBIU'):
        return f'{n} vi{t}, vi{s}, {(w & 0x7ff) | (w >> 10 & 0x7800):#x}'
    if 0x20 <= op <= 0x2f:
        return f'{n} vi{t}, vi{s} -> {(pc + 8 + S(w & 0x7ff, 11) * 8) & 0x3fff:#x}'
    return f'{n} vi{t} vi{s} {w & 0xffffff:#x}'


if __name__ == '__main__':
    data = open(sys.argv[1], 'rb').read()
    for pc in range(int(sys.argv[2], 0), int(sys.argv[3], 0), 8):
        lo, up = struct.unpack_from('<II', data, pc)
        imm = struct.unpack('<f', struct.pack('<I', lo))[0]
        print(f'{pc:04x}  {upper(up):34s} {"LOI %g" % imm if up >> 31 else lower(lo, pc)}')
