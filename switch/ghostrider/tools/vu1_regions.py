"""Region generator for the native VU1 code (Switch port).

usage: python vu1_regions.py <vu1n_gen.py> <out dir> <micro-memory dir>[,<dir>...] [--heads heads.txt] [--dyn dyn.txt] [--parts N]
       python vu1_regions.py --blocks <vu1n_gen.py> <vu1n_gen.py's own arguments>

--blocks runs vu1n_gen.py itself with the instructions of inline_ops() in native code (vu1n_gen.py leaves them to the
interpreter, a call of some 500 cycles each on the Switch). The blocks and the regions must come from the same setting.

vu1n_gen.py writes one function per basic block; every block exit then costs far more than the block's own arithmetic
(about 120 AArch64 instructions against 13 per VU pair). This tool groups the blocks of one microprogram that jump to
each other (the connected parts of its control flow) into one function each: edges inside a group
are gotos, the VU registers live in C++ locals and the timing/flag bookkeeping stays in a small frame, written out only
when control leaves (VU1RDesc in ps2_vu1_native.h). The blocks themselves keep the semantics of vu1n_gen.py: its
gen_block() is called and its text rewritten. Fast VU build only.

dyn.txt: "<block key> <target pc>" (hex) per line, the targets seen for blocks that end in JR / JALR; any other target
leaves the region, so a missing line costs speed and never correctness. Output is generated from the game: local only.
"""
import collections
import glob
import importlib.util
import os
import re
import sys

# EFU instructions the interpreter runs for a region (VU1NativeAccess::regionEfu); 0: WAITP, which starts nothing
EFU_LATENCY = {0x70: 11, 0x71: 18, 0x72: 18, 0x73: 24, 0x74: 54, 0x75: 54, 0x76: 12, 0x78: 12, 0x79: 18, 0x7A: 12, 0x7B: 0,
               0x7C: 29, 0x7D: 54, 0x7E: 44}
# of those, the ones regionEfuOp computes in place
EFU_INLINE = {0x70, 0x71, 0x72, 0x73, 0x78, 0x79, 0x7A}
REG = re.compile(r's\.(vf|vi)\[(\d+)\]')


