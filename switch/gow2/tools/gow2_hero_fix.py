"""Give Kratos back his head and his irises in the "Infernal edition" disc.

    py -I switch/gow2/tools/gow2_hero_fix.py <disc folder> [--undo]

The mod blanked the head texture (GFX_/PAL_kratos01_1) of R_HERO00.WAD (the
costume of Rhodes) and R_HERO01.WAD, and painted the menu's eyeball white
(R_SHELLA.WAD, kratos06_1). R_HERO02.WAD has the same 3D model with a whole
head: its texture goes into the two, and its eye into the menu's. Only the
extracted PART1.PAK changes; the bytes replaced are kept in
PART1.hero-backup for --undo.
"""
import os
import struct
import sys

disc = sys.argv[1]
toc = open(os.path.join(disc, "GODOFWAR.TOC"), "rb").read()
count = struct.unpack_from("<I", toc)[0]
sectors = 4 + 36 * count
entries = {}
for i in range(count):
    name = toc[4 + 36 * i:28 + 36 * i].split(b"\0")[0].decode().upper()
    entries[name] = struct.unpack_from("<III", toc, 28 + 36 * i)
pak_path = os.path.join(disc, "PART1.PAK")
backup_path = os.path.join(disc, "PART1.hero-backup")


def base(wad):
    return struct.unpack_from("<I", toc, sectors + 4 * entries[wad][2])[0] * 2048


def load(pak, wad):
    pak.seek(base(wad))
    return pak.read(entries[wad][0])


def texture(data, name):
    """offsets of the pixels and of the palette, and the size"""
    found = []
    for kind in (b"GFX_", b"PAL_"):
        at = -1
        while True:
            at = data.find(kind + name.encode() + b"\0", at + 1)
            if at < 0:
                raise SystemExit(f"{name} not found")
            if struct.unpack_from("<I", data, at + 24)[0] == 0xC:
                found.append(at + 24)
                break
    width, height = struct.unpack_from("<II", data, found[0] + 4)
    return found[0] + 24, found[1] + 24, width, height


def offset(x, y, width):
    """where pixel (x, y) of a PSMT8 texture is, in its swizzled data"""
    block = (y & ~0xF) * width + (x & ~0xF) * 2
    swap = (((y + 2) >> 2) & 1) * 4
    line = ((((y & ~3) >> 1) + (y & 1)) & 7) * width * 2
    return block + line + ((x + swap) & 7) * 4 + ((y >> 1) & 1) + ((x >> 2) & 2)


def colour(palette, value):
    i = (value & ~0x18) | ((value & 8) << 1) | ((value & 16) >> 1)
    return palette[4 * i:4 * i + 4]


with open(pak_path, "r+b") as pak:
    if "--undo" in sys.argv:
        with open(backup_path, "rb") as backup:
            while head := backup.read(16):
                at, size = struct.unpack("<QQ", head)
                pak.seek(at)
                pak.write(backup.read(size))
        os.remove(backup_path)
        print("restored")
        sys.exit()
    if os.path.exists(backup_path):
        raise SystemExit("already applied (PART1.hero-backup exists)")

    good = load(pak, "R_HERO02.WAD")
    pixels, pal, w, h = texture(good, "kratos01_1")
    changes = []
    for wad in ("R_HERO00.WAD", "R_HERO01.WAD"):
        data = load(pak, wad)
        to_pixels, to_pal, tw, th = texture(data, "kratos01_1")
        if any(data[to_pal:to_pal + 1024]) or (tw, th) != (w, h):
            raise SystemExit(f"{wad}: the head texture is not blank; nothing changed")
        changes.append((base(wad) + to_pixels, good[pixels:pixels + w * h]))
        changes.append((base(wad) + to_pal, good[pal:pal + 1024]))

    # the menu's eye: the same layout at twice the size, drawn with the menu texture's own palette
    menu = load(pak, "R_SHELLA.WAD")
    m_pixels, m_pal, mw, mh = texture(menu, "kratos06_1")
    good_pal, menu_pal = good[pal:pal + 1024], menu[m_pal:m_pal + 1024]
    solid = [v for v in range(256) if colour(menu_pal, v)[3] == 128]
    nearest = {}
    new = bytearray(menu[m_pixels:m_pixels + mw * mh])
    # the eyeball, in 256x256 coordinates: an ellipse inside its patch
    cx, cy, rx, ry = 97.5, 135.5, 15.0, 13.0
    for y in range(int((cy - ry) * 2), int((cy + ry) * 2) + 1):
        for x in range(int((cx - rx) * 2), int((cx + rx) * 2) + 1):
            if ((x / 2 - cx) / rx) ** 2 + ((y / 2 - cy) / ry) ** 2 > 1:
                continue
            c = tuple(colour(good_pal, good[pixels + offset(x // 2, y // 2, w)])[:3])
            if c not in nearest:
                nearest[c] = min(solid, key=lambda v: sum((a - b) ** 2 for a, b in zip(colour(menu_pal, v), c)))
            new[offset(x, y, mw)] = nearest[c]
    changes.append((base("R_SHELLA.WAD") + m_pixels, bytes(new)))

    with open(backup_path, "wb") as backup:
        for at, data in changes:
            pak.seek(at)
            backup.write(struct.pack("<QQ", at, len(data)) + pak.read(len(data)))
    for at, data in changes:
        pak.seek(at)
        pak.write(data)
print(f"{len(changes)} blocks written, {sum(len(d) for _, d in changes)} bytes")
