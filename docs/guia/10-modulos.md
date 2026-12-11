# 10 - Catálogo dos módulos do porte

O que está em `switch/` e no `CMakeLists.txt`, e o que cada peça serve para outro jogo.

| Classificação | O que significa |
|---|---|
| **Genérico** | serve para qualquer jogo no Switch, sem mudar nada |
| **Por recompilador** | serve para todo jogo do mesmo recompilador (PS2Recomp) |
| **Por SDL** | serve para todo upstream que use SDL3 |
| **Do jogo** | só do GH Classic; outro jogo precisa da própria versão, com o mesmo papel |

Hoje tudo convive em `switch/`. Ao começar o segundo jogo, o plano é mover os genéricos para uma pasta comum (`switch/core/`, por exemplo) e cada jogo para a sua. Este catálogo é o mapa para essa mudança.

## Código

| Arquivo | Classificação | O que faz | O que adaptar |
|---|---|---|---|
| `src/nx_startup.cpp` | genérico | `userAppInit`/`userAppExit`: romfs, edição, pasta de dados, `TMPDIR`, clocks no máximo (reaplicados por `nx_keep_clocks`), `settings.ini` inicial do Switch (30 fps), nxlink | o nome da pasta de dados (`/switch/ghclassic`) e os padrões do jogo |
| `src/nx_threads.cpp/.h` | genérico | `--wrap=pthread_create`: pilha mínima de 4 MB, núcleo e máscara por thread, uso de núcleo por segundo | nada |
| `src/nx_posix.c` | genérico | `getcwd` sem `sdmc:`, `rename` que sobrescreve no FAT, `sysconf`, `pthread_detach` | nada |
| `src/nx_paths.cpp` | genérico | `std::filesystem::absolute` que mantém `romfs:/` e `sdmc:/` | nada |
| `src/nx_backtrace.cpp` | genérico | pilha legível num crash, handler de `std::terminate` | o nome do ELF no texto |
| `src/nx_log.cpp` | genérico | `stderr` com buffer de 256 KB, gravado por uma thread a cada 2 s **fora da trava do `stderr`**; `--wrap=_Exit` grava o resto antes de sair | nada |
| `src/nx_build_id.cpp` | genérico | `read_symlink("/proc/self/exe")` devolve `cache/build-id` com um hash do código, para caches com chave no executável | o nome do arquivo, se o jogo guarda o cache em outro lugar |
| `bench/` (`song.dta`, `bench.py`, `settings.ini`) | do jogo (o método é genérico) | música em autoplay por substituição de exefs, com `-DGHC_BENCH=ON` | o cenário e o título |
| `src/nx_malloc.cpp` | genérico | alocador por classes de tamanho na frente do newlib ([09-desempenho.md](09-desempenho.md)) | o tamanho da arena, pelo uso |
| `src/nx_disc_cache.cpp/.h` | genérico | cache de leitura de `.iso` e `.bin`, com leitura antecipada | as extensões, se o jogo usa outro formato |
| `src/nx_diag.cpp/.h` | genérico | `[diag]`: E/S e travas por tipo de thread, clocks, temperatura | quais threads são "jogo" e "principal" |
| `src/nx_profile.cpp` | genérico | profiler por amostragem, `[hitch] game` | qual thread é a do jogo |
| `src/nx_trace.cpp/.h` | por SDL + por recompilador | prioridade da thread de áudio, watchdog do `audren`; contagem de exceções (troca de thread do PS2Recomp) | a parte de exceções só serve ao PS2Recomp |
| `src/nx_joystick.c` | por SDL + do jogo | path único por npad, troca A/B e X/Y; `ownsControllers` | a troca de botões é decisão do jogo; `ownsControllers` é só do GH |
| `src/raylib_nx.cpp`, `src/raylib_codecs.c` | por recompilador | stubs do raylib que o runtime do PS2Recomp chama, decodificadores | nada, para o PS2Recomp |
| `shadow/ps2_runtime_macros.h` | por recompilador | macros de registrador do PS2Recomp sem a falha do GCC + sse2neon; leitura e escrita na RAM do guest com uma comparação só | nada, para o PS2Recomp |
| `src/nx_ee_fast.cpp` | por recompilador | timers do EE e IOP avançados em lotes de ciclos; chamada entre funções do guest sem o desvio do runtime | `GHC_EE_BATCH_CYCLES` (1 desliga) |
| `compat/execinfo.h`, `compat/sys/utsname.h` | genérico | o que falta no newlib | nada |
| `compat/prelude.h` | do jogo (parte genérica) | includes e declarações forçados na camada de jogo | o conteúdo é por jogo |
| `src/host/nx_gpu.cpp/.h` | genérico | device, fila, heaps e descritores do deko3d | nada |
| `src/host/nx_loading.cpp/.h`, `shaders/loading.*` | genérico | tela de carregamento procedural com progresso estimado | texto, cores |
| `src/host/nx_frontend.cpp` | do jogo (laço genérico) | implementa o `VulkanFrontend` do GH Classic: swapchain, ritmo, `[pace]`/`[hitch]`, resolução dinâmica, filme, entrada, áudio | a interface muda por upstream; o laço, as fences, os timestamps e o pacing se copiam |
| `src/host/nx_scene_renderer.cpp/.h` | do jogo | o renderer do GH Classic em deko3d | reescrever por jogo |
| `src/host/scene_renderer.h` | do jogo | header sombra que tira o Vulkan de um include do upstream | um por jogo, se preciso |
| `src/nx_settings_watch.cpp` | do jogo | `rereadGraphics` só quando o `settings.ini` muda | o padrão (função periódica → thread que observa) se reaproveita |
| `src/nx_edition.cpp` | do jogo (técnica genérica) | `--data` no `main`, tema da edição | os nomes mangled e o argumento são do GH |