def load(path):
    spec = importlib.util.spec_from_file_location('vu1n_gen', path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    inline_ops(mod)
    delayed_q(mod)
    return mod


def split_args(text):
    out, depth, at = [], 0, 0
    for i, c in enumerate(text):
        depth += (c == '(') - (c == ')')
        if c == ',' and depth == 0:
            out.append(text[at:i].strip())
            at = i + 1
    return out + [text[at:].strip()]


def inline_ops(G):
    """OPMULA and OPMSUB (a MULA / MSUB of crossed lanes), WAITP and the R register ops as native code."""
    classify, upper_info, emit_upper, emit_lower = G.classify, G.upper_info, G.emit_upper, G.emit_lower

    def classify2(u):
        kind, src, toacc, bc = classify(u)
        if kind in ('opmula', 'opmsub') and not u >> 21 & 1: # .xyz (w would be written as 0)
            return 'mul' if kind == 'opmula' else 'msub', 'cross', toacc, 0
        return kind, src, toacc, bc

    def upper_info2(u):
        w, r, writes_mac, reads_q = upper_info(u)
        if classify2(u)[1] == 'cross':
            r.add(u >> 16 & 31)
        return w, r, writes_mac, reads_q

    def emit_upper2(u, *args, **kw):
        lines = emit_upper(u, *args, **kw)
        if classify2(u)[1] != 'cross':
            return lines
        out = []
        for ln in lines:
            m = re.match(r'(__m128 r\d+ = [\w:<>]+)\((.*)\);$', ln)
            if m:
                a = split_args(m[2])
                a[-2], a[-1] = f'vu1n::yzx({a[-2]})', f'vu1n::zxy({a[-1]})'
                ln = f"{m[1]}({', '.join(a)});"
            out.append(ln)
        assert out != lines or not u >> 21 & 15
        return out

    def emit_lower2(l, *args, **kw):
        if l >> 25 == 0x40 and l & 0x3C == 0x3C:
            sp = G.lower_special(l)
            dest, ft, fs = l >> 21 & 15, l >> 16 & 31, l >> 11 & 31
            if sp == 0x7B:
                return []
            if sp in (0x40, 0x41):
                value = 'vu1n::rnext(s.r)' if sp == 0x40 else 'vu1n::rget(s.r)'
                if not ft or not dest:
                    return [f'(void){value};']
                return [f'vu1n::stf<{G.REV4[dest]}>(s.vf[{ft}], {value});']
            if sp in (0x42, 0x43):
                bits = f'(uint32_t)vu1n::compBits(s, {fs}, {l >> 21 & 3})'
                return [f"s.r = 0x3F800000u | (({bits}{' ^ s.r' if sp == 0x43 else ''}) & 0x007FFFFFu);"]
        return emit_lower(l, *args, **kw)
    G.classify, G.upper_info, G.emit_upper, G.emit_lower = classify2, upper_info2, emit_upper2, emit_lower2


Q_LATENCY = {0x38: 7, 0x39: 7, 0x3A: 13}  # DIV, SQRT, RSQRT


def delayed_q(G):
    """Q operands at the right time. vu1n_gen.py writes Q at the DIV itself, which is right only for programs that WAITQ.
    RenderWare's loops start the next vertex's DIV and multiply by the previous quotient in the pairs after it."""
    gen_block = G.gen_block

    def q_op(l, u):
        if u >> 31 or l >> 25 != 0x40 or l & 0x3C != 0x3C:
            return None
        return G.lower_special(l)

    def gen_block2(pc0, pairs, *args, **kw):
        lines = gen_block(pc0, pairs, *args, **kw)
        if not lines:
            return lines
        n, operand, starts = len(pairs), {}, {}
        last, waited = None, False
        for i, (l, u) in enumerate(pairs):
            if G.upper_info(u)[3]:
                if last is not None and i - last[0] < last[1]:
                    operand[i] = f'(n.cyc[{i}] - n.cyc[{last[0]}] < {last[1]} ? qo{last[0]} : s.q)'
                elif last is None and not waited and i < 12:
                    operand[i] = f'(n.start + n.cyc[{i}] < n.qReady ? n.qOld : s.q)'
            sp = q_op(l, u)
            if sp == 0x3B:
                last, waited = None, True
            elif sp in Q_LATENCY:
                last = (i, Q_LATENCY[sp])
                starts[i] = last[1]
        if not operand and not starts:
            return lines
        out, at = [], None
        for ln in lines:
            m = re.match(r'\s*// pair (\d+) ', ln)
            if m:
                at = int(m[1])
            if at in operand:
                ln = ln.replace('_mm_set1_ps(s.q)', f'_mm_set1_ps({operand[at]})')
            if at in starts and re.match(r'\s*vu1n::(?:div|sqrt|rsqrt)Op\(', ln):
                pad = ln[:len(ln) - len(ln.lstrip())]
                out.append(f'{pad}[[maybe_unused]] const float qo{at} = s.q;')
                out.append(ln)
                if at + starts[at] > n: # still running when the block ends
                    out.append(f'{pad}n.qOld = qo{at}; n.qReady = n.start + n.cyc[{at}] + {starts[at]}u;')
                continue
            out.append(ln)
        return out
    G.gen_block = gen_block2


class Block:
    """A basic block compiled by vu1n_gen.gen_block, taken apart: body, flag writers, scalar starts, exits."""

    def __init__(self, G, pc, pairs):
        self.pc, self.pairs = pc, pairs
        self.ok = False
        self.dynamic = len(pairs) >= 2 and G.is_branch(*pairs[-2]) and pairs[-2][0] >> 25 in (0x24, 0x25)
        self.succ = G.block_successors(pc, pairs)
        tail = []
        lines = G.gen_block(pc, pairs, tail, G.VF0_LANES, [])
        if lines is None:
            return
        text = '\n'.join(lines)
        if any(x in text for x in ('callUpper', 'stoppedBy', 'kVu1nEnded')):
            return
        if any(G.lower_special(int(x, 16)) not in EFU_LATENCY for x in re.findall(r'callLower\(n, \d+u, 0x(\w+?)u,', text)):
            return
        if lines[0] == 'for (;;)':
            lines = [ln[4:] for ln in lines[2:-1]]
        cut = next(i for i, ln in enumerate(lines) if ln.startswith('const uint32_t next ='))
        self.next = lines[cut]
        body = lines[:cut]
        self.reader = any('macAt(' in ln or 'clipAt(' in ln for ln in body)
        mp, mm, cp = tail[0] if tail else ([], [], [])
        self.mac, self.clip = list(zip(mp, mm)), list(cp)
        keep = []
        for ln in body:
            if ln.startswith('n.tail->'):
                continue
            m = re.match(r'VU1NativeAccess::pushMacRaw\(n, n\.cyc\[(\d+)\], q\d+, (\d+)u', ln)
            if m:
                self.mac.append((int(m[1]), int(m[2])))
                continue
            m = re.match(r'VU1NativeAccess::pushClipTail\(n, n\.cyc\[(\d+)\]', ln)
            if m:
                self.clip.append(int(m[1]))
                continue
            keep.append(self.rewrite(ln))
        self.body = keep
        # FDIV / EFU starts, in order
        self.scalar = []
        for i, (l, u) in enumerate(pairs):
            if not (u >> 31) and l >> 25 == 0x40:
                sp = G.lower_special(l)
                if sp in (0x38, 0x39, 0x3A):
                    self.scalar.append((i, 13 if sp == 0x3A else 7, True))
                elif EFU_LATENCY.get(sp):
                    self.scalar.append((i, EFU_LATENCY[sp], False))
        self.ok = True

    @staticmethod
    def rewrite(ln):
        ln = ln.replace('n.start', 'start').replace('n.cyc[', 'cyc[').replace('vu1n::ldn(', 'vu1n::ld(').replace('vu1n::maddc<', 'vu1n::fast::maddc<')
        ln = ln.replace('VU1NativeAccess::macAt(n, ', 'VU1NativeAccess::regionMacAt(n, f, blocks, start + ')
        ln = ln.replace('VU1NativeAccess::clipAt(n, ', 'VU1NativeAccess::regionClipAt(n, f, blocks, start + ')
        ln = ln.replace('VU1NativeAccess::clipChain(n)', 'wclip')
        ln = re.sub(r'\bs\.r\b', 'g.r', ln)  # the R register stays in VU1State: nothing else in a region touches it
        ln = re.sub(r'VU1NativeAccess::xgkick\(', 'VU1NativeAccess::regionCycle(n, start); VU1NativeAccess::xgkick(', ln)
        m = re.match(r'VU1NativeAccess::callLower\(n, (\d+u), 0x(\w+)u, (\w+)\);', ln)
        if m:
            word = int(m[2], 16)
            fs, sp = word >> 11 & 31, load.G.lower_special(word)
            if sp in EFU_INLINE:
                return f"VU1NativeAccess::regionEfuOp<0x{sp:x}u>(n, s, start, s.vf[{fs}], {word >> 21 & 3});"
            ln = f"_mm_storeu_ps(g.vf[{fs}], s.vf[{fs}]); VU1NativeAccess::regionEfu(n, s, start, {m[1]}, 0x{m[2]}u, {m[3]});"
        return ln


def components(nodes, succ):
    """Connected parts of the control flow (edges taken in either direction) with at least one internal edge."""
    near = {pc: set(succ[pc]) for pc in nodes}
    for pc in nodes:
        for t in succ[pc]:
            near[t].add(pc)
    left, out = set(nodes), []
    for root in sorted(nodes):
        if root not in left:
            continue
        left.discard(root)
        comp, work = {root}, [root]
        while work:
            for t in near[work.pop()]:
                if t in left:
                    left.discard(t)
                    comp.add(t)
                    work.append(t)
        if any(succ[pc] for pc in comp):
            out.append(comp)
    return out


def loops(nodes, succ):
    """{pc: its strongly connected part}: two blocks of one part are in a loop together."""
    index, low, stack, inside, part = {}, {}, [], set(), {}
    for root in nodes:
        if root in index:
            continue
        index[root] = low[root] = len(index)
        stack.append(root)
        inside.add(root)
        work = [(root, iter(succ[root]))]
        while work:
            pc, targets = work[-1]
            for t in targets:
                if t not in index:
                    index[t] = low[t] = len(index)
                    stack.append(t)
                    inside.add(t)
                    work.append((t, iter(succ[t])))
                    break
                if t in inside:
                    low[pc] = min(low[pc], index[t])
            else:
                work.pop()
                if work:
                    low[work[-1][0]] = min(low[work[-1][0]], low[pc])
                if low[pc] == index[pc]:
                    while True:
                        t = stack.pop()
                        inside.discard(t)
                        part[t] = pc
                        if t == pc:
                            break
    return part


def emit(name, blocks, succ):
    """blocks: [Block] in pc order; succ: {pc: [pcs inside the region]}."""
    at = {b.pc: k for k, b in enumerate(blocks)}
    L = []
    words = {}
    for b in blocks:
        for i, (l, u) in enumerate(b.pairs):
            words[b.pc + 8 * i] = (l, u)
    ranges = []
    for pc in sorted(words):
        if ranges and ranges[-1][0] + 4 * len(ranges[-1][1]) == pc:
            ranges[-1][1].extend(words[pc])
        else:
            ranges.append((pc, list(words[pc])))
    for i, (pc, w) in enumerate(ranges):
        L.append(f"static const uint32_t {name}_w{i}[] = {{{', '.join('0x%08xu' % x for x in w)}}};")
    L.append(f"static const VU1RRange {name}_ranges[] = {{{', '.join(f'{{{pc}, {len(w)}, {name}_w{i}}}' for i, (pc, w) in enumerate(ranges))}}};")
    rows = []
    pad = lambda x: ', '.join(str(v) for v in (list(x) + [0] * 4)[:4])
    for b in blocks:
        rows.append(f"    {{{b.pc}, {len(b.pairs)}, {int(b.reader)}, {len(b.mac)}, {len(b.clip)}, {{{pad(p for p, _ in b.mac)}}}, "
                    f"{{{pad(m for _, m in b.mac)}}}, {{{pad(b.clip)}}}}},")
    L += [f"static const VU1RBlock {name}_blocks[] = {{", *rows, "};"]
    L.append(f"static const uint16_t {name}_entries[] = {{{', '.join(str(k) for k in range(len(blocks)))}}};")

    text = '\n'.join(ln for b in blocks for ln in b.body + [b.next])
    vf = sorted({int(r) for k, r in REG.findall(text) if k == 'vf'} | {int(r) for r in re.findall(r'(?:ld|compBits|clipVal)\(s, (\d+)', text)}
                | {int(r) for m in re.findall(r'(?:itof|ftoi|absOp)<[^>]*>\(s, (\d+), (\d+)\)', text) for r in m}
                | {int(r) for m in re.findall(r'clipVal\(s, (\d+), (\d+)', text) for r in m}
                | {int(r) for m in re.findall(r'divOp\(s, (\d+), \d+, (\d+), \d+\)', text) for r in m}
                | {int(m) for m in re.findall(r'\bsqrtOp\(s, (\d+)', text)})
    vi = sorted({int(r) for k, r in REG.findall(text) if k == 'vi'})
    vfw = sorted({int(r) for r in re.findall(r'stf<\d+>\(s\.vf\[(\d+)\]', text)}
                 | {int(r) for r in re.findall(r'(?:itof|ftoi|absOp)<[^>]*>\(s, \d+, (\d+)\)', text)})
    viw = sorted({int(r) for r in re.findall(r's\.vi\[(\d+)\] = ', text)})
    acc, accw = 's.acc' in text or 'ldAcc' in text, '(s.acc,' in text
    L += [f"static VU1N_NOINLINE uint32_t {name}_run(VU1NativeCtx &n)", "{",
          "    VU1State &g = *n.s;",
          "    const VU1RInst &r = VU1NativeAccess::regionOf(n);",
          "    const uint8_t *const *const idle = r.idle.data();",
          "    const uint32_t *const len = r.len.data();",
          f"    const VU1RBlock *const blocks = {name}_blocks;",
          "    VU1RState s;", "    VU1RFrame f;",
          "    f.c = f.cBase = f.mc = f.mBase = f.cc = f.kBase = 0u;"]
    L.append("    s.vf[0] = _mm_setr_ps(0.0f, 0.0f, 0.0f, 1.0f);")
    L.append("    s.vi[0] = 0;")
    L += [f"    s.vf[{x}] = _mm_loadu_ps(g.vf[{x}]);" for x in vf if x]
    L += [f"    s.vi[{x}] = g.vi[{x}];" for x in vi if x]
    if acc:
        L.append("    s.acc = _mm_loadu_ps(g.acc);")
    L.append("    s.q = g.q; s.p = g.p; s.i = g.i; s.status = g.status; s.top = g.top; s.itop = g.itop;")
    L += ["    const uint8_t *cyc = n.cyc;", "    uint64_t start = n.start, end;", "    uint32_t id = n.cycId, next;",
          "    uint32_t wclip = VU1NativeAccess::clipChain(n);", "    switch (VU1NativeAccess::regionIndex(n))", "    {"]
    L += [f"    case {k}: goto B{k};" for k in range(len(blocks))]
    L += ["    default: __builtin_unreachable();", "    }"]

    def edge(k, b, target, side, ind):
        out = []
        t = at.get(target)
        if t is None or target not in succ[b.pc]:
            return [f"{ind}next = {target}u; goto leave;"]
        out.append(f"{ind}if (VU1NativeAccess::regionStop(n, end)) [[unlikely]] {{ next = {target}u; goto leave; }}")
        for i, lat, fdiv in b.scalar:
            out.append(f"{ind}VU1NativeAccess::regionFdiv(n, s, start + cyc[{i}] + {lat}u);" if fdiv else
                       f"{ind}VU1NativeAccess::scalarStart(*n.vu, start + cyc[{i}], {lat}u, false);")
        out.append(f"{ind}if (VU1NativeAccess::regionCommitDue(n, end)) [[unlikely]] VU1NativeAccess::regionCommit(n, s, end);")
        if blocks[t].reader:
            out.append(f"{ind}cyc = VU1NativeAccess::regionTiming(n, f, r, {t}u, {k * 2 + side}u, end, id);")
        else:
            out.append(f"{ind}cyc = idle[{t}]; id = 0u;")
        out.append(f"{ind}start = end;")
        out.append(f"{ind}goto B{t};")
        return out

    for k, b in enumerate(blocks):
        L += [f"B{k}:", "    {", f"        f.blk[f.c++ & 15u] = VU1RBlk{{cyc, start, {k}u, id}};"]
        L += ["        " + ln for ln in b.body]
        if b.mac:
            L.append(f"        {{ VU1RMac &w = f.mac[f.mc++ & 7u]; w.cyc = cyc; w.start = start; w.k = {k}u; "
                     + ' '.join(f"w.q[{j}] = q{p};" for j, (p, _) in enumerate(b.mac)) + " }")
        if b.clip:
            L.append(f"        {{ VU1RClip &w = f.clip[f.cc++ & 7u]; w.cyc = cyc; w.start = start; w.k = {k}u; "
                     + ' '.join(f"w.c[{j}] = c{p};" for j, p in enumerate(b.clip)) + f" wclip = c{b.clip[-1]}; }}")
        L.append(f"        end = start + (id ? cyc[{len(b.pairs) - 1}] + 1u : len[{k}]);" if b.reader else f"        end = start + len[{k}];")
        m = re.match(r'const uint32_t next = (?:taken \? target : )?(\d+)u;', b.next)
        fall = int(m[1])
        if 'taken' not in b.next:
            L += edge(k, b, fall, 0, "        ")
        elif b.dynamic:
            inside = [t for t in succ[b.pc] if t in at]
            for side, t in enumerate(inside):
                L += [f"        if (target == {t}u)", "        {"] + edge(k, b, t, 0, "            ") + ["        }"]
            L.append("        next = target; goto leave;")
        else:
            tgt = int(next(re.match(r'uint32_t target = (\d+)u;', ln)[1] for ln in b.body if ln.startswith('uint32_t target = ')))
            L += ["        if (taken)", "        {"] + edge(k, b, tgt, 1, "            ") + ["        }"] + edge(k, b, fall, 0, "        ")
        L.append("    }")
    L.append("leave:")
    L += [f"    _mm_storeu_ps(g.vf[{x}], s.vf[{x}]);" for x in vfw if x]
    L += [f"    g.vi[{x}] = s.vi[{x}];" for x in viw if x]
    if accw:
        L.append("    _mm_storeu_ps(g.acc, s.acc);")
    L.append("    g.q = s.q; g.p = s.p; g.i = s.i; g.status = s.status;")
    L += ["    VU1NativeAccess::regionLeave(n, f, r);", "    return next;", "}",
          f"static uint32_t {name}(VU1NativeCtx &n)", "{", f"    const uint32_t next = {name}_run(n);",
          "    if (auto *sl = VU1NativeAccess::chain(n, next))", "        VU1N_MUSTTAIL return sl->fn(n);",
          "    return next | kVu1nDone;", "}",
          f"static const VU1RDesc {name}_desc = {{{name}_blocks, {name}_ranges, {name}_entries, {len(blocks)}, {len(ranges)}, {len(blocks)}, "
          f"{sum(len(b.pairs) for b in blocks)}u, {name}}};", ""]
    return L


def main():
    if sys.argv[1] == '--blocks':
        G = load(sys.argv[2])
        sys.argv = sys.argv[2:]
        return G.main()
    G = load.G = load(sys.argv[1])
    out, images = sys.argv[2], sys.argv[3]
    opt = dict(zip(sys.argv[4::2], sys.argv[5::2]))
    parts = int(opt.get('--parts', 8))
    heads = {int(x, 16) & 0x3FF8 for x in open(opt['--heads']).read().split()} if '--heads' in opt else set()
    dyn = collections.defaultdict(set)
    if '--dyn' in opt:
        for line in open(opt['--dyn']):
            key, target = line.split()
            dyn[int(key, 16)].add(int(target, 16))
    cache, regions = {}, {}
    # The game keeps a resident microprogram and swaps pieces (overlays) around it, in combinations no capture lists
    # completely. A region over blocks of two pieces would run only in the combinations seen, so a region holds only
    # blocks that were always in memory together. Loops are the exception: the triangle clipper's goes through two pieces,
    # and each turn left one region for the other. Such pieces are joined, once for each combination.
    graphs, present = [], collections.defaultdict(set)
    for path in sorted(p for d in images.split(',') for p in glob.glob(os.path.join(d, '*.bin'))):
        code = open(path, 'rb').read()
        if len(code) != G.CODE_SIZE:
            continue
        nodes = {}
        for pc in G.heads_of(code, heads):
            pairs = G.extent(code, pc)
            if not pairs:
                continue
            key = G.fnv_block(pc, [w for p in pairs for w in p])
            if key not in cache:
                cache[key] = Block(G, pc, pairs)
            if cache[key].ok:
                nodes[pc] = key
                present[key].add(path)
        graphs.append(nodes)
    for nodes in graphs:
        every = {pc: [t for t in (sorted(dyn[k]) if cache[k].dynamic else dict.fromkeys(cache[k].succ)) if t in nodes]
                 for pc, k in nodes.items()}
        loop = loops(nodes, every)
        succ = {pc: [t for t in every[pc] if present[nodes[t]] == present[k] or loop[t] == loop[pc]] for pc, k in nodes.items()}
        for comp in components(nodes, succ):
            sig = tuple(sorted((pc, nodes[pc]) for pc in comp))
            # the same blocks can have other dynamic targets inside another image's region: the key decides, so they match
            regions.setdefault(sig, {pc: [t for t in succ[pc] if t in comp] for pc in comp})
    os.makedirs(out, exist_ok=True)
    texts, regs, load_ = [[] for _ in range(parts)], [[] for _ in range(parts)], [0] * parts
    for i, (sig, succ) in enumerate(sorted(regions.items(), key=lambda r: -len(r[0]))):
        blocks = [cache[k] for _, k in sig]
        name = f"r{sig[0][0]:04x}_{G.fnv_block(0, [w for _, k in sig for w in (k & 0xFFFFFFFF, k >> 32)]) & 0xFFFFFFFF:08x}"
        p = load_.index(min(load_))
        load_[p] += sum(len(b.pairs) for b in blocks) + 10
        texts[p] += emit(name, blocks, succ)
        regs[p].append(f"        vu1nRegisterRegion(&{name}_desc);")
    for p in range(parts):
        body = ("// Generated by switch/ghostrider/tools/vu1_regions.py from the game's VU1 microcode. Do not publish.\n"
                '#include "runtime/ps2_vu1_native.h"\n#include <cmath>\n\n' + '\n'.join(texts[p]) +
                "\nnamespace\n{\n    const bool g_registered = []\n    {\n" + '\n'.join(regs[p]) + "\n        return true;\n    }();\n}\n")
        path = os.path.join(out, f'vu1n_region{p}.cpp')
        if not os.path.exists(path) or open(path, encoding='utf-8').read() != body:
            open(path, 'w', encoding='utf-8', newline='\n').write(body)
    print(f"[vu1_regions] {len(regions)} regions, {sum(len(s) for s in regions)} blocks, "
          f"{sum(len(cache[k].pairs) for s in regions for _, k in s)} pairs")


if __name__ == '__main__':
    main()
