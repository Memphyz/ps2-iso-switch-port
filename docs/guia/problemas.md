# Problemas: índice por sintoma

Procure aqui o que você está vendo: a mensagem, o código de erro ou o comportamento. Cada linha dá a causa, a correção e o link para a explicação completa. Para achar mais rápido, use `Ctrl+F` ou `grep -n "<termo>" docs/guia/problemas.md`. Se não achar, `grep -rn "<termo>" docs/` procura em todos os docs.

As linhas marcadas com **[GH]** aconteceram em um jogo só, mas o padrão costuma se repetir. Problemas do agente que controla o console estão em [12-agente.md](12-agente.md#problemas-e-sintomas).

**Áreas:** [ambiente e build](#ambiente-e-build) · [boot e runtime](#boot-e-runtime) · [saída e crash](#saída-e-crash) · [renderer e GPU](#renderer-e-gpu) · [áudio](#áudio) · [controles](#controles) · [desempenho](#desempenho) · [NSP e instalação](#nsp-e-instalação) · [console e testes](#console-e-testes)

## Ambiente e build

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| som distorcido ou picotado de vez em quando, nas cenas pesadas (God of War) | o jogo gera áudio em rajadas e o buffer de 100 ms esvazia (`GOW_AUDIO_STATS=1`: `missing` > 0) → buffer adaptativo (`audio_jitter.cpp`) | [GoW desempenho](../jogos/god-of-war/desempenho.md#áudio-estalos-nas-cenas-pesadas) |
| som some por segundos no meio do jogo, sem crash | prioridade maior para uma thread que gira (`NX_THREAD_PRIO`) segura o núcleo e a saída de áudio fica sem dados; no God of War, VU1 a 0x2B no núcleo do EE | não subir a prioridade de thread que faz espera ativa; conferir se o diagnóstico do áudio aparece em toda janela | [desempenho do GoW](../jogos/god-of-war/desempenho.md) |
| linha colorida (roxa, verde) de 1 px em volta da imagem do jogo | textura apresentada em *repeat* com filtro que lê vizinhos, e borda do quadro com lixo → `GL_CLAMP_TO_EDGE` e repetir a penúltima coluna e linha | [GoW renderer](../jogos/god-of-war/renderer.md) |
| A/B no console fechou o jogo de outra pessoa | o `to_ship.sh` abre o título sem conferir o que está aberto → os scripts de A/B param se outro título estiver aberto | [GoW renderer](../jogos/god-of-war/renderer.md) |
| instalador do devkitPro com `/S` sai com 0 e não instala nada | o modo silencioso não escolhe componentes → rode com a interface e marque **Switch Development** | [01](01-ambiente.md#instalar-o-devkitpro) |
| MSYS2 do winget sem os pacotes do devkitPro | repositórios não configurados → use o instalador oficial (`C:\devkitPro\msys2`) | [01](01-ambiente.md#instalar-o-devkitpro) |
| `CMake must be installed and launched from msys2` | CMake nativo do Windows com o `Switch.cmake` → CMake do bash do devkitPro | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| o cmake refaz o cache e baixa as dependências de novo | rodou do Git Bash, que tem outro `cmake` → sempre `C:/devkitPro/msys2/usr/bin/bash.exe -lc "..."` | [01](01-ambiente.md#shell) |
| `compiler_depend.make: *** multiple target patterns` | o make do MSYS lê o `C:` dos `.d` → `-G Ninja` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| PCH quebra: `cmake_pch.h` inclui `/c/...` | caminho MSYS para um GCC nativo → `-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| `UNITY_BUILD` grava `#include "/c/..."` e quebra | idem → `switch/cmake/unity.cmake` | [02](02-build.md#unity-build-próprio) |
| `find_package(Python3)` não acha o Python | cross build só procura no sysroot → `-DPython3_EXECUTABLE=C:/.../python.exe` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| `$ENV{USERPROFILE}` vira `C;/Users/...` | o CMake do MSYS2 estraga a variável → caminho num script com `cygpath -u` | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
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
| o PC fica sem memória no meio da compilação e o sistema encerra o build (e outros programas) | o Ninja abre um compilador por núcleo, e arquivo gerado grande pede de 1 a 1,3 GB cada → limite os jobs (`ninja -j 6` com 24 GB de RAM) e confira se não sobrou `cc1plus` | [01](01-ambiente.md#memória-e-jobs-do-ninja) |
| parei o build e ele continua rodando; depois `ninja: warning: premature end of file; recovering` e quase tudo é refeito | no Windows, encerrar o shell não encerra o `ninja` nem os `cc1plus`: dois ninjas na mesma pasta corrompem o `.ninja_deps` → encerre o `ninja.exe` e os `cc1plus.exe` pelo PID e confira que sobraram zero; para aproveitar os objetos prontos, `py switch/gow2/tools/finish_build.py <build> <alvo> --newer-than <header alterado>` | [build do GoW II](../jogos/god-of-war-2/build.md) |
| uma função escapa do `--wrap` | o wrap só pega chamadas entre objetos → `nm` (precisa ser `U` no chamador); prefira o argumento de `main` | [10](10-modulos.md#os---wrap-do-link) |
| `FileNotFoundError` ao gerar o código **[GH]** | `build_tools` antes de `ensure_venv` → use `switch/tools/generate.py` | [gh build](../jogos/gh-classic/build.md#gerar-o-c-do-jogo) |
| o recompilador sumiu do GitHub | dependência externa → guarde uma cópia do commit usado | [00](00-avaliacao.md#checklist) |
| IOP nativo: `use of undeclared label 'L…'` em `iopn_*.cpp` | dois saltos seguidos no IRX (dados no `.text`); o gerador pula para um rótulo que não existe → correção do `iopn_gen.py` no patch do GoW 2 | [god-of-war-2/build](../jogos/god-of-war-2/build.md) |

## Boot e runtime

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| arquivo do disco não abre no romfs, mas abre no PC (`failed to open IRX`) | o romfs diferencia maiúsculas → nome em minúsculas também no romfs; para testar rápido, LayeredFS em `atmosphere/contents/<id>/romfs/` | [god-of-war/nsp](../jogos/god-of-war/nsp.md) |
| log no SD não abre enquanto o app roda (`0x7db59`) | o app mantém o arquivo aberto → log por TCP (`GOW_LOG_HOST`) | [god-of-war/renderer](../jogos/god-of-war/renderer.md#diagnósticos-úteis) |
| só um NRO aparece no hbmenu | um NRO por pasta → pastas separadas | [06](06-runtime.md#1-hbmenu-mostra-um-nro-por-pasta) |
| `disc image "sdmc:/switch/x/sdmc:/switch/x/..."` (`sdmc:` em dobro) | `getcwd()` devolve `sdmc:/...` → `--wrap=getcwd` em `nx_posix.c` | [06](06-runtime.md#2-sdmc-duplicado-nos-caminhos) |
| `could not write .../input.ini` em loop | no FAT o `rename` não sobrescreve → `--wrap=rename` | [06](06-runtime.md#3-rename-não-sobrescreve-no-fat) |
| `[crash] signal 6` no boot; `uncaught St12system_error: Function not implemented` | `pthread_detach` dá ENOSYS → `--wrap=pthread_detach` | [06](06-runtime.md#5-stdthreaddetach-lança-system_error-enosys) |
| roda sem crash, `game: 0.0 fps`, nenhum draw, preso num construtor estático | GCC 16.1 + sse2neon perdem o `sxtw` → sombra `switch/shadow/ps2_runtime_macros.h` | [06](06-runtime.md#6-gcc-161--sse2neon-perdem-a-extensão-de-sinal-dos-registradores-o-grande) |
| NSP abre e fecha em menos de 1 s; log só com `[crash] std::terminate`; "could not open" | `absolute("romfs:/...")` vira relativo → wrap de `std::filesystem::absolute` (`nx_paths.cpp`) | [06](06-runtime.md#7-caminhos-com-dispositivo-viram-relativos-no-stdfilesystem) |
| a mensagem de erro some; `std::terminate` quando o `main` volta | `std::thread` ainda joinable → `join` no destrutor | [06](06-runtime.md#7-caminhos-com-dispositivo-viram-relativos-no-stdfilesystem) |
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
| o jogo para de vez, com imagem e som ligados; log com `[guest-branch:missing-target]`, alvo baixo (`0x51`) e `main thread dormant`; `guest_flip_hz=0.00` | o código do jogo chamou um método de um objeto já apagado (uso após liberar): o alvo é lixo, não uma função que faltou recompilar → desmontar a função de `source=`, achar a lista que ela percorre e tirar dela o registro morto com `--wrap` | [god-of-war/estabilidade](../jogos/god-of-war/estabilidade.md) |
| o jogo marca 30 fps, mas a tela parece a 20 quando um efeito (água, fumaça) cobre a imagem | a GPU está cheia: conte os quadros mostrados, não os do jogo → versões enxutas do shader | [07](07-renderer.md#shader-único-que-faz-tudo) |
| a tela anda a 1-2 Hz com o jogo a 20 ou mais, ao subir a escala | fila da GPU sem limite → limitar o atraso e mostrar o quadro mais novo já pronto | [renderer](../jogos/god-of-war/renderer.md#imagem-1x-fxaa-e-fsr-1-2026-12-14) |
| ponto roxo isolado na borda, com FXAA | o filtro lê fora do quadro, numa textura maior que ele → prender as amostras ao quadro | [renderer](../jogos/god-of-war/renderer.md#imagem-1x-fxaa-e-fsr-1-2026-12-14) |
| `guest_flip_hz=0.00` por minutos, com a tela a 60 Hz | o jogo está num vídeo, que não passa pela função do quadro → espere ou tire um `GOW_HOST_SHOT` antes de tratar como travamento | [god-of-war-2](../jogos/god-of-war-2/README.md) |
| PS2Recomp: uma parte do jogo para (cartão, carregamento) sem erro; a thread do EE fica com `status=5` e o `pc` no meio de uma função | o mapa de funções corta o `switch`: o primeiro `case` vira função e os outros caem em endereço sem função → `switch/ghostrider/tools/fix_funcmap.py` (288 cortes no Ghost Rider) | [ghost-rider/boot](../jogos/ghost-rider/boot.md#6-thread-encerrada-sem-aviso-switch-cortado-no-mapa) |
| PS2Recomp: chamada por ponteiro não acha a função, mas ela está no mapa 4 bytes depois | o mapa começa no `addiu $sp` e perde a instrução que o compilador pôs antes → o mesmo `fix_funcmap.py` | [ghost-rider/boot](../jogos/ghost-rider/boot.md#6-thread-encerrada-sem-aviso-switch-cortado-no-mapa) |
| o jogo chama `exit(1)` logo no início, vindo do `operator new` | `EndOfHeap` devolve o limite da área privada do runtime → override que devolve o fim da memória do jogo | [ghost-rider/boot](../jogos/ghost-rider/boot.md#1-o-jogo-se-fecha-sozinho-exit1) |
| EE parado à espera de resposta do IOP, sem RPC nenhuma no log | o driver usa comandos SIF (`sceSifSendCmd`), como o RenderWare Audio → `zzzz-gr-sifcmd.patch` entrega o comando ao IOP; `PS2X_TRACE_SIFCMD=1` mostra os dois sentidos | [ghost-rider/boot](../jogos/ghost-rider/boot.md#2-comandos-sif-sem-resposta) |
| driver de som do IOP parado num semáforo que ninguém sinaliza | o relógio dele é a interrupção de memória do SPU2 (`IRQA`), às vezes nos anéis de captura (`0x0000`–`0x27FF`) → `zzzz-gr-spu2irq.patch` | [ghost-rider/boot](../jogos/ghost-rider/boot.md#3-driver-de-som-parado-o-relógio-é-o-spu2) |
| carregamento dezenas de vezes mais lento, com `iop_ms` tomando o tempo todo | um módulo do IOP consulta uma fila sem dormir; cada RPC espera o IOP ficar ocioso e gasta o limite → trocar a consulta por uma nativa que dorme quando a fila está vazia | [ghost-rider/boot](../jogos/ghost-rider/boot.md#4-carregamento-100-vezes-mais-lento) |
| imagem parada, com o EE girando em `0x10003020` (`GIF_STAT`) dentro de uma interrupção | o jogo manda texturas com o PATH3 mascarado e espera a fila do GIF encher (FQC) → `zzzz-gr-path3.patch`, que também solta um pacote por janela do `MSKPATH3` | [ghost-rider/boot](../jogos/ghost-rider/boot.md#5-imagem-parada-na-caveira-path3-mascarado) |
| `[VU1 reserved lower] instruction=0xffffffXX` no log e parte do desenho some | não é instrução do jogo: `0xFFFFFFFn` é código interno do interpretador (`…F8` = etiqueta GIF recusada no `XGKICK`) → formato 3 tratado como IMAGE, `zzzz-gr-xgkick.patch` | [ghost-rider/boot](../jogos/ghost-rider/boot.md#7-lista-de-desenho-interrompida-etiqueta-gif-de-formato-3) |
| telas com tempo (créditos, avisos) nunca passam, mas o jogo desenha a 60 | o relógio usa a interrupção de estouro de um timer do EE e ela se perdeu dentro de `flushEeTimers` → `zzzz-gr-timer-overflow.patch`; comparar dois despejos de RAM mostra o contador parado | [ghost-rider/boot](../jogos/ghost-rider/boot.md#8-créditos-que-não-passam-relógio-de-milissegundos-parado) |
| driver de som para de responder depois de um tempo funcionando | uma função da `LIBSD` que lê registrador não tem versão nativa e devolve 0 (aqui a 12, `sceSdGetCoreAttr`) → torná-la nativa | [ghost-rider/boot](../jogos/ghost-rider/boot.md#9-start-trava-o-jogo-driver-de-som-sem-relógio) |
| PS2Recomp: som "estourado", com estalos a intervalos regulares (~512 amostras) | o driver usa rampas de volume do SPU2 (bit 15) e o motor de som salta ao máximo ou a zero → `zzzz-gr-volsweep.patch` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#o-som-estourado) |
| PS2Recomp: blocos de uma cor só no lugar de texturas | imagem do cache devolvida a um endereço novo com tamanho 0 (`GOW_GS_TEXPARK=0` confirma) → `zz-gr-texpark-size.patch` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#as-cinco-piscadas) |
| PS2Recomp: quadros incompletos na tela, com a contagem de desenhos certa | a troca é anunciada antes de o desenho sair da fila → marca na fila e pedido sob a mesma trava | [ghost-rider/switch](../jogos/ghost-rider/switch.md#as-cinco-piscadas) |
| PS2Recomp: HUD ou partes com transparência alternam com o quadro anterior | circuito 2 (`DISPFB2`) preso num buffer; `GOW_GS_HW_DISPLOG=1` mostra → `sceGsPutDispEnv` pela fila | [ghost-rider/switch](../jogos/ghost-rider/switch.md#as-cinco-piscadas) |
| PS2Recomp: a tela inteira treme 1 linha, pior nas telas paradas | deslocamento por campo entrelaçado → campo fixo no tratador de VBlank | [ghost-rider/switch](../jogos/ghost-rider/switch.md#as-cinco-piscadas) |
| PS2Recomp: EE parado a maior parte do tempo, poucos quadros com a VU1 e a GPU folgadas | leituras de `VIF1_STAT`/`GIF_STAT` esvaziam a fila do GS → `GOW_GS_PIPELINED` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#o-jogo-esperava-o-vídeo-a-cada-passo) |
| PS2Recomp: HUD ou paredes com a textura torta, e o erro muda com a câmera | o `Q` da VU1 é escrito sem o atraso de 7 ciclos do `DIV` → `delayed_q` em `vu1_regions.py` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#hud-e-paredes-distorcidos-conforme-a-câmera) |
| poucos quadros com `nouveau_bo_new`/`nvMapCreate` alto no perfil da thread de OpenGL | texturas criadas e destruídas o tempo todo → guardar as memórias (`switch/ghostrider/src/nx_bo.cpp`) e reduzir as criações (`zzz-gr-texture-cost.patch`) | [ghost-rider/switch](../jogos/ghost-rider/switch.md#as-lutas-a-17-a-23-quadros-o-perfil-contra-o-palpite) |
| PS2Recomp: EE parado em `waitGsWorkerIdle`, vindo de `write128` | escrita na FIFO da VIF1 (`0x10005000`) esvazia a fila → `GOW_GS_PIPELINED` com a parte 128 | [ghost-rider/switch](../jogos/ghost-rider/switch.md#as-lutas-a-17-a-23-quadros-o-perfil-contra-o-palpite) |
| PS2Recomp: filmes Bink pulados em silêncio, menu com fundo preto | `sceSifLoadModuleBuffer` recebe um endereço do IOP e o runtime o lia na memória do EE → `zzzzz-gr-module-buffer.patch` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#os-filmes-não-tocavam) |
| PS2Recomp: filme verde ou roxo com listras verticais | `PMFHL` usava só a metade baixa de HI/LO → `pc-patches/zzzz-gr-pmfhl.patch` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#os-filmes-não-tocavam) |
| `elf2nso`: `Failed to open input!` com o arquivo no lugar | ELF acima de 2 GB por causa da depuração → `aarch64-none-elf-strip -g` numa cópia | [ghost-rider/switch](../jogos/ghost-rider/switch.md#os-filmes-não-tocavam) |
| PS2Recomp: fases ou chefes novos a ~20 quadros, com a thread da VU1 a 99% no interpretador | microprogramas nunca capturados → extrair todos do executável com `vu1_programs.py` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#microprogramas-da-vu1-sem-código-nativo) |
| PS2Recomp: `long double` (`__multf3`, `__addtf3`) alto no perfil da thread do EE | VU0 interpretada → VU0 nativa (`zzzzz-gr-vu1-swaps.patch`) | [ghost-rider/switch](../jogos/ghost-rider/switch.md#a-vu0-também-era-interpretada) |
| PS2Recomp: uma correção no recompilador não muda nada no console | o código gerado é o antigo: a etapa `sync` só copia → `pc_build.sh recomp,sync`; compare as somas de `recomp/out` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#os-filmes-não-tocavam) |
| PS2Recomp: thread da VU1 no limite, com `chainFull`, `regionLeave` e `slotFor` altos no perfil | um laço passa por duas regiões e sai de uma para a outra a cada volta → `loops()` em `vu1_regions.py` e destinos de `JR` gravados com `GOW_VU1_EDGES` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#o-recortador-de-triângulos-saía-da-região-a-cada-triângulo) |
| PS2Recomp: hora ou data do jogo errada por várias horas | o relógio do PS2 está sempre na hora do Japão → `sceCdReadClock` em UTC+9 (`zzzzz-gr-rtc.patch`) | [ghost-rider/switch](../jogos/ghost-rider/switch.md#save) |
| PS2Recomp: o jogo fecha com *Alignment Fault* e PC = LR com um valor que parece lixo | é um par de instruções da VU copiado para a pilha além do limite: `nativeExtent` devolve 65 pares quando o 64º é um desvio → vetor de 130 palavras em `slotFor` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#travamento-na-primeira-fase-de-moto-2026-12-17) |
| PS2Recomp: som some durante os carregamentos, com o EE a 100% (`silent` alto) | o despachante do EE aloca e trava em toda volta, mesmo sem nada pendente → `zzzzzz-gr-ee-overhead.patch` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#três-limites-diferentes-2026-12-17) |
| PS2Recomp: mais de mil lotes por quadro, quase todos `BTP` em `[gs-breaks]` | o RenderWare alterna base e brilho a cada pedaço de malha → junção em `submitMesh` (`zzz-gr-texture-cost.patch`) | [ghost-rider/switch](../jogos/ghost-rider/switch.md#a-mesma-malha-duas-vezes-pedaço-por-pedaço) |
| treino do PGO: `sem '[pgo] dump done' no log` | gravar os contadores passa de 75 s quando já há contadores no cartão → `PGO_DUMP_TIME=200` | [09](09-desempenho.md#pgo-otimização-guiada-por-perfil) |
| `[audio-stats] missing` em 75% com o som normal | o amortecedor pede mais do que precisa → medir com `GOW_AUDIO_JITTER_DIAG=1` | [ghost-rider/switch](../jogos/ghost-rider/switch.md#o-som-estourado) |

## Saída e crash

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| `abort()` deixa só "signal 6" no log | → handler de `std::terminate` grava tipo e `what()` (`nx_backtrace.cpp`) | [06](06-runtime.md#ferramentas-de-diagnóstico-que-valem-para-qualquer-porte) |
| o program ID do crash report não é o do homebrew | é o do jogo usado no title takeover → normal | [04](04-console.md#onde-o-console-registra-erros) |
| código de erro do sistema sem o app abrir | → `strings -n 4` em `atmosphere/erpt_reports/<uuid>` | [04](04-console.md#onde-o-console-registra-erros) |
| transformar o PC de um crash em função | → `aarch64-none-elf-addr2line -f -C -e jogo.elf 0xOFFSET` | [receitas](receitas.md#diagnóstico) |

## Renderer e GPU

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| "O software foi fechado porque ocorreu um erro" sem crash report; erpt com `2520-0000` e `GpuErrorType` | GL de várias threads ao mesmo tempo no nouveau do switch-mesa → serializar as chamadas GL | [07](07-renderer.md#armadilhas-do-egl-e-do-nouveau-god-of-war-2026-12-11) |
| contextos "compartilhados" não veem os objetos um do outro: `glClientWaitSync` dá `GL_WAIT_FAILED`, a textura sai preta | o switch-mesa aceita o `share_context` mas não compartilha → passar o quadro pela RAM | [god-of-war/renderer](../jogos/god-of-war/renderer.md#apresentação-pela-ram) |
| `glTexSubImage2D`/`glReadPixels` param a thread (`nvc0_miptree_transfer_map` → `nouveau_bo_fence_wait`); PBO não ajuda | o nouveau mapeia pela CPU e espera a GPU → cópia por compute shader | [god-of-war/renderer](../jogos/god-of-war/renderer.md#leitura-do-quadro-e-envio-de-texturas-sem-esperar-a-gpu) |
| shader de GL roda muito devagar no NV120 | `%` e `/` inteiros viram rotina de divisão → máscara e deslocamento | [god-of-war/renderer](../jogos/god-of-war/renderer.md#shader-do-gs) |
| todo `eglCreateContext` de GL desktop recusado numa thread nova | `eglBindAPI` é por thread → chamá-lo na thread | [07](07-renderer.md#armadilhas-do-egl-e-do-nouveau-god-of-war-2026-12-11) |
| `eglChooseConfig` com 0 configs e erro 0x3000 | não há pbuffer → contexto sem superfície | [07](07-renderer.md#armadilhas-do-egl-e-do-nouveau-god-of-war-2026-12-11) |
| imagem 100% preta, nenhum erro no `libdeko3dd` | `gl_ClipDistance` descarta tudo no deko3d (causa em aberto) → `dksh.cmake` tira o corte | [07](07-renderer.md#armadilhas) |
| todo quadro de cabeça para baixo (não espelhado) | Y de recorte oposto ao Vulkan → negar `gl_Position.y`, ou `DkSwizzle_NegativeY` | [07](07-renderer.md#armadilhas) |
| o `uam` rejeita `push_constant` ou descriptor sets | → `layout(std140, binding = 0) uniform`, `binding = S*8+B` | [07](07-renderer.md#shaders) |
| bindings colidem ao tirar `set =` | sets diferentes usam os mesmos números → achatar em `S*8 + B` | [07](07-renderer.md#armadilhas) |
| `gl_VertexIndex`/`gl_InstanceIndex` não declarados | → `gl_VertexID`/`gl_InstanceID` | [07](07-renderer.md#shaders) |
| shader lê lixo; só o `libdeko3dd` avisa | uniform buffer fora do múltiplo de 256 → arredondar | [07](07-renderer.md#armadilhas) |
| shader não roda | precisa de `DkMemBlockFlags_Code` | [07](07-renderer.md#armadilhas) |
| o deko3d não consegue a janela | o vídeo do SDL pega a `NWindow` → só `SDL_INIT_EVENTS` | [07](07-renderer.md#armadilhas) |
| `[gpu] command buffer grew` | faltou memória de comandos → informativo, cresce sozinho | [07](07-renderer.md#sincronização-e-memória) |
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
| jogo RPG Maker MV mudo, sem erro no log | decodificador Vorbis em WASM que não roda, ou que grava por cima do substituto → decodificador nativo num objeto congelado | [Coffin](../jogos/coffin/README.md) |
| o som para de vez depois de alguns segundos | thread de áudio do SDL na mesma prioridade do jogo → núcleo 2, prioridade 0x28 (`nx_trace.cpp`) | [04](04-console.md#áudio-a-thread-do-dispositivo-pode-morrer-de-fome) |
| `[audio] device restarted` no log | `audrenWaitFrame` preso → a voz é reiniciada sozinha (informativo) | [04](04-console.md#áudio-a-thread-do-dispositivo-pode-morrer-de-fome) |
| áudio reinicia logo depois dos dumps do profiler | dump na prioridade de amostragem → dump em prioridade baixa | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |

## Controles

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| o jogo não reage a nenhum botão; os 8 npads parecem um só | mesmo GUID e path `NULL` no SDL3 → `--wrap=SDL_GetJoystickPath` (`nx_joystick.c`) | [04](04-console.md#controles-sdl3-no-switch) |
| A e B (X e Y) trocados | o `SOUTH` do SDL é o B do Switch → `SDL_AddGamepadMapping` | [04](04-console.md#controles-sdl3-no-switch) |
| ataques e gatilhos em botões trocados no God of War, com o mapeamento do SDL certo | o runtime liga por padrão um layout de Devil May Cry 5 → `TOBIICHI_DMC5_CONTROLS=0`. Confira os botões até dentro do jogo, não só o mapeamento do SDL | [GoW](../jogos/god-of-war/README.md) |
| ninguém comanda o jogo depois que o controle virtual do `nxagent` sai | a partida foi começada por ele, que era o jogador 2 → reabrir o jogo e usar `detach` | [Midnight Club 3](../jogos/midnight-club-3/README.md#controles-do-ps2) |
| personagem mais lento na diagonal | stick redondo → `circle_to_square` | [04](04-console.md#controles-sdl3-no-switch) |
| até 35 ms na thread principal lendo `GHClassic.controllers` **[GH]** | `stat` a cada 0,5 s → wrap de `ownsControllers` | [gh boot](../jogos/gh-classic/boot.md#controles) |

## Desempenho

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| jogo com PixiJS cai para 30 fps depois de algumas trocas de cena | cadeia de `if` por textura no shader em lote → `SPRITE_MAX_TEXTURES = 1` | [Coffin](../jogos/coffin/README.md) |
| quedas a 9–12 fps só quando a fila do GS enche (God of War II) | `malloc`/`free` do newlib num caminho quente entre duas threads: a trava global do heap fez a VU1 e o estágio do GS esperarem um pelo outro → memória reservada na partida, nunca `malloc` por pacote | [GoW II desempenho](../jogos/god-of-war-2/desempenho.md) |
| gravação de tarefas da VU1 dá 0 dependências e uma imagem só | gravou o vídeo ou o carregamento (`GOW_VU1_TASK_DELAY` curto) → confira as imagens e o tamanho dos pacotes, grave mais tarde | [GoW II desempenho](../jogos/god-of-war-2/desempenho.md#a-vu1-pode-ser-dividida-em-dois-núcleos-2026-12-14) |
| o perfil aponta a anotação de flags e tempo da VU1, mas tirá-la não acelera | a amostra cai na instrução que espera a memória, e essas linhas ficam ao lado das contas que realmente demoram → meça na bancada antes de mexer | [GoW II desempenho](../jogos/god-of-war-2/desempenho.md#última-rodada-na-vu1-o-enxugamento-das-regiões-não-ganha-2026-12-14) |
| uma thread trava outra de mesma prioridade; spin lock eterno | o Horizon não fatia o tempo → `Mutex` da libnx, núcleos com máscara `0x6` | [09](09-desempenho.md#regras-do-horizon-que-mudam-tudo) |
| `_free_r` alto no perfil | um `std::vector` que cresce do zero a cada chamada: o newlib percorre uma lista para devolver cada bloco acima de 2 KB → reaproveitar o vetor ou guardar o resultado; ache quem chama somando as amostras que passam por cada função | [GoW desempenho](../jogos/god-of-war/desempenho.md#troca-de-canais-refeita-a-cada-quadro-2026-12-13) |
| fps cai devagar com o jogo parado na mesma cena (30 → 14 em ~25 min), thread principal cada vez mais ocupada, `nvc0_bufctx_fence` e `pushbuf_validate` crescendo no perfil | o nouveau do switch-mesa soma a mesma imagem de compute à lista de recursos a cada troca entre contextos GL e só limpa a lista quando a associação muda → alternar o acesso (`GL_WRITE_ONLY`/`GL_READ_WRITE`) no `glBindImageTexture` a cada envio | [09](09-desempenho.md#queda-lenta-com-o-tempo-lista-de-recursos-do-nouveau) |
| numa abertura do jogo tudo roda ~1,9 vez mais lento até fechar, e na seguinte volta ao normal; o log mostra o clock máximo concedido | o sistema encerra o modo acelerado de carregamento depois do pedido de clock e devolve a CPU a 1020 MHz; o `config/sys-clk/log.txt` mostra a troca → conferir o clock a cada segundo e pedir de novo | [09](09-desempenho.md#o-clock-pedido-uma-vez-só-pode-se-perder-2026-12-14) |
| fotos tiradas pelo próprio jogo (`GOW_PAD_CAPTURAS`) saem pretas no Switch | com a apresentação por RAM, o quadro não está onde a captura lê → fotografe a tela com `nxagent shot`; com `GOW_ASYNC_PRESENT=0` cada captura segura o jogo ~7 s no quadro escolhido | [GoW](../jogos/god-of-war/desempenho.md#conferir-um-efeito-quadro-a-quadro-pc-e-switch-2026-12-13) |
| o fps fica preso num valor estranho (22,4) que nenhuma otimização muda; jogo em câmera lenta | o relógio do guest anda mais devagar que o real, e a trava de fps conta nele → alcançar o relógio real a cada quadro | [09](09-desempenho.md#o-relógio-do-guest) |
| uma fase roda muito pior que as outras; `stepInterpreted` / `execUpper` / `normalizeFmacResult` no perfil **[GoW]** | microprogramas de VU1 sem código nativo (só a primeira fase foi gravada) → capturar todas as zonas no PC com `GOW_WARP` e gerar de novo | [gow desempenho](../jogos/god-of-war/desempenho.md#microprogramas-sem-código-nativo-2026-12-13-tarde) |
| retornar cedo de um `--wrap` pula a espera ou a função | `dispatchGuestBranch` trata retorno com `ctx->pc` na entrada como função terminada → `delayCurrent(1)` | [ficha](../jogos/god-of-war/desempenho.md#o-relógio-do-jogo-atrasado-2026-12-13-tarde) |
| muita conta em `__extendsftf2`, `__multf3`, `__subtf3` | `long double` no AArch64 são 128 bits por software → converter só no caminho raro | [10](10-modulos.md) |
| fixar threads por núcleo piorou | → núcleo preferido com máscara permissiva | [09](09-desempenho.md#regras-do-horizon-que-mudam-tudo) |
| E/S na thread do jogo em quase todo quadro lento | leitura do disco setor a setor → `nx_disc_cache.cpp` | [09](09-desempenho.md#cache-de-disco) |
| `_malloc_r`/`_free_r` com 12% da thread | dlmalloc com trava global → `nx_malloc.cpp` | [09](09-desempenho.md#alocador) |
| travadas de 50 a 90 ms a cada 10 s | `fflush` do log no SD → log em buffer gravado por uma thread | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| chamadas de serviço a cada quadro | `stat` de arquivo de configuração → thread observadora | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| picos a cada 5 s | capturas de diagnóstico → só com arquivo-gatilho | [09](09-desempenho.md#fontes-de-travadinha-encontradas-e-as-correções-genéricas) |
| um quadro de 100 a 240 ms a cada ~15 s, com fps médio quase perfeito | uma leitura lenta do SD na thread do jogo → leitura antecipada; confirme com `GOW_NX_HITCH=1` | [09](09-desempenho.md#o-cartão-sd-que-às-vezes-demora-200-ms) |
| o sistema de arquivos parado por 5 a 20 s | arquivo gravado em pedaços pequenos → um único `fwrite` | [09](09-desempenho.md#regras-do-horizon-que-mudam-tudo) |
| `[diag] cpu 1020 gpu 768` depois do HOME | o sistema repõe os clocks → `nx_keep_clocks` | [09](09-desempenho.md#clocks-reaplicados) |
| GPU volta a 307 MHz em segundos | o perfil `apm` é reaplicado → `apmSetPerformanceConfiguration(..., 0x92220008)` | [09](09-desempenho.md#clocks-reaplicados) |
| GPU a 76,8 MHz | `ApmCpuBoostMode_FastLoad` → não usar no jogo | [09](09-desempenho.md#clocks-reaplicados) |
| geração de quadros pausa à toa | o vsync contado como GPU → subtrair `dkQueueWaitFence` | [09](09-desempenho.md#instrumentação-uma-rodada-só) |
| abaixo de 31 fps oscilando | → intervalo de swap 2 | [09](09-desempenho.md#ritmo-de-quadros) |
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
| todas as threads de um pipeline abaixo de 70% de uso, taxa baixa | uma etapa limita e as outras esperam fila → agrupar as esperas por chamador e atacar a etapa que nunca espera | [09](09-desempenho.md#pipeline-de-threads-com-filas-god-of-war-2026-12-12) |
| fila mais funda e a tela mais lenta, ou o latch do quadro em centenas de ms | chamada síncrona espera a fila toda → pôr a chamada na fila, com callback | [09](09-desempenho.md#pipeline-de-threads-com-filas-god-of-war-2026-12-12) |
| o mesmo ajuste dá taxas muito diferentes em duas partidas | a cena varia → médias de rodadas alternadas | [09](09-desempenho.md#pipeline-de-threads-com-filas-god-of-war-2026-12-12) |
| núcleo do host a 100% com raylib | `WaitTime` é spin no Switch → sem limitador, vsync ritma | [09](09-desempenho.md#pipeline-de-threads-com-filas-god-of-war-2026-12-12) |
| `NX_THREAD_CORES` põe a thread errada no núcleo | thread do porte criada por `pthread` mudou a ordem → `side_thread.h` (libnx direto) | [09](09-desempenho.md#pipeline-de-threads-com-filas-god-of-war-2026-12-12) |
| o jogo de teste fecha sozinho aos ~15 s | watchdog do cenário (8 s sem consulta à UI) → `GHC_BENCH` | [09](09-desempenho.md#banco-de-testes-com-cenário) |
| crash `exception 0x101` em endereço estranho logo depois de o Mesa criar uma thread (glthread) | o newlib devolve `thrd_success` = 4 e o Mesa espera 0: ele libera a fila em uso → `--wrap=thrd_create` | [09](09-desempenho.md#o-driver-do-mesa-numa-thread-própria-midnight-club-3-2026-12-16) |
| travada de 0,5 a 0,9 s quando entram muitas texturas, no switch-mesa | o nouveau cria e apaga um buffer por nível de textura → depósito de buffers (`nx_bo.c`) | [09](09-desempenho.md#travada-ao-enviar-texturas-no-nouveau) |
| jogo para no carregamento depois de trocar a `util_queue` do Mesa; a thread do driver fica em `cnd_wait` | trabalho submetido com `job` nulo é pulado → passe um ponteiro qualquer | [09](09-desempenho.md#a-fila-da-glthread-do-mesa-201-midnight-club-3-2026-12-16) |
| `[PB] FLIP_STALL: no flip retired in 250 ms` e uma travada de 0,28 s sem textura nem shader (xboxrecomp) | um aviso de quadro terminado se perde → `flip-stall.patch` espera 75 ms | [ficha](../jogos/midnight-club-3/README.md#segunda-build-de-desempenho-2026-12-16) |
| `svcArbitrateLock` alto no perfil da thread do jogo, num runtime com lock global | cada troca do lock acorda todas as threads → acordar só o próximo | [09](09-desempenho.md#lock-global-do-guest-acordar-só-o-próximo-xboxrecomp-2026-12-16) |
| otimização sem efeito no fps, numa cena que já está no teto | prender a CPU em 1020 MHz e comparar a mesma cena parada | [09](09-desempenho.md#comparar-numa-cena-que-já-bate-no-teto) |

## NSP e instalação

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| reinstalar o NSP ocupa mais 8 GB a cada vez | o `hacbrewpack` gera sempre a versão 0, e o instalador do nxagent antigo não apagava a versão igual → `uninstall` antes, ou sysmodule com o `install.c` corrigido; os órfãos que já existem saem pela limpeza do DBI | [12-agente](12-agente.md) |
| `make_nsp.sh` para em `cygpath: can't convert empty path` | rodou pelo bash do devkitPro, sem `USERPROFILE` → rode pelo Git Bash | [GoW II build](../jogos/god-of-war-2/build.md#build-de-entrega-com-pgo) |
| `cp: ... are the same file` ao gerar o NSP; instala e roda o build antigo | pasta do Windows sem distinção de maiúsculas e `fsutil` recusado (sai com 0) → `queryCaseSensitiveInfo` e montar em `%LOCALAPPDATA%`; conferir a data do NSP | [god-of-war/nsp](../jogos/god-of-war/nsp.md#maiúsculas-no-romfs) |
| erro **2009-0082** ao abrir, sem log | `system_resource_size` fora do múltiplo de 2 MB → 0x2000000 | [08](08-nsp.md#npdm-o-que-um-aplicativo-precisa) |
| erro **2009-0011** ("Não foi possível iniciar o software") só nos NSPs nossos, depois de pôr um kip de overclock | o kip troca o loader, e o patch de assinatura não casa com ele → `sign_hoc_kip.py` | [09](09-desempenho.md#overclock-seguro-no-mariko-horizon-oc-2026-12-13) |
| 2168-0002 (Data Abort, endereço 0) numa instrução `mrs xN, cntvct_el0` | `__rdtsc` da sse2neon lê o contador virtual, que o Horizon não libera para processos | ler `cntpct_el0` (como o `armGetSystemTick` da libnx). No God of War só os diagnósticos usam `__rdtsc` (`GOW_GS_COST`, `GOW_VU1_COST`): não ligar no console até os headers de `switch/gow/compat` serem corrigidos |
| NPDM com ID zero | `title_id*` é ignorado → `program_id`, `program_id_range_min/_max` | [08](08-nsp.md#npdm-o-que-um-aplicativo-precisa) |
| o DBI mostra "fake signature" | o hacBrewPack assina com chave própria → esperado | [08](08-nsp.md#chaves-e-assinatura) |
| o DBI recusa ou o título não abre | sigpatches ausentes ou velhos → atualizar | [08](08-nsp.md#chaves-e-assinatura) |
| NSP acima de 4 GB não vai pelo cartão | FAT32 → MTP do DBI, ou `install` do agente (em fluxo) | [04](04-console.md#instalar-um-nsp) |
| o alvo NSP falha com mensagem em português | falta o ELF, as chaves ou o hacBrewPack → siga a mensagem | [08](08-nsp.md#hacbrewpack) |
| disco cheio de temporários do hacBrewPack | → `ninja -j1` | [08](08-nsp.md#nsp-completo-o-disco-dentro-do-pacote) |
| saves não gravam no NSP | romfs é só leitura → pasta de dados no SD por argumento de `main` | [08](08-nsp.md#nsp-completo-o-disco-dentro-do-pacote) |
| NSP de um so-loader (ou JIT) reclama que falta o process handle | quem o entrega a um NRO é o hbloader → `svcGetInfo(&h, 65001, INVALID_HANDLE, 0)`, do Atmosphère | [Bully](../jogos/bully/README.md#o-que-foi-preciso) |
| um engasgo de 150 a 200 ms em intervalos exatos | o próprio log de diagnóstico gravando no cartão → juntar na memória e gravar raramente | [Bully](../jogos/bully/README.md#desempenho) |
| so-loader: crash longe da causa, um texto do jogo vazio ou cortado no heap | bloco de controle do emutls lido com `size` e `align` de 32 bits; são `size_t` (32 bytes ao todo) → conferir a estrutura com `_Static_assert` | [Bully](../jogos/bully/README.md#o-que-foi-preciso) |
| corrupção de heap sem saber quem escreve | deixar a página do dado só para leitura com `svcSetMemoryPermission`: o relatório de crash aponta quem escreve nela. Pode pegar uma escrita legítima na mesma página, então confirme lendo o código | [Bully](../jogos/bully/README.md#o-que-foi-preciso) |
| efeito gráfico de jogo de Android some no Mesa, com erro GL `0x502` | `glDrawBuffers(1, {COLOR_ATTACHMENT1})` é proibido no OpenGL ES; os drivers de celular toleram → um framebuffer com essa textura no ponto 0. Para achar: registrar um quadro inteiro (alvo, programa, estado e `glGetError` a cada desenho) | [Bully](../jogos/bully/README.md#sombras) |
| o FFmpeg não abre `romfs:/...` nem `sdmc:/...` | toma o prefixo por protocolo → `file:romfs:/...` | [Bully](../jogos/bully/README.md#o-que-foi-preciso) |
| ícone padrão da libnx | sem `tools/art/` → `sh switch/tools/get_icons.sh` | [08](08-nsp.md#ícones) |
| um launcher que encadeia NROs não abre nada no NSP | sem hbloader, `envHasNextLoad()` é falso → um título por jogo | [08](08-nsp.md#dois-formatos-para-quem-clona) |
| `install` do agente: `0xe401`, SHA-256, NCZ | veja a tabela do agente | [12](12-agente.md#problemas-e-sintomas) |
| o jogo abre e joga, mas não salva; ou a pasta de saves fica vazia depois do "salvo" | o caminho do save deriva da pasta do executável ou do ELF, que no NSP é o romfs (só leitura) → apontar para o SD; **salvar, fechar, abrir e carregar faz parte da aceitação de todo porte** | [God of War](../jogos/god-of-war/nsp.md#onde-o-jogo-lê-e-grava) |
| "Launcher backup failed" depois de salvar | cópia de segurança do lançador do PC, que não existe no Switch → `save-backup-notice.patch` | [God of War](../jogos/god-of-war/nsp.md#onde-o-jogo-lê-e-grava) |

## Console e testes

| Sintoma | Causa → correção | Detalhe |
|---|---|---|
| o teste automático abriu outro jogo | o NRO caiu e os botões foram para a tela inicial → conferir `nxagent.py app` antes de cada `press` | [Coffin](../jogos/coffin/README.md) |
| homebrew com ~442 MB de memória | abriu pelo Álbum → title takeover (segurar R num jogo), ou `run` do agente | [04](04-console.md#rodar-um-nro) |
| `curl -C -` diz que enviou, mas nada muda | o arquivo remoto é maior → enviar sem `-C -` | [04](04-console.md#transferir-arquivos-ftp-do-dbi) |
| a porta 1234 não manda banner | é a instalação pela rede do DBI, não FTP | [04](04-console.md#transferir-arquivos-ftp-do-dbi) |
| o jogo pula para um endereço sem sentido depois de carregar uma fase grande | memória do runtime (pilhas de interrupção, pools) dentro da memória do jogo → compare o fim do heap do jogo com a linha `[stack]` do log | [GoW 2](../jogos/god-of-war-2/README.md#pilhas-de-interrupção-dentro-da-memória-do-jogo) |
| um patch do Switch fecha no PC com `0xC0000094` | divisão por zero: o ARM devolve 0 sem avisar, o x86 para. Rode os patches do Switch também no PC para achar essas | [GoW 2](../jogos/god-of-war-2/build.md#divisão-por-zero-que-só-o-pc-mostra) |
| `nxlink.exe` trava | o sphaira não responde à descoberta UDP → `run` do agente | [12](12-agente.md#problemas-e-sintomas) |
| `/switch/...` vira `C:/Program Files/Git/switch/...` | Git Bash → `MSYS_NO_PATHCONV=1` | [12](12-agente.md#antes-de-usar) |
| o agente recusa o login, não responde ou o console congelou | veja a tabela do agente | [12](12-agente.md#problemas-e-sintomas) |
| `write ... failed (card full?)` com espaço sobrando | arquivo acima de 4 GB no FAT32 → substituição de exefs sobre o NSP instalado | [09](09-desempenho.md#banco-de-testes-com-cenário) |
| um NRO não monta o romfs de outro título (`0xcbf39a02`, `2002-6000`) | sem permissão → substituição de exefs | [09](09-desempenho.md#banco-de-testes-com-cenário) |
| segurar R no título não abre o hbmenu | o takeover do Atmosphère só vale para IDs `0100…` → NSP com ID de aplicativo | [08](08-nsp.md) |
| a macro abriu o jogo errado | a ordem da tela inicial não é a lista de aplicativos → `launch --title` confere e fecha o errado | [12](12-agente.md#problemas-e-sintomas) |
| a macro abriu as Configurações | depois de um boot o cursor fica nos botões de cima → `home_first_tile` confere na captura | [12](12-agente.md#problemas-e-sintomas) |
