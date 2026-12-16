"""src/hot_functions.h: the lifted functions the sampler found busy.

    py switch/mc3/tools/hot_functions.py <elf>=<glprof-N.txt>... 

Samples of the game's thread (MC3_GL_SAMPLE=2). GCC puts functions marked hot
in .text.hot, which the linker script keeps together: the busy ones are spread
over 29 MB of lifted code otherwise, and the caches pay for it. Only names of
addresses go into the header, none of the game's code.
"""
import bisect
import collections
import pathlib
import subprocess
import sys

NM = "C:/devkitPro/devkitA64/bin/aarch64-none-elf-nm.exe"
seen = collections.Counter()
for pair in sys.argv[1:]:
    elf, samples = pair.split("=")
    symbols = []
    for line in subprocess.run([NM, "-n", elf], capture_output=True, text=True, check=True).stdout.splitlines():
        part = line.split()
        if len(part) == 3 and part[1] in "tT":
            symbols.append((int(part[0], 16), part[2]))
    starts = [s[0] for s in symbols]
    for line in open(samples):
        count, *addresses = line.split()
        for address in {int(a, 16) for a in addresses} - {0, 0xFFFFFFFF}:
            seen[symbols[max(bisect.bisect_right(starts, address) - 1, 0)][1]] += int(count)
names = sorted(name for name in seen if name.startswith("sub_"))
out = pathlib.Path(__file__).parent.parent / "src" / "hot_functions.h"
out.write_text("/* Made by tools/hot_functions.py. */\n"
               + "".join(f"__attribute__((hot)) void {name}(void);\n" for name in names), newline="\n")
print(len(names), "functions")
