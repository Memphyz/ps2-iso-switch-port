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
| `src/nx_threads.cpp/.h` | genérico | `--wrap=pthread_create`: pilha mínima de 4 MB, núcleo e máscara por thread (`NX_THREAD_CORES`), prioridade por thread (`NX_THREAD_PRIO=<n>:<prio hex>,...`, menor roda antes, padrão 0x2C), uso de núcleo por segundo | nada |
| `src/nx_posix.c` | genérico | `getcwd` sem `sdmc:`, `rename` que sobrescreve no FAT, `sysconf`, `pthread_detach` | nada |
| `src/nx_paths.cpp` | genérico | `std::filesystem::absolute` que mantém `romfs:/` e `sdmc:/` | nada |
| `src/nx_backtrace.cpp` | genérico | pilha legível num crash, handler de `std::terminate` | o nome do ELF no texto |
| `src/nx_log.cpp` | genérico | `stderr` com buffer de 256 KB, gravado por uma thread a cada 2 s **fora da trava do `stderr`**; `--wrap=_Exit` grava o resto antes de sair | nada |
| `src/nx_build_id.cpp` | genérico | `read_symlink("/proc/self/exe")` devolve `cache/build-id` com um hash do código, para caches com chave no executável | o nome do arquivo, se o jogo guarda o cache em outro lugar |
| `bench/` (`song.dta`, `bench.py`, `settings.ini`) | do jogo (o método é genérico) | música em autoplay por substituição de exefs, com `-DGHC_BENCH=ON` | o cenário e o título |
| `src/nx_malloc.cpp` | genérico | alocador por classes de tamanho na frente do newlib ([09-desempenho.md](09-desempenho.md)); usado pelo GH e pelo God of War | o tamanho da arena, pelo uso |
| `src/nx_disc_cache.cpp/.h` | genérico | cache de leitura de `.iso` e `.bin`, com leitura antecipada | as extensões, se o jogo usa outro formato |
| `src/nx_diag.cpp/.h` | genérico | `[diag]`: E/S e travas por tipo de thread, clocks, temperatura | quais threads são "jogo" e "principal" |
| `src/nx_profile.cpp` | genérico | profiler por amostragem, `[hitch] game` | qual thread é a do jogo |
| `src/nx_trace.cpp/.h` | por SDL + por recompilador | prioridade da thread de áudio; contagem de exceções (troca de thread do PS2Recomp) | a parte de exceções só serve ao PS2Recomp |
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
| `switch/probe/gl/` | genérico | nada; projeto à parte, relata o GL de desktop do switch-mesa ([07](07-renderer.md#o-que-o-opengl-do-switch-mesa-oferece)) |
| `switch/gow/CMakeLists.txt` | do jogo (God of War) | lê as fontes dos CMake do runtime com os patches; aplica os de `switch/gow/patches` (só os que ainda não estão aplicados); `GOW_RUNTIME_DIR`, `GOW_VU1N_DIR` |
| `switch/gow/compat/*mmintrin.h` | por recompilador | nada: intrínsecas x86 incluídas direto, sobre sse2neon, e `__rdtsc` |
| `switch/gow/compat/GLFW/glfw3.h`, `switch/gow/src/glfw_egl.cpp` | genérico | nada: contextos GL compartilhados (GLFW) sobre EGL, para qualquer upstream que cria contextos com GLFW |
| `switch/gow/compat/dlfcn.h` | genérico | nada: `dlopen` que sempre falha |
| `switch/gow/compat/prelude.h`, `switch/gow/src/nx_compat.c` | genérico | `timegm` para o newlib |
| `switch/gow/src/raylib_nx.cpp` | do jogo | as funções de raylib que o runtime do GoW chama; por ora, imagens com stb_image |
| `switch/gow/src/gow_nx_startup.cpp`, `gow_nx_paths.cpp` | do jogo | início no Switch: `env.txt`, log por TCP, romfs, argumentos, padrões do renderer, clocks; cartões de memória no SD |
| `switch/gow/src/gl_lock.cpp`, `gl_lock_thunks.S` | genérico | trava única sobre toda função GL e EGL, para upstreams com GL em várias threads no nouveau do switch-mesa (erro 2520) |
| `switch/gow/src/gs_upload.cpp`, `gs_readback.cpp` | do jogo (o método é genérico) | envio de texturas e leitura do quadro por compute shader, sem a espera do driver |
| `switch/gow/src/present_on_flip.cpp` | do jogo | uma thread pede o quadro ao GS quando o jogo troca de quadro; o host não espera a fila do GS e só redesenha a tela quando há quadro novo pronto |
| `switch/gow/src/gs_shader_variants.cpp` | do jogo (o método é genérico) | compila no boot versões do shader do GS com os casos comuns como constantes |
| `switch/gow/src/fsr1_scaler.cpp` | genérico para quem apresenta com a raylib | EASU do FSR 1 no lugar do ampliador, por `--wrap=LoadShaderFromMemory`; amostras presas ao quadro |
| `switch/gow/patches/async-ram-present.patch` | do jogo | no runtime: apresentação pela RAM posta na fila do GS (`PresentAsync`, `Op::CallOnce`) em vez de esperar a fila esvaziar; avisa `gow_switch_present_ready`. Aplicado pelo `switch/gow/CMakeLists.txt` no configure |
| `switch/gow/patches/inline-hot-helpers.patch` | por recompilador (PS2Recomp com GCC) | no runtime: `always_inline` no checkpoint do EE (`advanceQuiet`, `eeCheckpointDue`, `eeCheckpointQuiet`) e em `Ps2ScratchpadFastPtr`, que o GCC deixava fora de linha nos lotes de unidade ([09](09-desempenho.md#inline-que-o-gcc-recusa-god-of-war-2026-12-12)) |
| `switch/gow/patches/vu1n-gcc-musttail.patch` | por recompilador (PS2Recomp com GCC 15+) | `VU1N_MUSTTAIL` vira `[[gnu::musttail]]` e a profundidade do encadeamento da VU1 nativa sobe de 64 para 4096, como no clang |
| `switch/gow/patches/vu1n-inline-chain.patch` | por recompilador | `VU1NativeAccess::chain` inline no header: a passagem comum entre blocos nativos (tempo ocioso, sem flags de entrada, tail, escalar, checagem de lanes nem commit) feita no código do bloco; o resto em `chainFull` (o antigo `chain`). `GOW_VU1N_INLINE_CHAIN=0` desliga |
| `switch/gow/patches/vu1n-regions.patch` | por recompilador | suporte às regiões da VU1 (blocos ligados numa função só): registro, validação e invalidação quando o microcódigo troca, flags e histórico adiados até a saída, atalho de tempo para quem lê Q/P; `GOW_VU1N_REGIONS=0` desliga |
| `switch/gow/patches/gs-mesh-path.patch` | por recompilador | caminho direto de malhas no GS: laços de triângulos dos pacotes GIF viram vértices compactos com índices ([resultado](../jogos/god-of-war/desempenho.md#caminho-de-malhas-do-gs-2026-12-13)); `GOW_GS_MESH=0` desliga, `GOW_GS_MESH_CHECK=1` compara com o antigo |
| `switch/gow/patches/gs-batch-stats.patch` | por recompilador | contadores de lotes e custo do GS (`GOW_GS_BATCH_STATS=1`), com `cntpct_el0` |
| `switch/gow/patches/vu1-exact-flags-lazy.patch` | por recompilador | flags exatas do FMAC sem conversões de 128 bits desnecessárias |
| `switch/gow/patches/gif-arbiter-fast-path.patch` | por recompilador | um XGKICK sem pacotes na fila toma uma trava em vez de quatro |
| `switch/gow/patches/gs-shuffle-cache.patch` | por recompilador | guarda os vértices dos sprites de troca de canais, que o backend refazia a cada quadro ([medida](../jogos/god-of-war/desempenho.md#troca-de-canais-refeita-a-cada-quadro-2026-12-13)) |
| `switch/gow/patches/menu-chord-off.patch` | do jogo | − e + juntos não abrem o painel de ajustes e trapaças do projeto do PC; `GOW_NX_MENU=1` religa |
| `switch/gow/patches/save-backup-notice.patch` | do jogo | pula a cópia de segurança do lançador do PC depois de cada save, e o aviso de falha dela |
| `switch/gow/patches/gs-ring-cache.patch` | por recompilador | anel do estágio GS de 1 MB (era 8 MB, maior que o L2) e campos de cada thread em linhas de cache separadas |
| `switch/gow/compat/nx_rdtsc.h` | genérico | `__rdtsc` em `cntpct_el0` (o `_rdtsc` do sse2neon lê `cntvct_el0`, que o Horizon não permite) |
| `switch/gow/tools/vu1_regions.py` | por recompilador | gera as regiões a partir do microcódigo capturado, usando o `vu1n_gen.py` do upstream; saída em `GOW_VU1N_REGION_DIR`. Com `--blocks`, gera também os blocos nativos (`GOW_VU1N_DIR`) com as mesmas operações embutidas ([resultado](../jogos/god-of-war/desempenho.md#resultado-das-regiões-2026-12-13)) |
| `switch/gow/src/gow_pgo.cpp` | genérico | só no build `GOW_PGO=generate`: grava os contadores do PGO após `GOW_PGO_DUMP_SECS` e troca o `\` do nome do `.gcda` por `/` (wrap de `fopen`) |
| `switch/gow/src/side_thread.h` | genérico | threads auxiliares do porte pela libnx, fora da numeração de `NX_THREAD_CORES` |
| `switch/gow/src/audio_jitter.cpp` | do jogo (o método vale para qualquer runtime que gera áudio no relógio do guest) | buffer adaptativo entre o SPU2 emulado e o dispositivo: taxa que segue o nível, sem estalos quando o jogo gera som em rajadas |
| `switch/gow/src/gl_state_cache.cpp` | genérico (qualquer renderer GL que reaplica estado por lote) | escolhe a versão enxuta do shader em cada desenho (`gs_shader_variants.cpp`); cache de estado GL no estilo do `GLState` do PCSX2, entre o `glfwGetProcAddress` dos contextos do GS e o lock: pula uniform, programa, blend, profundidade, máscara de cor, framebuffer e `glTexParameteri` que não mudam; `glGetError` devolve 0. Por thread, zerado ao trocar de contexto. `GOW_GL_STATE_CACHE=0` desliga, `GOW_GL_GETERROR=1` mantém o `glGetError` real |
| `switch/src/nx_audren_watchdog.cpp` | genérico (SDL) | religa a voz quando o áudio do SDL fica preso no `audrenWaitFrame` e o som pararia de vez; usado pelo GH e pelo God of War |
| `switch/gow/src/frame_cap.cpp` | do jogo (o método vale para jogos de passo variável) | trava os quadros do jogo em 30 (`GOW_FRAME_CAP`, 0 desliga): `--wrap` da espera de quadro gerada (`sub_0017A1D0`), que atrasa a thread do EE no relógio do guest (`EeScheduler::delayCurrent`) na entrada. Antes, alcança o relógio real (`catchUpToHost`; `GOW_CLOCK_CATCHUP=0` desliga), sem o que a trava segura o jogo abaixo de 30 ([por quê](../jogos/god-of-war/desempenho.md#o-relógio-do-jogo-atrasado-2026-12-13-tarde)); o quadro pronto sai sem esperar o VBlank (`GOW_FRAME_VBLANK=1` volta) |
| `switch/gow/src/stale_listener_guard.cpp` | do jogo (o método vale para qualquer travamento dentro do código do jogo) | `--wrap` de duas funções geradas (`sub_0017ECE0`, `sub_0017ED88`): antes de o descarregamento de uma fase avisar os objetos registrados, tira da lista os que já foram apagados e diz no log quem eram (`[stale-listener]`). `GOW_STALE_LISTENER_TEST=1` estraga um registro de propósito ([caso](../jogos/god-of-war/estabilidade.md)) |
| `switch/gow/src/pool_reserve.cpp` | do jogo (o método vale para reservas fixas que o jogo não confere) | `--wrap` do alocador de blocos (`sub_0013DA10`): reserva vazia ganha lotes de 16 blocos de 128 KB livres abaixo do ELF, em vez de o jogo receber zero. `GOW_POOL_RESERVE=0` desliga, `GOW_POOL_DIAG=1` mede ([caso](../jogos/god-of-war/estabilidade.md)) |
| `switch/gow/src/gow_nx_busy.cpp` | genérico | `GOW_NX_BUSY=1`: a cada 5 s, o tempo real de CPU de cada thread (`nx_threads::busyLine`), sem contar espera por núcleo |
| `switch/gow/src/mpeg_delogo.cpp` | do jogo (o método é genérico para vídeos MPEG-2 com libmpeg2) | apaga o logo queimado nos vídeos da ISO legendada |
| `switch/gow/src/gow_nx_profile.cpp` | genérico | perfil por amostragem de todas as threads (`GOW_NX_PROFILE=1`) e armadilha para quadros atrasados (`GOW_NX_HITCH=1`) |
| `switch/gow/src/gow_nx_io.cpp` | genérico (dados no romfs) | leitura antecipada do romfs numa thread própria, e tempo de cada leitura ([09](09-desempenho.md#o-cartão-sd-que-às-vezes-demora-200-ms)) |
| `switch/gow/tools/` | do jogo | `make_nsp.sh`, `redeploy.sh`, `try_env.sh`, `to_ship.sh`, `ab_ship.sh` (A/B de configurações), `ab_build.sh` (A/B de executáveis: o do NSP contra uma substituição de exefs), `pgo_train.sh`, `log_listen.py`, `profile_report.py` |
| `switch/gow2/` | do jogo (God of War II) | cópia de `switch/gow` sem os arquivos com endereços do 1; `src/frame_cap.cpp` tem os do 2 |
| `switch/gow2/games/gow2/pc-patches/` | do jogo | `zzzz-gow2-runtime` (consertos do boot), `-stacks` (pilhas de interrupção fora da memória do jogo; **vale conferir em todo jogo do PS2Recomp**), `-warp` (salto de fase para testes) |
| `switch/gow2/patches/gs-texture-park-live-scale.patch`, `src/dynamic_scale.cpp` | do jogo (o método é genérico para backends GL do PS2Recomp) | texturas guardadas pelo hash do conteúdo quando o endereço é reusado; troca da escala interna com o jogo rodando, escolhida pelo fps e pelo atraso da GPU |
| `switch/gow2/patches/gs-stage-spill.patch` | do jogo | fila do GS cheia: segundo anel de 8 MB reservado na partida; **nunca `malloc` nesse caminho** (a trava do newlib derrubou o jogo para 9–12 fps) |
| `switch/gow2/tools/vu1_bench/` | genérico para o VU1 do PS2Recomp | bancada no PC: tempo e digest por tarefa gravada, para provar ganho e igualdade antes de um build |
| `switch/gow2/tools/vu1_split/` | genérico para o VU1 do PS2Recomp | teste de dependência entre tarefas seguidas do VU1 (o que uma deixa para a outra), antes de dividir o VU1 em núcleos |
| `switch/gow2/tools/gow2_toc.py`, `gow2_hero_fix.py` | do jogo | corrigem o disco extraído da "Infernal edition": vídeos widescreen repetidos e textura da cabeça do Kratos |
| `switch/ghostrider/` | do jogo (Ghost Rider) | cópia de `switch/gow2` sem os endereços do God of War; `patches/zz-gr-pipelined.patch` (o EE não espera a fila do GS) serve a outros jogos de RenderWare |
| `switch/ghostrider/src/nx_bo.cpp` | genérico (nouveau) | guarda as memórias da GPU que o Mesa solta e as devolve a quem pede igual; a versão de `switch/mc3/src/nx_bo.c` cobre só as de envio |
| `switch/ghostrider/src/gl_lock.cpp` | genérico (runtime do God of War) | trava das chamadas GL com caminho atômico; substitui a de `switch/gow` e `switch/gow2` sem mudança |
| `switch/ghostrider/patches/zzz-gr-texture-cost.patch` | genérico (runtime do God of War) | texturas e paletas por conteúdo, e a junção de base e brilho das malhas do RenderWare |
| `switch/ghostrider/patches/zzzzzz-gr-ee-overhead.patch`, `zzzzzz-gr-gs-queue.patch` | genérico (PS2Recomp) | despachante do EE sem travas quando não há nada pendente; fila do GS com uma trava por pacote |
| `switch/ghostrider/patches/zzzzzz-gr-stage-wake.patch` | genérico (PS2Recomp) | a fila do GS só acorda quem dorme; buffers de DMA guardados; `FINISH` contado na montagem da lista; fim de programa da VU0 sem fila de flags; gravador de saltos `GOW_VU1_EDGES` |
| `switch/ghostrider/tools/vu1_regions.py` | genérico (PS2Recomp) | a versão de `switch/gow2` mais o atraso do `Q` e a junção de pedaços de microcódigo que estão no mesmo laço |
| `switch/ghostrider/tools/vu1_programs.py` | genérico (PS2) | extrai do executável todos os microprogramas da VU0 e da VU1 |
| `switch/ghostrider/tools/zone_tour.sh`, `pgo_train.sh` | método genérico | abrem uma lista de fases, com fps, fotos, log e perfil; o segundo treina o PGO em todas elas. Dependem de `GR_START` |
| `switch/ghostrider/tools/fix_funcmap.py` | genérico (PS2Recomp) | nada: junta `switch` cortado no mapa de funções e corrige início uma instrução tarde. **Rode em todo mapa novo** |
| `switch/ghostrider/tools/eedis.py`, `irx_*.py` | genérico (PS2) | nada: desmontam o executável do EE e os IRX, com imports pelo nome e busca de quem chama |
| `switch/ghostrider/tools/pc_build.sh`, `pc_run.sh`, `pc_patch.sh`, `sheet.py` | genérico (pipeline do gow-native-pc) | os nomes das pastas do jogo |
| `switch/ghostrider/games/ghostrider/pc-patches/` | por recompilador | `-sifcmd` (comandos SIF do EE para o IOP), `-spu2irq` (interrupção e anéis de captura do SPU2, fila do `RTFSSIOP`), `-path3` (PATH3 mascarado): valem para outros jogos de RenderWare no PS2 |

## Jogos de Xbox (`switch/mc3/`)

| Arquivo | Classificação | O que faz | O que adaptar |
|---|---|---|---|
| `tools/lift.py` | por recompilador (xboxrecomp) | extrai o disco, confere a edição e gera o C | caminhos de `config/`, seções MMIO e o que muda entre edições |
| `tools/build.sh` | do jogo | a chamada de CMake do upstream, sem Docker, e os patches numa cópia em `build/mc3/patched` | opções `MC3_*` |
| `cmake/extra.cmake` | genérico (técnica) | põe fontes nossas e troca um arquivo do upstream pela cópia com patch, sem editar o submódulo | nomes dos alvos |
| `src/nx_gl.c` | genérico para OpenGL no Switch | driver do Mesa numa thread própria com fila sem mutex, texturas enviadas por ela, prioridade da thread do jogo, amostrador | conferir os deslocamentos se o `switch-mesa` mudar |
| `src/nx_nsp.c`, `tools/make_nsp.sh`, `nsp/mc3.json` | genérico / do jogo | process handle num título instalado; NSP só com o programa | ID, nome e ícone |
| `src/nx_bo.c` | genérico para OpenGL no Switch | depósito de buffers de envio do nouveau | conferir o `0x50` do contador se a `libdrm_nouveau` mudar |
| `patches/renderer-queue.patch`, `patches/flip-stall.patch` | por recompilador (xboxrecomp) | fila do renderer sem mutex, checagem de textura em quartos, CRC32; espera curta por quadro perdido | nada em outro jogo do xboxrecomp na mesma versão |
| `src/nx_lifted.h`, `src/hot_functions.h`, `tools/hot_functions.py` | por recompilador / do jogo | ponteiro de thread lido no lugar; funções quentes juntas | gerar `hot_functions.h` com amostras do jogo |
| `patches/guest-lock.patch`, `src/nx_gil.c` | por recompilador (xboxrecomp) | lock do guest que acorda só o próximo da fila | nada em outro jogo do xboxrecomp na mesma versão |
| `tools/glprof.py` | genérico | dá nome às amostras e mostra a cadeia de quem chamou | nada |

## Jogos em JavaScript (`switch/rpgmv/`)

Carregador de RPG Maker MV sobre o nx.js. Genérico para MV feito para NW.js; o que é do jogo fica em `build/<jogo>/game.js`.

| Módulo | Para quê |
|---|---|
| `src/node.js` | `fs`, `path`, `zlib`, `crypto`; pasta do jogo sem diferença de maiúsculas; save por arquivo temporário |
| `src/browser.js` | DOM mínimo, `fetch`/XHR locais, WebGL 1 sobre WebGL 2, áudio e controle |
| `src/tune.js` | funções do motor trocadas em memória por desempenho |
| `src/clocks.js` | CPU a 1785 MHz e GPU a 768 MHz, reconferidas a cada 5 s |
| `src/probe.js` | custo por função e por desenho na GPU, só com `diag.on` |
| `tools/build.mjs`, `tools/push.py` | montagem do pacote; envio de uma pasta por USB |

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

## Bibliotecas de Android (`switch/bully/`)

Para um jogo com versão de Android arm64: um carregador (*so-loader*) executa a biblioteca original no lugar de recompilar.

| Arquivo | O que faz | Serve para |
|---|---|---|
| `src/nsp.c` | num título instalado: process handle, pasta de trabalho no cartão, leitura do romfs antes do cartão | qualquer so-loader que vá virar NSP |
| `src/perf.c` | mantém CPU, GPU e memória no clock pedido; registro de fps guardado na memória | genérico |
| `src/movie_patch.c` | vídeo H.264 e AAC pelo FFmpeg, desenhado por cima do quadro do jogo (GLES2) e com som por OpenAL; do bully-nx2 | quase genérico: só os ganchos `OS_Movie*` são do Bully |
| `tools/layers.py` | extrai bibliotecas prontas de camadas de uma imagem Docker, sem Docker | genérico |
| `tools/make_packs.py`, `tools/cmp.py` | pacotes de dados do Bully a partir dos OBBs | Bully |
| `bully-nx.patch` | mudanças no bully-NX 0.0.3 (toque, limite de fps, ganchos dos dois acima) | Bully |
