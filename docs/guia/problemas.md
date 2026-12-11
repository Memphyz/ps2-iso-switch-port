# Problemas: índice por sintoma

Procure aqui o que você está vendo: a mensagem, o código de erro ou o comportamento. Cada linha dá a causa, a correção e o link para a explicação completa. Para achar mais rápido, use `Ctrl+F` ou `grep -n "<termo>" docs/guia/problemas.md`. Se não achar, `grep -rn "<termo>" docs/` procura em todos os docs.

As linhas marcadas com **[GH]** ou **[GoW]** aconteceram em um jogo só, mas o padrão costuma se repetir. Problemas do agente que controla o console estão em [12-agente.md](12-agente.md#problemas-e-sintomas).

**Áreas:** [ambiente e build](#ambiente-e-build) · [boot e runtime](#boot-e-runtime) · [saída e crash](#saída-e-crash) · [renderer e GPU](#renderer-e-gpu) · [áudio](#áudio) · [controles](#controles) · [desempenho](#desempenho) · [NSP e instalação](#nsp-e-instalação) · [console e testes](#console-e-testes)

## Ambiente e build

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| instalador do devkitPro com `/S` sai com 0 e não instala nada | o modo silencioso não escolhe componentes → rode com a interface e marque **Switch Development** | [01](01-ambiente.md#instalar-o-devkitpro) |
| MSYS2 do winget sem os pacotes do devkitPro | repositórios não configurados → use o instalador oficial (`C:\devkitPro\msys2`) | [01](01-ambiente.md#instalar-o-devkitpro) |
| `CMake must be installed and launched from msys2` | CMake nativo do Windows com o `Switch.cmake` → CMake do bash do devkitPro | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| o cmake refaz o cache e baixa as dependências de novo | rodou do Git Bash, que tem outro `cmake` → sempre `C:/devkitPro/msys2/usr/bin/bash.exe -lc "..."` | [01](01-ambiente.md#shell) |
| `compiler_depend.make: *** multiple target patterns` | o make do MSYS lê o `C:` dos `.d` → `-G Ninja` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| PCH quebra: `cmake_pch.h` inclui `/c/...` | caminho MSYS para um GCC nativo → `-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| `UNITY_BUILD` grava `#include "/c/..."` e quebra | idem → `switch/cmake/unity.cmake` | [02](02-build.md#unity-build-próprio) |
| `find_package(Python3)` não acha o Python | cross build só procura no sysroot → `-DPython3_EXECUTABLE=C:/.../python.exe` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| `$ENV{USERPROFILE}` vira `C;/Users/...` | o CMake do MSYS2 estraga a variável → caminho num script com `cygpath -u` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| link com `libfreetype.a` falha (símbolos do HarfBuzz) | dependência circular → `-lfreetype -lharfbuzz -lfreetype -lbz2 -lpng16 -lz` | [01](01-ambiente.md#build-sem-cmake-e-em-ci-visto-no-porte-do-god-of-war) |
| `dkp-pacman` falha às vezes no CI | servidor instável → até 3 tentativas com 5 s de intervalo | [01](01-ambiente.md#build-sem-cmake-e-em-ci-visto-no-porte-do-god-of-war) |
| faltam submódulos (GHClassic, PS2Recomp, libchdr) | clone sem `--recursive` → `git submodule update --init --recursive` | [README](../../README.md#1-git-e-o-repositório) |
| `'cerr' is not a member of 'std'` | o clang puxava o include indiretamente → include no `switch/compat/prelude.h` | [02](02-build.md#diferenças-de-compilador) |
| `execinfo.h` ou `sys/utsname.h`: No such file | o newlib não tem → header em `switch/compat/` | [02](02-build.md#diferenças-de-compilador) |
| `volk.h: No such file`, vindo de um header de estatísticas | header do upstream puxa a API gráfica → header sombra só com os tipos | [02](02-build.md#diferenças-de-compilador) |
| `cannot convert 'ns::T*' to 'T*'` | `struct T *x` dentro de namespace declara `ns::T` → `struct T;` global no prelúdio | [02](02-build.md#diferenças-de-compilador) |
| `GHC_VERSION` (ou outra macro por arquivo) não declarada | o upstream define por arquivo → `set_source_files_properties` | [02](02-build.md#diferenças-de-compilador) |
| `sysconf` indefinido no link | o newlib declara, a libnx não implementa → `nx_posix.c` | [06](06-runtime.md#4-sysconf-ausente-e-switch_bootstrap-indefinido-no-link) |
| `SWITCH_bootstrap` indefinido no link | a config do SDL vinha do PCH desligado → `-include SDL_internal.h` no `SDL3-static` | [06](06-runtime.md#4-sysconf-ausente-e-switch_bootstrap-indefinido-no-link) |
| não há SDL3 no pacman (só SDL2) | o SDL3 do Switch só existe na branch `switch-sdl-3.4` → `switch/cmake/deps.cmake` | [02](02-build.md#sdl3-no-switch) |
| o CMake do runtime baixa raylib, ImGui, FFmpeg | runtime feito para desktop → fontes numa lista própria, `SOURCE_SUBDIR none` | [02](02-build.md#rodar-o-runtime-sem-o-cmake-do-runtime) |
| `[raylib-nx] X called` no log | caminho que ainda depende do raylib → implementar; `nm -u` lista o que falta | [02](02-build.md#bibliotecas-de-desktop-sem-a-biblioteca) |
| `upstream.cmake` falha alto | o upstream mudou e uma âncora de texto sumiu → atualizar as âncoras | [02](02-build.md#ler-o-cmake-do-upstream-em-vez-de-copiar) |
| mudar um header recompila todo o código gerado (~30 min) | todo o gerado inclui o header → teste macros num arquivo pequeno antes | [05](05-codigo-gerado.md#regras) |
| uma função escapa do `--wrap` | o wrap só pega chamadas entre objetos → `nm` (precisa ser `U` no chamador); prefira o argumento de `main` | [10](10-modulos.md#os---wrap-do-link) |
| aritmética ou ponto flutuante divergem do console (código gerado) | UB de estouro, aliasing, FMA → `-fwrapv -fno-strict-aliasing -ffp-contract=off` | [11](11-automacao.md#segundo-caso-estudado-vitart-god-of-war-ps-vita) |
| colisão de símbolos ao ligar vários módulos gerados | todos exportam os mesmos nomes → `ld -r` + `objcopy -G` / `--redefine-sym` **[GoW]** | [referencia](../jogos/god-of-war/referencia.md#cadeia-de-build) |
| `FileNotFoundError` ao gerar o código **[GH]** | `build_tools` antes de `ensure_venv` → use `switch/tools/generate.py` | [gh build](../jogos/gh-classic/build.md#gerar-o-c-do-jogo) |
| o recompilador sumiu do GitHub | dependência externa → guarde uma cópia do commit usado | [00](00-avaliacao.md#checklist) |

## Boot e runtime

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| só um NRO aparece no hbmenu | um NRO por pasta → pastas separadas | [06](06-runtime.md#1-hbmenu-mostra-um-nro-por-pasta) |
| `disc image "sdmc:/switch/x/sdmc:/switch/x/..."` (`sdmc:` em dobro) | `getcwd()` devolve `sdmc:/...` → `--wrap=getcwd` em `nx_posix.c` | [06](06-runtime.md#2-sdmc-duplicado-nos-caminhos) |
| `could not write .../input.ini` em loop | no FAT o `rename` não sobrescreve → `--wrap=rename` | [06](06-runtime.md#3-rename-não-sobrescreve-no-fat) |
| `[crash] signal 6` no boot; `uncaught St12system_error: Function not implemented` | `pthread_detach` dá ENOSYS → `--wrap=pthread_detach` | [06](06-runtime.md#5-stdthreaddetach-lança-system_error-enosys) |
| roda sem crash, `game: 0.0 fps`, nenhum draw, preso num construtor estático | GCC 16.1 + sse2neon perdem o `sxtw` → sombra `switch/shadow/ps2_runtime_macros.h` | [06](06-runtime.md#6-gcc-161--sse2neon-perdem-a-extensão-de-sinal-dos-registradores-o-grande) |
| NSP abre e fecha em menos de 1 s; log só com `[crash] std::terminate`; "could not open" | `absolute("romfs:/...")` vira relativo → wrap de `std::filesystem::absolute` (`nx_paths.cpp`) | [06](06-runtime.md#7-caminhos-com-dispositivo-viram-relativos-no-stdfilesystem) |
| a mensagem de erro some; `std::terminate` quando o `main` volta | `std::thread` ainda joinable → `join` no destrutor | [06](06-runtime.md#7-caminhos-com-dispositivo-viram-relativos-no-stdfilesystem) |
| `pthread_create` falha com 12 (ENOMEM) depois de um tempo | thread destacada não devolve a pilha → pool de threads paradas | [06](06-runtime.md#9-pthread_create-falha-com-enomem-depois-de-um-tempo) |
| crash raro numa thread que nem fazia E/S | `fsFileRead`/`Write` tira as páginas do buffer durante o IPC → E/S por buffer próprio + `memcpy` | [06](06-runtime.md#10-ler-arquivo-direto-na-memória-emulada-derruba-outra-thread) |
| FFmpeg não abre `sdmc:/...` | lê `sdmc:` como protocolo → prefixo `file:` | [06](06-runtime.md#11-bibliotecas-que-leem-sdmc-como-protocolo) |
| `pread`/`pwrite` não existem | o newlib não tem → trava global + `lseek` | [06](06-runtime.md#12-preadpwrite-ausentes) |
| crash aleatório ou pilha estourada numa thread | `std::thread` nasce com ~128 KB → `--wrap=pthread_create` com 4 MB (`nx_threads.cpp`) | [02](02-build.md#pilha-das-threads) |
| pool de threads com zero threads | `hardware_concurrency()` devolve 0 → corrigir no jogo | [03](03-sondagem.md#o-que-isso-ensina-vale-para-qualquer-porte) |
| `temp_directory_path fails: No such file or directory` | sem `TMPDIR` → `setenv` no `userAppInit` | [03](03-sondagem.md#o-que-isso-ensina-vale-para-qualquer-porte) |
| o jogo não trava, mas não anda | a thread do console espera algo → retrato do agendador | [06](06-runtime.md#ferramentas-de-diagnóstico-que-valem-para-qualquer-porte) |
| fastmem por SIGSEGV, `mmap` fixo ou `ucontext` não funcionam | o Horizon não tem → reescrita; avalie antes de começar | [00](00-avaliacao.md#checklist) |
| heap corrompido depois de trocar o `malloc` | `realloc`/`calloc`/`memalign` passam pelo wrap → embrulhe os seis `_*_r` | [09](09-desempenho.md#alocador) |
| save não grava; laços de "retry"; tela preta na seleção **[GH]** | o cache de disco servia o `save.bin` → só arquivos read-only com 32 MB ou mais | [09](09-desempenho.md#cache-de-disco) |
| edição nova roda a 60 fps ou com os padrões do PC | pasta de dados sem `settings.ini` → escrever um inicial | [08](08-nsp.md#configurações-da-primeira-execução) |
| profiler ligado em todas as edições | `profile.on` em caminho fixo → caminhos relativos à edição | [08](08-nsp.md#configurações-da-primeira-execução) |
| interceptar a pasta de dados não basta | a 1ª chamada vem do mesmo objeto → embrulhe `main` e passe `--data` **[GH]** | [gh nsp](../jogos/gh-classic/nsp.md#como-o-gh-acha-os-discos-e-grava-os-dados) |
| boot de ~55 s; amostras em `yylex` **[GH]** | scripts DTA interpretados → CPU a 1785 MHz; pré-compilar é a próxima opção | [gh boot](../jogos/gh-classic/boot.md#onde-o-boot-passa-o-tempo) |
| `vkEnumeratePhysicalDevices` devolve 0 | o NVK não expõe o GM20B → `NVK_I_WANT_A_BROKEN_VULKAN_DRIVER=1` | [00](00-avaliacao.md#ecossistema-do-switch-dezembro-de-2026) |

## Saída e crash

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| erro **2168-0001** (Instruction Abort) ao fechar ou abortar, sem log | `abort`/`exit`/`terminate` voltam ao hbloader com threads vivas → saída única com `svcExitProcess()` | [06](06-runtime.md#8-erro-2168-0001-ao-sair-sem-log) |
| fechar pelo HOME trava | destrutores estáticos sob threads vivas → `appletLockExit()` + saída sem destrutores | [06](06-runtime.md#8-erro-2168-0001-ao-sair-sem-log) |
| `abort()` deixa só "signal 6" no log | → handler de `std::terminate` grava tipo e `what()` (`nx_backtrace.cpp`) | [06](06-runtime.md#ferramentas-de-diagnóstico-que-valem-para-qualquer-porte) |
| o program ID do crash report não é o do homebrew | é o do jogo usado no title takeover → normal | [04](04-console.md#onde-o-console-registra-erros) |
| código de erro do sistema sem o app abrir | → `strings -n 4` em `atmosphere/erpt_reports/<uuid>` | [04](04-console.md#onde-o-console-registra-erros) |
| transformar o PC de um crash em função | → `aarch64-none-elf-addr2line -f -C -e jogo.elf 0xOFFSET` | [receitas](receitas.md#diagnóstico) |

## Renderer e GPU

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| imagem 100% preta, nenhum erro no `libdeko3dd` | `gl_ClipDistance` descarta tudo no deko3d (causa em aberto) → `dksh.cmake` tira o corte | [07](07-renderer.md#armadilhas) |
| todo quadro de cabeça para baixo (não espelhado) | Y de recorte oposto ao Vulkan → negar `gl_Position.y`, ou `DkSwizzle_NegativeY` | [07](07-renderer.md#armadilhas) |
| nada desenhado com altura de viewport negativa | o deko3d usa o viewport como recorte → viewport positivo + swizzle | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| o `uam` rejeita `push_constant` ou descriptor sets | → `layout(std140, binding = 0) uniform`, `binding = S*8+B` | [07](07-renderer.md#shaders) |
| bindings colidem ao tirar `set =` | sets diferentes usam os mesmos números → achatar em `S*8 + B` | [07](07-renderer.md#armadilhas) |
| `gl_VertexIndex`/`gl_InstanceIndex` não declarados | → `gl_VertexID`/`gl_InstanceID` | [07](07-renderer.md#shaders) |
| shader lê lixo; só o `libdeko3dd` avisa | uniform buffer fora do múltiplo de 256 → arredondar | [07](07-renderer.md#armadilhas) |
| shader não roda | precisa de `DkMemBlockFlags_Code` | [07](07-renderer.md#armadilhas) |
| o deko3d não consegue a janela | o vídeo do SDL pega a `NWindow` → só `SDL_INIT_EVENTS` | [07](07-renderer.md#armadilhas) |
| `[gpu] command buffer grew` | faltou memória de comandos → informativo, cresce sozinho | [07](07-renderer.md#sincronização-e-memória) |
| comandos corrompidos depois de `dkCmdBufClear` | volta a um pedaço que a GPU ainda lê → `dkCmdBufAddMemory` | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| descritores ou dados da CPU não vistos pela GPU | → `dkCmdBufBarrier(..., Descriptors \| L2Cache)` no início; `dkMemBlockFlushCpuCache` | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| imagens de 8 linhas ou menos invadem a seguinte | → `DkImageFlags_CustomTileSize` + `DkTileSize_OneGob` | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| erro de GPU só aparece um quadro depois | o deko3d acusa na fence → anel de passos despejado no `cbDebug` | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| comparação ou stencil errados | enums em outra ordem → `+1` em `DkCompareOp`/`DkStencilOp` | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| quadro borrado, lixo na borda com escala acima de 1x | meio pixel do D3D9 → +0,5 antes da escala; cortar `ceil(0,5·s − 0,5)` | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| `dkCmdBufCopyImage` lento (0,9 ms em 720p) | motor 2D → copiar com triângulo de tela cheia e `texelFetch` | [07](07-renderer.md#do-porte-do-god-of-war-deko3d) |
| jogo parado no 1º carregamento, GPU em 0% **[GoW]** | faltam shaders traduzidos → coletar `shaders/miss` jogando | [07](07-renderer.md#shaders-traduzidos-do-console) |
| fragment shader com ~3x as instruções | `packHalf2x16` que o `uam` não elimina → `vec2` | [07](07-renderer.md#shaders-traduzidos-do-console) |
| uniforms lentos (LDG pela L2) | SSBO do spirv-cross → `layout(std140) uniform` | [07](07-renderer.md#shaders-traduzidos-do-console) |
| tela preta num pós-processamento (FSR) | → modo de teste por uniform + leitura de volta | [07](07-renderer.md#pós-processamento-e-escala) |
| resolução errada ao trocar portátil/TV | → `appletGetOperationMode()` por quadro, `nwindowSetDimensions` | [07](07-renderer.md#pós-processamento-e-escala) |
| cópia do quadro de vídeo cai na CPU (NVDEC) | endereço/pitch fora de 256 → pool alinhado | [07](07-renderer.md#vídeo-fmv-pelo-nvdec) |
| memória acaba em minutos com vídeo | texturas de um quadro só → descarte rápido | [07](07-renderer.md#vídeo-fmv-pelo-nvdec) |
| tela preta por ~35 s no boot | → tela de carregamento (`nx_loading.cpp`) | [07](07-renderer.md#tela-de-carregamento) |
| tempos de GPU ~1,63x menores que os reais | carimbos são ticks → `dkTimestampToNs` | [09](09-desempenho.md#instrumentação-uma-rodada-só) |
| sombras ou faixas erradas no visual do 360 **[GH]** | bindings do `x360.frag` → tabela achatada | [gh renderer](../jogos/gh-classic/renderer.md#bindings-achatados) |

## Áudio

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| o som para de vez depois de alguns segundos | thread de áudio do SDL na mesma prioridade do jogo → núcleo 2, prioridade 0x28 (`nx_trace.cpp`) | [04](04-console.md#áudio-a-thread-do-dispositivo-pode-morrer-de-fome) |
| `[audio] device restarted` no log | `audrenWaitFrame` preso → a voz é reiniciada sozinha (informativo) | [04](04-console.md#áudio-a-thread-do-dispositivo-pode-morrer-de-fome) |
| áudio reinicia logo depois dos dumps do profiler | dump na prioridade de amostragem → dump em prioridade baixa | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| `audout` recusa o buffer ou toca na taxa errada | só 48 kHz, buffers alinhados a 0x1000 → reamostrar, `aligned_alloc` | [04](04-console.md#audout-direto-sem-sdl) |
| micro-cortes no começo de cada som | → 32 ms no anel antes de tocar | [04](04-console.md#audout-direto-sem-sdl) |
| o próximo NRO não abre o áudio | serviço ainda aberto → `audoutStopAudioOut` + `audoutExit` | [04](04-console.md#audout-direto-sem-sdl) |
| engasgos com a GPU ocupada | áudio abaixo da gravação de comandos → 0x28 | [04](04-console.md#audout-direto-sem-sdl) |

## Controles

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| o jogo não reage a nenhum botão; os 8 npads parecem um só | mesmo GUID e path `NULL` no SDL3 → `--wrap=SDL_GetJoystickPath` (`nx_joystick.c`) | [04](04-console.md#controles-sdl3-no-switch) |
| A e B (X e Y) trocados | o `SOUTH` do SDL é o B do Switch → `SDL_AddGamepadMapping` | [04](04-console.md#controles-sdl3-no-switch) |
| personagem mais lento na diagonal | stick redondo → `circle_to_square` | [04](04-console.md#controles-sdl3-no-switch) |
| até 35 ms na thread principal lendo `GHClassic.controllers` **[GH]** | `stat` a cada 0,5 s → wrap de `ownsControllers` | [gh boot](../jogos/gh-classic/boot.md#controles) |

## Desempenho

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| uma thread trava outra de mesma prioridade; spin lock eterno | o Horizon não fatia o tempo → `Mutex` da libnx, núcleos com máscara `0x6` | [09](09-desempenho.md#regras-do-horizon-que-mudam-tudo) |
| fixar threads por núcleo piorou | → núcleo preferido com máscara permissiva | [09](09-desempenho.md#regras-do-horizon-que-mudam-tudo) |
| E/S na thread do jogo em quase todo quadro lento | leitura do disco setor a setor → `nx_disc_cache.cpp` | [09](09-desempenho.md#cache-de-disco) |
| `_malloc_r`/`_free_r` com 12% da thread | dlmalloc com trava global → `nx_malloc.cpp` | [09](09-desempenho.md#alocador) |
| travadas de 50 a 90 ms a cada 10 s | `fflush` do log no SD → log em buffer gravado por uma thread | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| chamadas de serviço a cada quadro | `stat` de arquivo de configuração → thread observadora | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| picos a cada 5 s | capturas de diagnóstico → só com arquivo-gatilho | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| o sistema de arquivos parado por 5 a 20 s | arquivo gravado em pedaços pequenos → um único `fwrite` | [09](09-desempenho.md#regras-do-horizon-que-mudam-tudo) |
| ~20 ms por arquivo aberto no SD | → pacote com índice | [09](09-desempenho.md#outros-padrões-do-vitart) |
| `[diag] cpu 1020 gpu 768` depois do HOME | o sistema repõe os clocks → `nx_keep_clocks` | [09](09-desempenho.md#clocks-reaplicados) |
| GPU volta a 307 MHz em segundos | o perfil `apm` é reaplicado → `apmSetPerformanceConfiguration(..., 0x92220008)` | [09](09-desempenho.md#clocks-reaplicados) |
| GPU a 76,8 MHz | `ApmCpuBoostMode_FastLoad` → não usar no jogo | [09](09-desempenho.md#clocks-reaplicados) |
| geração de quadros pausa à toa | o vsync contado como GPU → subtrair `dkQueueWaitFence` | [09](09-desempenho.md#instrumentação-uma-rodada-só) |
| abaixo de 31 fps oscilando | → intervalo de swap 2 | [09](09-desempenho.md#ritmo-de-quadros) |
| câmera lenta | VSync → medir a razão tempo do jogo/relógio | [06](06-runtime.md#mais-ferramentas-de-diagnóstico-do-porte-do-god-of-war) |
| o profiler não sobe a pilha | → `-fno-omit-frame-pointer` | [09](09-desempenho.md#profiler-por-amostragem) |
| muita amostra em `svcWaitProcessWideKeyAtomic` | é folga até o vblank, não custo | [09](09-desempenho.md#profiler-por-amostragem) |
| custo de `notify_one` sem ninguém esperando | é syscall → notificar só com `waiters > 0` | [09](09-desempenho.md#regras-do-horizon-que-mudam-tudo) |
| acesso à RAM do guest caro | → sombra das macros de memória; `__restrict` não ajuda | [09](09-desempenho.md#acesso-à-memória-do-guest) |
| `[nx] game frame rate 60`, 28 presents/s **[GH]** | edição sem `settings.ini` → 30 fps inicial | [gh desempenho](../jogos/gh-classic/desempenho.md#edição-gh80s-a-60-fps-2026-12-09) |
| carregamento de ~9 s a 5–14 fps no início da música **[GH]** | CPU da thread do jogo → em aberto | [gh desempenho](../jogos/gh-classic/desempenho.md#edição-gh80s-a-30-fps-2026-12-09-segunda-sessão) |
| travadinha de 0,2 s no meio da música, `[hitch] host ... before 200` | a thread do log grava no SD segurando a trava do `stderr` → copiar e gravar fora da trava | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| 4–5 quadros seguidos de 50 ms com `record 19` | alvo refeito com `dkQueueWaitIdle` → destruição adiada | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| todo boot refaz o que devia estar em cache (fontes, pôsteres) | `/proc/self/exe` não existe → `nx_build_id.cpp` | [09](09-desempenho.md#executável-sem-procselfexe) |
| o profiler não acha a thread do jogo (0 amostras) | `busiest()` só é atualizado por `busyLine()` → chamá-lo uma vez por segundo | [09](09-desempenho.md#profiler-por-amostragem) |
| as últimas ~2 s do log somem na saída | o upstream sai por `std::_Exit` → `--wrap=_Exit` grava o buffer antes | [10](10-modulos.md) |
| o jogo de teste fecha sozinho aos ~15 s | watchdog do cenário (8 s sem consulta à UI) → `GHC_BENCH` | [09](09-desempenho.md#banco-de-testes-com-cenário) |

## NSP e instalação

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| erro **2009-0082** ao abrir, sem log | `system_resource_size` fora do múltiplo de 2 MB → 0x2000000 | [08](08-nsp.md#npdm-o-que-um-aplicativo-precisa) |
| NPDM com ID zero | `title_id*` é ignorado → `program_id`, `program_id_range_min/_max` | [08](08-nsp.md#npdm-o-que-um-aplicativo-precisa) |
| o DBI mostra "fake signature" | o hacBrewPack assina com chave própria → esperado | [08](08-nsp.md#chaves-e-assinatura) |
| o DBI recusa ou o título não abre | sigpatches ausentes ou velhos → atualizar | [08](08-nsp.md#chaves-e-assinatura) |
| NSP acima de 4 GB não vai pelo cartão | FAT32 → MTP do DBI, ou `install` do agente (em fluxo) | [04](04-console.md#instalar-um-nsp) |
| o alvo NSP falha com mensagem em português | falta o ELF, as chaves ou o hacBrewPack → siga a mensagem | [08](08-nsp.md#hacbrewpack) |
| disco cheio de temporários do hacBrewPack | → `ninja -j1` | [08](08-nsp.md#nsp-completo-o-disco-dentro-do-pacote) |
| saves não gravam no NSP | romfs é só leitura → pasta de dados no SD por argumento de `main` | [08](08-nsp.md#nsp-completo-o-disco-dentro-do-pacote) |
| ícone padrão da libnx | sem `tools/art/` → `sh switch/tools/get_icons.sh` | [08](08-nsp.md#ícones) |
| um launcher que encadeia NROs não abre nada no NSP | sem hbloader, `envHasNextLoad()` é falso → um título por jogo | [08](08-nsp.md#dois-formatos-para-quem-clona) |
| `install` do agente: `0xe401`, SHA-256, NCZ | veja a tabela do agente | [12](12-agente.md#problemas-e-sintomas) |

## Console e testes

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| homebrew com ~442 MB de memória | abriu pelo Álbum → title takeover (segurar R num jogo), ou `run` do agente | [04](04-console.md#rodar-um-nro) |
| `curl -C -` diz que enviou, mas nada muda | o arquivo remoto é maior → enviar sem `-C -` | [04](04-console.md#transferir-arquivos-ftp-do-dbi) |
| a porta 1234 não manda banner | é a instalação pela rede do DBI, não FTP | [04](04-console.md#transferir-arquivos-ftp-do-dbi) |
| `nxlink.exe` trava | o sphaira não responde à descoberta UDP → `run` do agente | [12](12-agente.md#problemas-e-sintomas) |
| `/switch/...` vira `C:/Program Files/Git/switch/...` | Git Bash → `MSYS_NO_PATHCONV=1` | [12](12-agente.md#antes-de-usar) |
| o agente recusa o login, não responde ou o console congelou | veja a tabela do agente | [12](12-agente.md#problemas-e-sintomas) |
| `write ... failed (card full?)` com espaço sobrando | arquivo acima de 4 GB no FAT32 → substituição de exefs sobre o NSP instalado | [09](09-desempenho.md#banco-de-testes-com-cenário) |
| um NRO não monta o romfs de outro título (`0xcbf39a02`, `2002-6000`) | sem permissão → substituição de exefs | [09](09-desempenho.md#banco-de-testes-com-cenário) |
| segurar R no título não abre o hbmenu | o takeover do Atmosphère só vale para IDs `0100…` → NSP com ID de aplicativo | [08](08-nsp.md) |
| a macro abriu o jogo errado | a ordem da tela inicial não é a lista de aplicativos → `launch --title` confere e fecha o errado | [12](12-agente.md#problemas-e-sintomas) |
| a macro abriu as Configurações | depois de um boot o cursor fica nos botões de cima → `home_first_tile` confere na captura | [12](12-agente.md#problemas-e-sintomas) |
