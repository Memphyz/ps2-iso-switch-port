# Build do God of War

Duas metades: no PC, o pipeline do upstream gera o código do jogo e o do VU1 a partir da ISO. No Switch, `switch/gow/` compila o runtime com os patches, esse código gerado e a camada do Switch.

## 1. PC: o pipeline do gow-native-pc

O pipeline grava `data/` e `engine/runtime/` dentro do próprio checkout. Por isso ele roda numa cópia do submódulo, nunca no submódulo:

```sh
git clone upstream/gow-native-pc build/gow-pc
```

```powershell
cd build\gow-pc
powershell -ExecutionPolicy Bypass -File tools\pipeline\build.ps1 -Game gow1 `
  -Stages tools,fetch,discs,configure,recomp,sync,build `
  -Discs "C:\Github\guitar-hero-nsp-port\ISOS\GOW\God of War I com Legendas PTBR.iso" `
  -BuildRoot C:\gow-build
```

| Estágio | O que faz | Onde fica |
|---|---|---|
| `tools` | baixa Git, Python 3.13, CMake 3.31, Ninja, llvm-mingw (clang) e sccache, cada um conferido por SHA-256 | `build/gow-pc/data/_tools` |
| `fetch` | clona o Tobiichi-Port no commit de `engine/runtime.toml` e aplica `engine/patches/*.patch` | `build/gow-pc/engine/runtime` |
| `discs` | extrai a ISO | `build/gow-pc/data/gow1/discs` |
| `configure`, `build` | CMake + Ninja do `ps2EntryRunner` com clang | `C:\gow-build-clang` (o pipeline acrescenta `-clang`) |
| `recomp` | `SCUS_973.99` → C++: 6.418 arquivos, 56 MB | `build/gow-pc/data/gow1/recomp/out` |
| `sync` | copia o C++ gerado e os overrides para o runner | `engine/runtime/PS2Recomp/ps2xRuntime/src/runner` |

O `-BuildRoot` precisa ser um caminho curto: as dependências do runtime passam do `MAX_PATH` do Windows em pastas longas.

## 2. Switch: `switch/gow/`

Projeto CMake à parte do GH. Ele lê as listas de fontes dos próprios CMake do runtime com os patches (`ps2_iop`, `libmpeg2`, `ps2_runtime`), então um conjunto de patches novo traz os arquivos novos junto.

```sh
cmake -G Ninja -S switch/gow -B build/gow-nx -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake
ninja -j 6 -C build/gow-nx gow_vu1_tasks_nro
```

O `-j 6` evita esgotar a memória nos arquivos da VU1 ([guia 01](../../guia/01-ambiente.md#memória-e-jobs-do-ninja)).

Rode pelo bash do devkitPro, como o resto do repositório ([guia 01](../../guia/01-ambiente.md)). `GOW_RUNTIME_DIR` aponta para o runtime com os patches (padrão: `build/gow-pc/engine/runtime`), e `GOW_VU1N_DIR` aponta para o código de VU1 gerado no PC.

### O que o runtime precisou para compilar com o devkitA64

Nenhum arquivo do upstream foi editado. Tudo entrou por `switch/gow/compat/` (vem antes no include path) e por um prelúdio incluído à força:

| Erro | Causa | Correção |
|---|---|---|
| `xmmintrin.h`/`immintrin.h`: No such file | vários `.cpp` incluem as intrínsecas x86 direto, fora do `#if USE_SSE2NEON` dos headers | `compat/<x>mmintrin.h` incluem `sse2neon.h` |
| `__rdtsc` was not declared | contador de ciclos x86 nas métricas do GS | `#define __rdtsc _rdtsc` nos mesmos headers (o sse2neon lê o timer genérico do ARM) |
| `GLFW/glfw3.h`: No such file | fora do Windows, `gs_gl.cpp` cria os contextos do GS com GLFW | `compat/GLFW/glfw3.h` + `src/glfw_egl.cpp`: as 7 funções usadas, sobre EGL. Uma "janela" é um contexto com pbuffer 16x16 que compartilha objetos com o da janela do jogo |
| `dlfcn.h`: No such file | o compilador de VU1 em segundo plano (`ps2_vu1_jit.inl`, `GOW_VU1N_JIT`) compila uma biblioteca e a carrega com `dlopen` | `compat/dlfcn.h` com um `dlopen` que sempre falha: o VU1 fica no código pré-compilado e no interpretador |
| `timegm` was not declared | o newlib não tem | declarado em `compat/prelude.h`, implementado em `src/nx_compat.c` |
| `common/Pcsx2Defs.h`: No such file | `ee_ref/` espera estar no include path | `src/lib/ee_ref` no include path |
| `xxhash.h`: No such file | o upstream baixa o xxHash no CMake | o mesmo `FetchContent`, v0.8.3 |
| `LoadImage`, `ImageFormat`, `UnloadImage` indefinidos (link) | pacotes de textura e ícones usam o raylib | `src/raylib_nx.cpp`, com stb_image (sempre RGBA8) |

Ao contrário do GH, o runtime do GoW **não** precisa do header que sombreia `ps2_runtime_macros.h` para o bug do GCC com `_mm_move_sd` ([guia 06](../../guia/06-runtime.md)): as macros `SET_GPR_*` dele gravam os 64 bits baixos com um `memcpy` escalar, e o código gerado não chama o `Ps2SetGprLow64` antigo (conferido nos 6.418 arquivos).

Com isso, `libps2_runtime.a` (77 fontes), `libps2_iop.a` e `libmpeg2.a` compilam, e o `gow_vu1_tasks.nro` linka.

## Alvos

| Alvo | O que é |
|---|---|
| `gow_vu1_tasks_nro` | benchmark do VU1: o replay isolado de tarefas do upstream (`tools/test/vu1_tasks.cpp`), com o código de VU1 de `GOW_VU1N_DIR` |
