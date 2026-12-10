# 01 - Ambiente de desenvolvimento no Windows

Montado numa máquina Windows 11 sem nenhuma ferramenta de C++ instalada. Vale para qualquer jogo. O que cada upstream precisa no PC (Python, recompilador) fica na ficha do jogo.

## O que instalar

| Ferramenta | Para quê | Como |
|---|---|---|
| Python 3.12 | scripts do upstream e `switch/tools/*.py` | `winget install --id Python.Python.3.12 --scope user` |
| devkitPro (com MSYS2 próprio) | devkitA64, libnx, deko3d, uam, switch-tools | instalador gráfico oficial (abaixo) |
| Ninja no MSYS2 do devkitPro | gerador de build | `pacman -S ninja` no shell do devkitPro |
| switch-mesa, switch-libdrm_nouveau, switch-glad | headers de EGL e GLES que o vídeo do SDL3 precisa | `pacman -S switch-mesa switch-libdrm_nouveau switch-glad` |

O instalador gráfico também instala o grupo `switch-dev`:
- libnx e deko3d 0.5.0;
- uam;
- switch-tools: `elf2nro`, `elf2nso`, `nacptool`, `npdmtool`, `build_romfs`, `nxlink`;
- o CMake 4.0 do MSYS2.

### Instalar o devkitPro

1. Baixe `devkitProUpdater-<versão>.exe` em https://github.com/devkitPro/installer/releases. A assinatura deve ser "Open Source Developer, David Murphy".
2. Rode **com interface** e marque **Switch Development**. Pasta padrão: `C:\devkitPro`.

**Armadilhas:**
- **Não use `/S` (silencioso).** O instalador sai com código 0 e não instala nada, porque a escolha de componentes e o download do MSYS2 dependem da interface.
- **O MSYS2 genérico (`winget install MSYS2.MSYS2`) não serve sozinho.** Falta configurar os repositórios do devkitPro, e a wiki que explica isso (`devkitpro.org/wiki/devkitPro_pacman`) bloqueia acesso automatizado. O instalador oficial monta um MSYS2 próprio em `C:\devkitPro\msys2`, já configurado.

## Shell

Todo build roda no bash do MSYS2 do devkitPro:

```sh
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/caminho/do/repo && <comando>"
```

O `-l` carrega o `/etc/profile.d/devkit-env.sh`, que define `DEVKITPRO=/opt/devkitpro` e o PATH.

**Armadilha:** o Git Bash tem outro `cmake`. Rodado de lá, ele refaz o cache e tenta baixar as dependências de novo. Configure e compile sempre pelo bash do devkitPro.

## Armadilhas de CMake e geradores

| Tentativa | Resultado | Por quê |
|---|---|---|
| CMake nativo do Windows com `Switch.cmake` | **recusado**: "CMake must be installed and launched from msys2" | o toolchain do devkitPro (`dkp-initialize-path.cmake`) exige o CMake do MSYS2 |
| CMake do MSYS2 com "Unix Makefiles" | **quebra** nas dependências: `compiler_depend.make: *** multiple target patterns` | o GCC grava `C:/...` nos arquivos `.d`, e o `make` do MSYS lê o `:` do drive como separador |
| CMake do MSYS2 com Ninja | **funciona** | o parser de dependências do Ninja aceita `C:/` |
| Header pré-compilado (PCH) | **quebra**: o `cmake_pch.h` inclui `/c/...`, que o GCC nativo não acha | desligue com `DISABLE_PRECOMPILE_HEADERS ON` no alvo ou `-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON` |
| `UNITY_BUILD` do CMake | **quebra** pelo mesmo motivo: os lotes incluem `/c/...` | gere os lotes você mesmo (`switch/cmake/unity.cmake`, [02-build.md](02-build.md)) |
| `find_package(Python3)` em cross build | **não acha** o Python do Windows | em cross-compilação o `find_package` só procura no sysroot do Switch. O `CMakeLists.txt` procura o Python nas pastas do winget e do python.org (com `file(GLOB)` em `/c/...`, porque o CMake do MSYS2 não acha nada com `C:/...`) e converte para `C:/...`; ou passe `-DPython3_EXECUTABLE` |
| `$ENV{USERPROFILE}` no CMake do MSYS2 | vira `C;/Users/...` | calcule caminhos do Windows num script com `cygpath -u` |

Regra geral: **um caminho `/c/...` (MSYS) que chega a um executável nativo do Windows quebra.** O GCC do devkitA64 é nativo. Prefira ferramentas que gravam caminhos sem convertê-los, como o Ninja.

## Build sem CMake e em CI (visto no porte do God of War)

- **Sem Makefile nem CMake:** o gow-nx compila com scripts bash que chamam `aarch64-none-elf-gcc` direto, em paralelo (`&` com um limite de jobs, ou `xargs -P`), incremental por `-nt` (objeto mais novo que a fonte e que os headers forçados). O link usa `-specs=$DEVKITPRO/libnx/switch.specs`. É uma opção quando o CMake do MSYS2 atrapalha mais do que ajuda.
- **Ordem de bibliotecas:** o `libfreetype.a` do devkitPro depende do HarfBuzz, e o HarfBuzz do FreeType: `-lfreetype -lharfbuzz -lfreetype -lbz2 -lpng16 -lz`, ou um `--start-group`/`--end-group`. Flags do curl estático: `aarch64-none-elf-pkg-config --libs --static libcurl`.
- **CI no GitHub Actions:** `container: devkitpro/devkita64:latest`. O servidor do `dkp-pacman` falha às vezes; tente até 3 vezes com 5 s de intervalo (`dkp-pacman -Syy --noconfirm --needed <pacotes> && break`). Só serve para compilar o que não depende do jogo: o código gerado nunca vai para o CI.

## Ferramentas no lado do PC (upstream)

Cada projeto de recompilação traz o próprio recompilador e scripts, que rodam no Windows, fora do MSYS2. O que foi preciso em cada jogo fica na ficha dele; por exemplo, [o PS2Recomp do GH Classic](../jogos/gh-classic/build.md).