## Build e ferramentas

| Arquivo | Classificação | O que adaptar |
|---|---|---|
| `switch/cmake/unity.cmake` | genérico | nada |
| `switch/cmake/dksh.cmake` | genérico (para shaders Vulkan) + do jogo | nada, desde que o upstream use GLSL de Vulkan; o corte do filtro de sombra do `x360.frag` é do GH |
| `switch/cmake/deps.cmake` | do jogo (SDL3 genérico) | versões das bibliotecas do upstream |
| `switch/cmake/upstream.cmake` | do jogo (técnica genérica) | as âncoras de texto do CMake do upstream |
| `CMakeLists.txt` | misto | fontes do runtime (por recompilador), lista de `--wrap` (genéricos + do jogo), alvos |
| `switch/nsp/ghclassic.json` | genérico | nome e `program_id` |
| `switch/tools/make_nsp.sh` | genérico | tabela de edições (ID, nome, discos) |
| `switch/tools/get_hacbrewpack.sh` | genérico | nada |
| `switch/tools/get_icons.sh` | genérico | nomes Redump e recortes |
| `switch/tools/profile_report.sh` | genérico | caminho do ELF |
| `switch/tools/generate.py` | do jogo | chama os scripts do upstream |
| `switch/tools/check_doc_links.py` | genérico | nada; confere e resolve os links e âncoras dos docs |
| `switch/probe/main.cpp` | por recompilador | nada, para o PS2Recomp |

## Os `--wrap` do link

O `--wrap=f` faz o linker mandar toda chamada a `f` vinda de **outro** arquivo objeto para `__wrap_f`. O original continua acessível como `__real_f`. É a principal ferramenta para mexer no comportamento sem editar o upstream nem as bibliotecas.

| Wrap | Classificação | Para quê |
|---|---|---|
| `pthread_create`, `pthread_detach` | genérico | pilha, núcleos; `detach` sem ENOSYS |
| `getcwd`, `rename`, `std::filesystem::absolute` | genérico | caminhos com dispositivo, sobrescrever no FAT |
| `setvbuf`, `fflush` | genérico | log fora do caminho do jogo |
| `_read_r`, `_write_r`, `_open_r`, `_stat_r`, `_lseek_r`, `_close_r` | genérico | diagnóstico de E/S e cache de disco |
| `pthread_mutex_lock` | genérico | medir travas |
| `_malloc_r`, `_free_r`, `_realloc_r`, `_calloc_r`, `_memalign_r`, `_malloc_usable_size_r` | genérico | alocador rápido |
| `SDL_GetJoystickPath`, `SDL_InitSubSystem`, `SDL_OpenAudioDeviceStream` | por SDL | controles e áudio |
| `audrvVoiceAddWaveBuf`, `audrenWaitFrame` | por SDL | watchdog do áudio |
| `__cxa_throw`, `pthread_cond_timedwait` | por recompilador | contar trocas de thread e esperas |
| `PS2Memory::advanceEeTimers`, `cyclesUntilNextEeTimerInterrupt`, `resetEeTimers`, `read8..128`, `write8..128`; `IopSubsystem::runEeCycles`; `PS2Runtime::dispatchGuestBranch` | por recompilador | contabilidade do EE em lotes e despacho rápido ([09-desempenho.md](09-desempenho.md)) |
| `main` | do jogo (técnica genérica) | argumentos extras (pasta de dados) |
| `_ZN3gh2...` (`rereadGraphics`, `ownsControllers`, `lastGame`) | do jogo | funções do GH com nome mangled |

Para achar o nome mangled de uma função do jogo: `aarch64-none-elf-nm build/nx/<obj>.o | grep <nome>`.

**Limite:** uma chamada dentro do mesmo arquivo objeto não passa pelo wrap. Confira com `nm` se a referência é indefinida (`U`) no objeto que chama.
