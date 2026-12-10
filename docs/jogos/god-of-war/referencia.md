# O porte de referência: gow-collection-nx

Repositório: [gerisson1996/gow-collection-nx](https://github.com/gerisson1996/gow-collection-nx), lido em 2026-12-10 (commit `f2ddeba`, versão v1.4-nx, 25 commits desde a v1.0). Ele traz só a **camada do Switch**, as **mudanças sobre o runtime do vitaRT** (em patches), o launcher, o mod menu e os scripts. O jogo, o código gerado e o vitaRT ficam de fora.

## Cadeia de build

```
PKG PCSA00126 + work.bin   (cópia do usuário)
   │ extrair e decriptar (ferramentas do vitaRT; o projeto de PC usa psvpfsparser)
   ▼
ELFs do Vita: gow1, gow2, libc, libfios2   +   game/PCSA00126 (dados)
   │ python -P -m vitarecomp link <jogo>-plan.json -o link.json
   │ python -P -m vitarecomp recomp --link link.json --module <m> -o out/gen/<m>
   ▼
C gerado (uma pasta por módulo)
   │ scripts/compile_mods.sh  → build/mod/<m>.o (um objeto realocável por módulo)
   │ scripts/setup.sh         → runtime do vitaRT + patches/ + platform/nx em build/src
   │ scripts/build.sh         → build/<jogo>.elf → .nro
   ▼
gow1.nro, gow2.nro   (+ gow-nx.nro, o launcher)
```

Detalhes que valem anotar:
- **O plano de link** (`gow1-plan.json`, `gow2-plan.json`, do vitaRT) diz quais módulos entram e como os imports e exports se resolvem entre eles. Para o recompilador dar nome aos imports, ele precisa do banco de NIDs do `vita-headers`. Sem ele, nenhuma função de HLE é ligada.
- **Vários módulos no mesmo executável.** Cada módulo do Vita é compilado à parte, juntado num objeto com `ld -r` e depois isolado com `objcopy`: `-G` deixa globais só as quatro entradas do módulo, e `--redefine-sym arc_bind=<m>_arc_bind` (o mesmo para `arc_get_table`, `arc_get_segments` e `arc_get_module`) evita a colisão de nomes. O runtime registra os módulos por uma tabela (`nx_modules.cpp`). É a técnica para ligar no mesmo NRO vários executáveis do console original (um jogo e as bibliotecas dele, ou dois jogos).
- **Flags do código gerado:** `-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -ffunction-sections -fdata-sections -O3 -w -fwrapv -fno-strict-aliasing -ffp-contract=off -fno-math-errno`.
  - `-fwrapv`: a aritmética do ARM do console dá a volta; o C sem a flag trataria o estouro com sinal como indefinido.
  - `-fno-strict-aliasing`: o código gerado lê a mesma memória por tipos diferentes.
  - `-ffp-contract=off`: impede o GCC de fundir `a*b+c` num FMA, que arredonda diferente do VFP do Vita.
  - Compilado com `xargs -P` arquivo por arquivo, sem unity build.
- **Flags do runtime:** as mesmas de arquitetura, `-O3 -g0 -fno-omit-frame-pointer` (o perfilador sobe a pilha pelo x29) e `-include nx_compat.h` em todo C++.
- **Link:** `-Wl,--gc-sections`, mapa em `build/<jogo>.map` (usado para achar o PC de um crash). O NVK entra com `--whole-archive -lnvk`, `-u vk_icdGetInstanceProcAddr`, e o resto num `--start-group`: `nvk_support`, FFmpeg (`avformat avcodec swresample avutil`), `dav1d`, `freetype`, `harfbuzz`, `bz2`, `png16`, `z`, `expat`. Depois `-ldeko3d -lnx -lm`.
- **Wraps da libnx:** `--wrap=fsFsOpenFile,fsFsOpenDirectory,fsFsCreateFile,fsFsCreateDirectory,fsFsGetEntryType`. É uma camada sob o `sdmc:` inteiro: dá para registrar a E/S, corrigir caminhos ou tratar maiúsculas, sem mexer no runtime. Detalhes em [runtime.md](runtime.md).
- **Shaders:** `usse_build_cache.py` (vitaRT) traduz GXP → SPIR-V; `tools/pack_shaders.py` junta tudo no `shaders.pak`; `tools/pack_shaders_dk.py` gera o `shaders_dk.pak` (SPIR-V → GLSL 460 → DKSH). Detalhes em [renderer.md](renderer.md).

## Dependências e versões

| O quê | Versão ou origem | Observação |
|---|---|---|
| devkitPro | `switch-dev`, `deko3d` e portlibs: `libwebp`, `freetype`, `harfbuzz`, `mpg123`, `ffmpeg`, `dav1d`, `zlib`, `bzip2`, `libpng`, `expat`, `curl`, `mbedtls` | todos pelo `pacman` |
| NVK (Mesa) para Switch | `libnvk.a` + `libnvk_support.a` em `portlibs/switch/lib` | **não** vem do pacman. Ninguém publica a receita no repositório |
| Vulkan SDK | `1.4.363.0` (Windows) | headers + Volk; `spirv-cross` |
| `uam` | o do devkitPro | GLSL → DKSH |
| vitaRT | commit `63d899f` | **fora do ar** |
| vita-headers | banco de NIDs | MIT |
| Python 3 | | recompilador e scripts |
| lsfg-deko3d | `third_party/lsfg-deko3d` do Cemu-nx (NaGaa95) | opcional, GPL-3.0; os shaders saem do `Lossless.dll` de cada usuário |
| SPIRV-Cross | commit `57e4efcc` | só para o `lsfg_prep` |

## Layout no SD

```
sdmc:/switch/gow-nx/
├── gow-nx.nro  gow1.nro  gow2.nro
├── game/PCSA00126/        jogo decriptado (sceIo* e fios2 apontam aqui)
├── shaders/shaders.pak    SPIR-V (Vulkan e origem do dk)
├── shaders/shaders_dk.pak DKSH (deko3d)
├── shaders/miss/<hash>.gxp  shaders que faltaram nesta partida
├── data/vitart_options.ini  opções (valem para os dois jogos)
├── data/mods/             mods opcionais (o menu de pausa do projeto de PC)
├── lsfg/                  cache da geração de quadros (opcional)
└── logs/                  vitart_<jogo>.log, perfil_<jogo>.txt, crash.txt
```

## Opções (`data/vitart_options.ini`)

| Chave | Valores |
|---|---|
| `renderer=` | `deko3d` (recomendado), `vulkan`, `auto` |
| `resolution_switch=` / `resolution_docked=` | automática, 1x (720x408), Vita (960x544), 720p, 2x, 3x, 4x; `docked=0` repete o portátil |
| `upscaler=` | `bilinear`, `fsr1` |
| `sharpness=` | 0 a 10 (RCAS) |
| `anti_aliasing=` | `off`, `fxaa` |
| `anisotropic=` | 1, 2, 4, 8, 16 |
| `gamma=`, `saturation=` | 0 a 8 (4 = neutro) |
| `vibrance=` | 0 a 4 |
| `debanding=` | liga/desliga |
| `frame_generation=` | `off`, `performance`, `quality` |
| `fg_flow=` | 1, 2, 3, 4 (fluxo óptico inteiro, 1/2, 1/3, 1/4) |

Variáveis de ambiente de diagnóstico do runtime: `VITART_GPU460=0` (não pede o perfil de 460 MHz), `VITART_NX_PIN=0` (não fixa threads), `VITART_NX_PROF=0` (desliga o perfilador), `VITART_VK_SNAPCS=0` (cópias de alvo sem compute), `VITART_VK_ANISO` (anisotrópico do Vulkan).

## Evolução do porte (do CHANGELOG)

| Versão | O que trouxe | O que ensina |
|---|---|---|
| v1.0 | Vulkan/NVK, 30 fps no GoW II com CPU 1020: threads fixadas, gravação Vulkan em thread própria, `present()` sem a trava global, `arc_mem` constante, cache no `arc_dispatch`, kernel sem notificações à toa, `shaders.pak` | a CPU sai de gargalo com quatro mudanças de runtime, nenhuma no jogo |
| v1.1 | mod menu (R + Plus), 960x544, vídeos HD por NVDEC, **volta aos clocks de fábrica** | overclock não é necessário quando o runtime é bom |
| v1.2 | ~22 → ~45–60 fps em 720p: compressão e ZCULL do NVK, leitura direta de alvos, cópias por compute, anisotrópico 4x | a GPU tem gargalos de cópia e de banda, não só de shader |
| v1.3 | linha de lixo na borda (meio pixel do viewport com escala > 1x), shaders do GoW II coletados jogando | ver [renderer.md](renderer.md) |
| v1.4 | deko3d, GPU 460,8 MHz pelo `apm`, FSR 1.0, geração de quadros, launcher, troféus, atualizador, saídas inesperadas tratadas | ver [runtime.md](runtime.md) e [renderer.md](renderer.md) |

## Para reproduzir aqui

1. Obter o vitaRT no commit `63d899f` (ou um compatível com os patches). Sem ele não há recompilador nem runtime.
2. Obter ou compilar o NVK estático para o Switch, ou escrever um patch que tire o Vulkan do build e deixe só o deko3d.
3. O PKG `PCSA00126` e o `work.bin` do usuário.
4. Gerar os shaders: o GoW I tem o pacote quase completo no vitaRT; o GoW II precisa de duas ou três rodadas jogando.
5. Gerar os NSPs: [nsp.md](nsp.md).
