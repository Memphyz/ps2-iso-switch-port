# 02 - Build: compilar o upstream para o Switch sem editá-lo

## Princípio

O projeto original fica em `upstream/<projeto>` como **submódulo fixo e intocado**. Tudo que o Switch precisa fica em `switch/`. Atualizar o upstream é trocar o commit do submódulo, e as diferenças do Switch ficam todas num lugar só. Isso também separa, desde o início, o que é do porte do que é do jogo, que é a base para reaproveitar em outro jogo.

Ordem de preferência para resolver qualquer diferença:
1. **Header sombra** em `switch/src/` ou `switch/shadow/`: um arquivo com o mesmo nome, que vem antes no include path (`BEFORE`).
2. **Header de compatibilidade** em `switch/compat/`, para o que falta no newlib ou na libnx.
3. **Prelúdio** (`switch/compat/prelude.h`), incluído à força em toda a camada de jogo com `-include`.
4. **`--wrap` do linker**: troca uma função do upstream ou de uma biblioteca sem tocar no código ([10-modulos.md](10-modulos.md)).
5. Só em último caso, um **patch** em `switch/patches/`, aplicado no configure.

## Comandos

```sh
# no bash do devkitPro (01-ambiente.md)
cmake -S . -B build/nx -G Ninja -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release
ninja -C build/nx <alvo>
```

`-k 0` no Ninja segue depois de erros e mostra todos de uma vez. É útil na primeira compilação de um projeto em plataforma nova.

## Estrutura

```
CMakeLists.txt              runtime do recompilador, alvos do Switch
switch/cmake/deps.cmake     bibliotecas nas versões do upstream, SDL3 do devkitPro
switch/cmake/upstream.cmake lê a lista de fontes e os dados embutidos do CMake do upstream
switch/cmake/unity.cmake    lotes de unity build com caminhos C:/
switch/cmake/dksh.cmake     shaders GLSL → deko3d (07-renderer.md)
switch/src/                 código do Switch e headers que sombreiam os do upstream
switch/shadow/              headers que sombreiam os do runtime do recompilador
switch/compat/              o que falta no newlib, e o prelúdio
switch/nsp/                 NPDM do NSP (08-nsp.md)
switch/tools/               geração do código, NSP, ícones, relatório do profiler
```

Qual arquivo é genérico e qual é de um jogo: [10-modulos.md](10-modulos.md).

### Ler o CMake do upstream em vez de copiar

Um upstream com CMake monolítico costuma ter a lista de fontes e dezenas de linhas que embutem dados no binário (`configure_file`, `file(READ ... HEX)`). Copiar isso quebra a cada atualização. `switch/cmake/upstream.cmake` lê o arquivo do upstream:

1. corta o bloco `set(<FONTES> ...)` e extrai os caminhos `src/*.cpp`;
2. corta o bloco de dados entre duas âncoras de texto, troca os caminhos relativos por `${UPSTREAM_DIR}/...`, remove o que mexe no alvo do upstream e o `find_package(Python3)`, grava num `.cmake` e dá `include`;
3. **falha alto** se não achar uma âncora, para uma mudança no upstream não passar em silêncio.

As âncoras são de cada jogo. A técnica serve para qualquer upstream.

### Rodar o runtime sem o CMake do runtime

O CMake do runtime de um recompilador costuma baixar coisas de desktop (o do PS2Recomp baixa o raylib inteiro, o ImGui e o FFmpeg). Compile as fontes do runtime direto, numa lista própria no `CMakeLists.txt`, e use do resto só os headers (`SOURCE_SUBDIR none` no `FetchContent`).

Flags para o Cortex-A57:
- `-march=armv8-a+crc+crypto -mtune=cortex-a57`
- `-fno-omit-frame-pointer`, para o profiler subir a pilha ([09-desempenho.md](09-desempenho.md))
- `USE_SSE2NEON` com o sse2neon v1.9.1, se o runtime usa intrínsecos SSE. Leia a armadilha do problema 6 em [06-runtime.md](06-runtime.md) antes de confiar nele.

### SDL3 no Switch

O pacman do devkitPro só tem SDL2. O SDL3 vem do `devkitPro/SDL`, branch `switch-sdl-3.4` (commit fixo `c329016`, base 3.4.0), compilado como `SDL3-static` em `switch/cmake/deps.cmake`. A API da série 3.4 é a mesma em todas as versões menores.

Backends do Switch: vídeo (EGL/GLES pelo switch-mesa), áudio, joystick, teclado de software, touch, filesystem, timers.

