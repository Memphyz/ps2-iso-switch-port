"""Xbox disc -> extracted files -> lifted C, for Midnight Club 3 Remix.

    py switch/mc3/tools/lift.py <disc.iso | folder with default.xbe>

Does what upstream's extract_disc.sh, first_lift.sh and regen.sh do, with a
native Windows Python and every output in build/mc3/, so the submodule stays
clean:

    build/mc3/game/      the extracted disc (what goes to the console)
    build/mc3/lift/      the XBE that is lifted, and its analysis
    build/mc3/gen/       the lifted C
    build/mc3/nx/        the PS2's button layout (ps2_controls.py)
    build/mc3/edition    usa or eur, read by build.sh

Upstream lifts the European disc. The USA one differs in a single branch
(config/remix/edition_variants.json), so that branch is set to the European
condition in the lifted copy: both discs give the same C, and the game picks
the right condition at boot from the disc's own hash.
"""
import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
UPSTREAM = ROOT / "upstream" / "mcdub3-nx"
TOOLKIT = UPSTREAM / "xboxrecomp"
CONFIG = UPSTREAM / "config" / "remix"
MANUAL = UPSTREAM / "src" / "games" / "remix" / "recomp_manual.c"
WORK = ROOT / "build" / "mc3"
VENV_PYTHON = ROOT / "build" / "mc3-venv" / "Scripts" / "python.exe"

SHORT_JCC = {"ja": 0x77, "jae": 0x73}
NEAR_JCC = {"ja": 0x87, "jae": 0x83}


def fail(message):
    sys.exit(f"erro: {message}")


def run_tool(module, *args, log=None):
    command = [str(VENV_PYTHON), "-m", module, *map(str, args)]
    print("==", module, flush=True)
    start = time.time()
    if log:
        with open(log, "w", encoding="utf-8") as out:
            code = subprocess.run(command, cwd=TOOLKIT, stdout=out, stderr=subprocess.STDOUT,
                                  env={**os.environ, "PYTHONUTF8": "1"}).returncode
    else:
        code = subprocess.run(command, cwd=TOOLKIT,
                              env={**os.environ, "PYTHONUTF8": "1"}).returncode
    if code:
        fail(f"{module} saiu com código {code}" + (f"; veja {log}" if log else ""))
    print(f"   {time.time() - start:.0f} s", flush=True)


def fnv1a64(data):
    value = 0xCBF29CE484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def known_editions():
    text = (CONFIG / "xbe_editions.h").read_text(encoding="utf-8")
    return {int(h, 16): name for name, h in re.findall(r'X\("(\w+)",\s*(0x[0-9a-f]+)ull', text)}


def file_offset(xbe, address):
    """File offset of a virtual address, from the XBE section headers."""
    base, = struct.unpack_from("<I", xbe, 0x104)
    count, headers = struct.unpack_from("<II", xbe, 0x11C)
    for i in range(count):
        _, vaddr, vsize, raw, raw_size = struct.unpack_from("<5I", xbe, headers - base + i * 0x38)
        if vaddr <= address < vaddr + min(vsize, raw_size):
            return raw + address - vaddr
    fail(f"endereço 0x{address:08X} fora das seções do XBE")


def to_lifted_edition(xbe, edition):
    """The XBE with its edition's branches set to the lifted disc's."""
    patched = bytearray(xbe)
    for jcc in json.loads((CONFIG / "edition_variants.json").read_text(encoding="utf-8"))["jcc"]:
        if edition not in jcc:
            continue
        at = file_offset(xbe, int(jcc["addr"], 16))
        mine, base = jcc[edition], jcc["base"]
        if patched[at] == SHORT_JCC[mine]:
            patched[at] = SHORT_JCC[base]
        elif patched[at] == 0x0F and patched[at + 1] == NEAR_JCC[mine]:
            patched[at + 1] = NEAR_JCC[base]
        else:
            fail(f"{jcc['addr']}: esperava {mine}, há {patched[at:at + 2].hex()}")
        print(f"   {jcc['addr']}: {mine} -> {base} na cópia traduzida")
    return bytes(patched)


