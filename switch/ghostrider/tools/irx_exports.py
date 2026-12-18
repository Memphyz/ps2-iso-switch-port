"""Print an IRX's text size and its export tables (module offsets): python -I irx_exports.py <file.irx>..."""
import struct, sys
for path in sys.argv[1:]:
    d = open(path, 'rb').read()
    phoff, = struct.unpack_from('<I', d, 0x1C); phent, phnum = struct.unpack_from('<HH', d, 0x2A)
    segs = [struct.unpack_from('<8I', d, phoff + i * phent) for i in range(phnum)]
    load = next(s for s in segs if s[0] == 1)
    iop = next((s for s in segs if s[0] == 0x70000080), None)
    text = struct.unpack_from('<I', d, iop[1] + 12)[0] if iop else 0
    print(path, 'text=0x%x' % text, 'load offset=0x%x' % load[1])
    img = d[load[1]:load[1] + load[4]]
    i = 0
    while (i := img.find(struct.pack('<I', 0x41C00000), i)) >= 0:
        name = img[i + 12:i + 20].rstrip(b'\0')
        p, fns = i + 20, []
        while p + 4 <= len(img) and (w := struct.unpack_from('<I', img, p)[0]):
            fns.append(w); p += 4
        print('  export', name, 'version=0x%x' % struct.unpack_from('<I', img, i + 8)[0])
        for n, f in enumerate(fns):
            print('    %2d 0x%04x' % (n, f))
        i = p