Precisa:
- do `switch-mesa` instalado (headers `GLES2/`);
- do PCH desligado;
- de `-include SDL_internal.h` no alvo, porque os backends testam `SDL_VIDEO_DRIVER_SWITCH` antes de qualquer `#include`.

## Diferenças de compilador

Os upstreams de recompilação costumam compilar com clang (llvm-mingw no Windows, Apple clang). O devkitA64 é GCC com newlib. Os erros que aparecem caem quase sempre nestas categorias:

| Categoria | Exemplo típico | Técnica |
|---|---|---|
| Include que o clang puxava indiretamente | `'cerr' is not a member of 'std'` | `#include` no prelúdio |
| Header de SO que o newlib não tem | `execinfo.h`, `sys/utsname.h` | header em `switch/compat/` |
| Header do upstream que puxa a API gráfica | `volk.h: No such file` via um header de estatísticas | header sombra só com os tipos usados |
| Tipo declarado dentro de namespace por engano | `cannot convert 'ns::T*' to 'T*'` | `struct T;` global no prelúdio |
| Macros que o upstream define por arquivo | `GHC_VERSION` não declarado | `set_source_files_properties` no CMake |
| Funções POSIX ausentes ou incompletas | `sysconf`, `pthread_detach` | implementação ou `--wrap` ([06-runtime.md](06-runtime.md)) |

A lista exata de cada jogo fica na ficha dele, por exemplo [GH Classic](../jogos/gh-classic/build.md).

Detalhe do tipo em namespace: escrever `struct T *x` dentro de `namespace ns`, sem declaração prévia, declara `ns::T`, um tipo diferente do `::T` do runtime. Declarar o tipo global antes faz a busca achar o global.

## O executável completo

### Unity build próprio

O código gerado de um jogo tem milhares de arquivos (o GH Classic tem 12.264). Compile em lotes de 32. O `UNITY_BUILD` do CMake **não funciona** neste ambiente: sob o MSYS2 ele grava `#include "/c/..."` nos lotes, e o GCC nativo não abre esse caminho. `switch/cmake/unity.cmake` gera os lotes com caminhos `C:/...` e só regrava um lote quando o conteúdo muda.

### Pilha das threads

`std::thread` no Switch nasce com 128 KB de pilha ([03-sondagem.md](03-sondagem.md)). `switch/src/nx_threads.cpp` usa `-Wl,--wrap=pthread_create`: o linker manda toda chamada a `pthread_create`, incluindo a de dentro da `libstdc++`, para `__wrap_pthread_create`, que garante pelo menos 4 MB e chama a original (`__real_pthread_create`). Vale para qualquer código de desktop.

### Substituir o frontend sem tocar no `main.cpp`

Procure no upstream a **classe ou interface onde a API gráfica entra** e substitua a implementação, não quem a chama. No GH Classic, o `main.cpp` cria um `VulkanFrontend`. O port implementa essa mesma classe em `switch/src/host/nx_frontend.cpp` e não compila o arquivo Vulkan original; o header e o `main.cpp` ficam intactos.

O primeiro passo pode ser um frontend que não desenha nada, só:
- consome os quadros;
- lê a entrada;
- abre o áudio;
- mostra os quadros por segundo.

Isso prova que o jogo roda antes de existir renderer.

### O que roda antes do `main()`

A libnx chama `userAppInit()` antes do `main` e `userAppExit()` depois. `switch/src/nx_startup.cpp` usa isso para:
- `romfsInit()` e a edição do NSP, quando houver ([08-nsp.md](08-nsp.md));
- `chdir` para a pasta de dados no SD. O SDL3 do Switch usa a pasta atual como "pref path", então `settings.ini`, saves e logs vão para lá, seja NRO ou NSP;
- `TMPDIR`, para `temp_directory_path()`;
- subir a CPU para 1785 MHz (`clkrstSetClockRate`) e devolver o clock na saída;
- socket e `nxlinkStdio()`, quando o NRO veio pelo nxlink.

### Bibliotecas de desktop sem a biblioteca

O runtime do PS2Recomp chama 36 funções do raylib (janela, textura, teclado, som), todas em caminhos que o jogo substitui. `switch/src/raylib_nx.cpp` implementa cada uma como stub inerte que **avisa no log na primeira chamada**: se aparecer `[raylib-nx] X called`, aquele caminho ainda depende do raylib. Os decodificadores que o jogo pega do raylib (`stb_image`, `dr_wav`, `dr_mp3`) vêm das cópias em `raylib/src/external`, compiladas em `switch/src/raylib_codecs.c`.

Para achar as funções que faltam: `aarch64-none-elf-nm -u libruntime.a | awk '{print $2}' | sort -u`. Filtre pelo prefixo da biblioteca.
