# GH Classic: build e geração do código

Técnicas gerais em [guia/02-build.md](../../guia/02-build.md) e [guia/05-codigo-gerado.md](../../guia/05-codigo-gerado.md).

## Gerar o C++ do jogo

```sh
python switch/tools/generate.py "ISOS/Guitar Hero II (USA)/Guitar Hero II (USA).iso"
```

Roda no Windows (Python nativo, fora do MSYS2). Importa o `tools/ghc.py` do upstream e repete as etapas do `build()` dele, parando antes do build para desktop:

1. `disc.py boot-elf`: extrai o executável de boot do ISO (`retail.elf`).
2. `symbolize.py`: dá nome às funções com `config/gh2-retail.symbols` (vindo de builds de debug vazados), gerando `gh2.elf`.
3. `disc.py patch`: só se houver o executável europeu.
4. Compila o `ps2_analyzer` e o `ps2_recomp` com o llvm-mingw, que o `ghc.py` baixa em `build/toolchain`. CMake e Ninja vêm de `build/venv`, criado por `ghc.ensure_venv()` a partir do `requirements.txt` do upstream.
5. `ps2_analyzer` gera o `gh2.toml`; o script insere a `stub_denylist` de `config/stub-denylist.txt`.
6. `ps2_recomp` grava o C++ em `upstream/GHClassic/build/recomp/output/`, que o `.gitignore` do upstream já cobre.

**Armadilha:** chamar `ghc.build_tools(ghc.tool_env(), ...)` antes de `ghc.ensure_venv()` falha com `FileNotFoundError`, porque o `cmake` do venv ainda não existe. O `generate.py` chama na ordem certa.

As etapas 2 e 3 são só do GH. As outras são do PS2Recomp.

## Configuração do build

- **Lista de fontes:** `switch/cmake/upstream.cmake` corta o bloco `set(GHC_GAME_SOURCES ...)` do CMake do upstream, que tem cerca de 220 fontes.
- **Dados embutidos:** pega o bloco entre `set(GHC_DTA_DIR` e `# The window icons`, com cerca de 150 linhas: scripts `.dta`, fontes, bitmaps, o template de `settings.ini` e a tabela de releases.
- **Runtime:** `PS2X_EE_RAM_MB=128` (igual ao upstream), `PS2X_HAS_CHD=1` (lê `.chd` pela libchdr), `PS2X_HAS_FFMPEG=0`.
- **Bibliotecas:** `switch/cmake/deps.cmake` fixa as versões do upstream. O SDL3 é a branch do devkitPro; o upstream usa a 3.4.18.
- **Fora do build:** os arquivos Vulkan do upstream (`host/scene_renderer.cpp`, `host/vulkan_frontend.cpp`), que o porte substitui.

O runtime e o IOP do PS2Recomp compilaram de primeira no GCC 16.1.

## Erros de compilador deste upstream

6 arquivos de cerca de 220 deram erro na primeira compilação. Todos foram resolvidos sem editar o upstream:

| Erro | Arquivo do upstream | Solução | Técnica |
|---|---|---|---|
| `'cerr' is not a member of 'std'` | `host/device_screen.cpp` | `#include <iostream>` | prelúdio |
| `cannot convert 'gh2::R5900Context*' to 'R5900Context*'` | `render/native_environ.h` | `struct R5900Context;` global | prelúdio |
| `volk.h: No such file` (via `host/perf.h`) | `host/perf.h` inclui `host/scene_renderer.h` | `switch/src/host/scene_renderer.h` só com `SceneStats` e `kGpuSpans` | header sombra |
| `execinfo.h: No such file` | `host/log.cpp` | `switch/compat/execinfo.h` com `backtrace()` vazio | compatibilidade |
| `sys/utsname.h: No such file` | `host/log.cpp` | `switch/compat/sys/utsname.h` com `uname()` informando a versão do Horizon e do Atmosphère | compatibilidade |
| `GHC_VERSION` e outros não declarados | `build_info.cpp` | definições no `set_source_files_properties` | o upstream define isso por arquivo, num trecho que o import descarta |

## Alvos

| Alvo | Saída |
|---|---|
| `ghc_probe_nro` | `ghc_probe.nro`, a sondagem |
| `ghclassic_nro` | `build/nx/ghclassic.nro` |
| `ghclassic_nsp` | `build/nsp/GHClassic.nsp`, o NSP leve |
| `ghclassic_nsp_gh2`, `_gh1`, `_gh80s` | um NSP completo cada |
| `ghclassic_nsp_complete` | os três completos |
