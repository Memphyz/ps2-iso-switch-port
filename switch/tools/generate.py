"""Generates GH2's C++ from a disc, for the Switch build.

Runs the recompiling half of upstream's tools/ghc.py build (its own steps and
helpers, imported), and stops before upstream builds its desktop game. The
output lands where upstream keeps it, upstream/GHClassic/build/recomp/
(gitignored there):

    output/*.cpp   the recompiled functions
    retail.elf     the executable they came from, which the disc must match
    gh2.elf        the same, its functions named

Usage: python switch/tools/generate.py "ISOS/Guitar Hero II (USA)/Guitar Hero II (USA).iso"
"""

import os
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / "upstream" / "GHClassic"
sys.path.insert(0, str(UPSTREAM / "tools"))

import ghc  # noqa: E402  upstream/GHClassic/tools/ghc.py


def generate(disc: Path):
    ghc.ensure_venv()
    env = ghc.tool_env()
    jobs = str(os.cpu_count() or 4)
    shutil.rmtree(ghc.RECOMP, ignore_errors=True)
    ghc.RECOMP.mkdir(parents=True)
    tools = UPSTREAM / "tools"

    # Upstream's build(), its recompiling steps, in its order.
    ghc.build_step("reading disc's executable",
                   [sys.executable, tools / "disc.py", "boot-elf", disc, ghc.RECOMP / "retail.elf"], env, "disc.log")
    ghc.build_step("naming its functions",
                   [sys.executable, tools / "symbolize.py", ghc.RECOMP / "retail.elf",
                    UPSTREAM / "config" / "gh2-retail.symbols", ghc.ELF], env, "symbolize.log")
    if europe := ghc.find_europe(disc, env):
        ghc.build_step("patching Europe's executable",
                       [ghc.VENV_PYTHON, tools / "disc.py", "patch", ghc.RECOMP / "retail.elf", europe,
                        ghc.RECOMP / "europe.patch"], env, "patch.log")

    ghc.build_tools(env, jobs)

    toml = ghc.RECOMP / "gh2.toml"
    ghc.build_step("analysing", [ghc.TOOLS / "ps2xAnalyzer" / f"ps2_analyzer{ghc.EXE}", ghc.ELF, toml], env,
                   "analyzer.log")
    deny = [line for line in (UPSTREAM / "config" / "stub-denylist.txt").read_text().splitlines()
            if line and not line.startswith("#")]
    lines = toml.read_text().splitlines(True)
    if "[general]\n" not in lines:
        sys.exit("no [general] table in gh2.toml; the stub denylist was not applied")
    at = lines.index("[general]\n") + 1
    lines.insert(at, "stub_denylist = [" + ",".join(f'"{name}"' for name in deny) + "]\n")
    toml.write_text("".join(lines))

    ghc.build_step("recompiling", [ghc.TOOLS / "ps2xRecomp" / f"ps2_recomp{ghc.EXE}", toml], env, "recomp.log")
    print(f"  generated {len(list((ghc.RECOMP / 'output').glob('*.cpp')))} files in {ghc.RECOMP / 'output'}",
          file=sys.stderr)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = Path(sys.argv[1]).resolve()
    if not path.exists():
        sys.exit(f"no disc at {path}")
    generate(path)
