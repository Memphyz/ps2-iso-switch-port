"""VU1 block generator for the PC build (game.toml: vu1_native_generator).

Upstream's vu1n_gen.py with the native OPMULA / OPMSUB of vu1_regions.py, and a line "[vu1-dyn] <block key> <target>" in
the log for each new target of a block that ends in JR / JALR: vu1_regions.py --dyn joins the regions across them.
Needs the Switch patches in the runtime tree (vu1n-regions.patch has the lane helpers).
"""
import os
import sys

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
import vu1_regions

G = vu1_regions.load(os.path.join(here, '..', '..', '..', 'build', 'gr-pc', 'engine', 'runtime', 'tools', 'vu1', 'vu1n_gen.py'))
gen_block = G.gen_block


def traced(pc0, pairs, *args, **kw):
    lines = gen_block(pc0, pairs, *args, **kw)
    if not lines:
        return lines
    key = G.fnv_block(pc0, [w for p in pairs for w in p])
    out = []
    for ln in lines:
        out.append(ln)
        if 'uint32_t target = (((uint32_t)(uint16_t)s.vi[' in ln:
            out.append('{ static uint32_t seen[64]; static int count = 0; int k = 0; '
                       'while (k < count && seen[k] != target) ++k; '
                       'if (k == count && count < 64) { seen[count++] = target; '
                       f'std::fprintf(stderr, "[vu1-dyn] %016llx %x\\n", 0x{key:016x}ull, target); }} }}')
    return out


G.gen_block = traced
G.main()
for name in os.listdir(sys.argv[1]):
    if name.startswith('vu1n_part'):
        path = os.path.join(sys.argv[1], name)
        text = open(path, encoding='utf-8').read()
        if '#include <cstdio>' not in text:
            open(path, 'w', encoding='utf-8', newline='\n').write(text.replace('#include <cmath>', '#include <cmath>\n#include <cstdio>', 1))
