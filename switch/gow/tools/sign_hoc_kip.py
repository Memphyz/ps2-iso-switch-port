"""Gives the Horizon OC loader kip the same one-byte signature patch that
bootloader/patches.ini (.nosigchk) applies to Atmosphere's own loader. The
patch is keyed to the stock loader's build id, so with hoc.kip every NSP of
ours fails to open with 2009-0011.

  py switch/gow/tools/sign_hoc_kip.py hoc.kip hoc-sig.kip
"""
import sys

# cmp w0, w1 / b.ls / ldrb w0, [x6, #0x10] / cbnz w0: unique in the loader
PATTERN = bytes.fromhex("1f00016b69faff54c022403900010035")

source, target = sys.argv[1:3]
kip = bytearray(open(source, "rb").read())
if kip[:10] != b"KIP1Loader" or kip[0x1F] & 1:
    sys.exit("not an uncompressed loader kip")
if kip.count(PATTERN) != 1:
    sys.exit(f"signature check found {kip.count(PATTERN)} times, expected 1 (already patched?)")
kip[kip.index(PATTERN) + 2] = 0  # cmp w0, w0
open(target, "wb").write(kip)
