"""Find functions of one IRX build in another: python irx_match.py <known.irx> <other.irx> <offset hex>...
Compares instructions with jump targets, immediates and load offsets masked, over the first 48 words."""
import struct, sys
def image(p):
    d = open(p, 'rb').read()
    phoff, = struct.unpack_from('<I', d, 0x1C); phent, phnum = struct.unpack_from('<HH', d, 0x2A)
    for i in range(phnum):
        s = struct.unpack_from('<8I', d, phoff + i * phent)
        if s[0] == 1: return d[s[1]:s[1] + s[4]]
def norm(w):
    op = w >> 26
    return w if op == 0 else w & 0xFC000000 if op in (2, 3) else w & 0xFFFF0000
a, b = image(sys.argv[1]), image(sys.argv[2]); N = 48
A = [norm(w) for (w,) in struct.iter_unpack('<I', a[:len(a) // 4 * 4])]
B = [norm(w) for (w,) in struct.iter_unpack('<I', b[:len(b) // 4 * 4])]
for o in sys.argv[3:]:
    i = int(o, 16) // 4; ref = A[i:i + N]
    best = sorted(((sum(x == y for x, y in zip(ref, B[j:j + N])), j * 4) for j in range(len(B) - N)), reverse=True)[:2]
    print(o, ' '.join('0x%04x:%d/%d' % (p, s, N) for s, p in best))