def extract(source):
    if source.is_dir():
        if not (source / "default.xbe").exists():
            fail(f"{source} não tem default.xbe")
        return source
    game = WORK / "game"
    if (game / "default.xbe").exists():
        fail(f"já há um disco em {game}; use essa pasta como argumento ou apague-a")
    with open(source, "rb") as iso:
        iso.seek(16 * 2048)
        if iso.read(40)[1:24].startswith(b"CD001\x01\0PLAYSTATION"):
            fail("este é um disco de PS2; o port usa o de Xbox original")
    game.mkdir(parents=True, exist_ok=True)
    run_tool("tools.xiso", "unpack", source, "-o", game)
    if not (game / "default.xbe").exists():
        fail("a imagem não tem default.xbe: não é um disco de Xbox")
    return game


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source", type=Path, help="ISO de Xbox ou pasta já extraída")
    parser.add_argument("--only-identify", action="store_true", help="para depois de identificar o disco")
    args = parser.parse_args()
    if not VENV_PYTHON.exists():
        fail("falta build/mc3-venv (docs/jogos/midnight-club-3/build.md)")
    if not args.source.exists():
        fail(f"{args.source} não existe")

    WORK.mkdir(parents=True, exist_ok=True)
    game = extract(args.source.resolve())
    xbe = (game / "default.xbe").read_bytes()
    fingerprint = fnv1a64(xbe)
    edition = known_editions().get(fingerprint)
    if not edition:
        fail(f"default.xbe desconhecido (FNV 0x{fingerprint:016x}, {len(xbe)} bytes). "
             "O port aceita o Remix original, USA ou EUR, sem modificação")
    print(f"disco: Remix {edition}")
    if args.only_identify:
        return

    lift, gen = WORK / "lift", WORK / "gen"
    for folder in (lift, gen):
        shutil.rmtree(folder, ignore_errors=True)
    for folder in ("disasm", "func_id", "abi", "recomp"):
        (lift / folder).mkdir(parents=True)
    gen.mkdir()
    lifted = lift / "default.xbe"
    lifted.write_bytes(to_lifted_edition(xbe, edition))
    analysis = lift / "default_analysis.json"

    run_tool("tools.xbe_parser", lifted, "--json", analysis, "--quiet")
    run_tool("tools.disasm", lifted, "-o", lift / "disasm", "--analysis-json", analysis,
             "--seed-functions", CONFIG / "seed_functions.json",
             "--exclude-functions", CONFIG / "not_functions.json", log=lift / "disasm.log")
    run_tool("tools.func_id", lifted, "-o", lift / "func_id",
             "--functions", lift / "disasm" / "functions.json",
             "--strings", lift / "disasm" / "strings.json",
             "--xrefs", lift / "disasm" / "xrefs.json", log=lift / "func_id.log")
    run_tool("tools.abi_analysis", lifted, "--output-dir", lift / "abi",
             "--disasm-dir", lift / "disasm", "--func-id-dir", lift / "func_id", log=lift / "abi.log")
    run_tool("tools.recomp", lifted, "--game-name", "Midnight Club 3: DUB Edition Remix",
             "--all", "--split", "250", "--gen-dir", gen, "-o", lift / "recomp",
             "--disasm-dir", lift / "disasm", "--func-id-dir", lift / "func_id", "--abi-dir", lift / "abi",
             "--exclude-manual", MANUAL, "--mmio-sections", "DSOUND,XPP",
             "--edition-variants", CONFIG / "edition_variants.json", log=lift / "recomp.log")

    subprocess.run([str(VENV_PYTHON), str(Path(__file__).with_name("ps2_controls.py")), "header"], check=True)
    (WORK / "edition").write_text(edition + "\n", newline="\n")
    sources = list(gen.glob("*.c"))
    size = sum(f.stat().st_size for f in sources) / 1e6
    print(f"C gerado: {len(sources)} arquivos, {size:.0f} MB em {gen}")
    print("agora: switch/mc3/tools/build.sh, no bash do devkitPro")


if __name__ == "__main__":
    main()
