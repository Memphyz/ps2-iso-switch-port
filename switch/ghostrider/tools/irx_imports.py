"""List the library imports of IRX modules: usage: python -I irx_imports.py <file.irx>..."""
import struct, sys
for path in sys.argv[1:]:
    d = open(path, 'rb').read()
    print('==', path.replace('\\', '/').rsplit('/', 1)[-1], len(d))
    i = 0
    while True:
        i = d.find(struct.pack('<I', 0x41E00000), i)
        if i < 0:
            break
        name = d[i + 12:i + 20].rstrip(b'\0').decode('ascii', 'backslashreplace')
        ords, p = [], i + 20
        while p + 8 <= len(d) and struct.unpack_from('<I', d, p)[0] == 0x03E00008:
            ords.append(struct.unpack_from('<I', d, p + 4)[0] & 0xFFFF)
            p += 8
        print('  ', name, ords)
        i = p
