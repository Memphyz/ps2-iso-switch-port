# 09 - Desempenho e travadinhas

O que se aprendeu fazendo um recomp rodar liso no Switch. As regras e ferramentas valem para qualquer jogo. Os números de cada jogo ficam na ficha dele, por exemplo [GH Classic](../jogos/gh-classic/desempenho.md).

## Regras do Horizon que mudam tudo

- **Sem fatiamento de tempo entre threads de mesma prioridade.** Só a prioridade 0x3B, nos núcleos 0 a 2, é preemptiva. Uma thread em espera ativa segura para sempre outra de mesma prioridade no mesmo núcleo. Consequências:
  - **nada de spin lock;** use o `Mutex` da libnx;
  - **threads de tempo real** (áudio, vídeo, streaming) ganham núcleo e prioridade próprios ([04-console.md](04-console.md));
  - a **thread principal** fica sozinha no núcleo 0, e as outras usam a máscara `0x6` (núcleos 1 e 2).
- **Fixar uma thread por núcleo pode ser pior.** Duas threads pesadas que caem no mesmo núcleo dobram o tempo. Deixe cada uma preferir um núcleo, com uma máscara que permita os outros, e meça.
- **Notificar só quando há quem espere.** No Horizon, `notify_one`/`notify_all` é uma syscall mesmo sem ninguém esperando. Primitivas emuladas (mutex, semáforo, event flag do console) devem contar quem espera e só notificar com `waiters > 0`.
- **Soltar a trava global durante o vsync.** Envie os desenhos antes da espera, solte a trava durante o `dkSwapchainAcquireImage` (ou `vkAcquireNextImageKHR` + fence) e retome; a thread que grava o próximo quadro segue trabalhando. Na volta, confira se o estado (vaga, swapchain) não mudou.
- **Escrita no SD é cara e trava tudo.** Escrever pouco por vez é pior: um BMP de 2,7 MB gravado linha a linha segurou o sistema de arquivos por 5 a 20 s. Monte o arquivo na memória e grave com um `fwrite`.
- **O SD alimenta o jogo.** Log, capturas, `stat` periódico e leitura do disco disputam o mesmo cartão. Tudo que não é do jogo sai do caminho dele.
- **Clock:** o próprio app sobe a CPU para 1785 MHz com `clkrstSetClockRate` no `userAppInit` e devolve na saída. Escolha primeiro o desempenho máximo; o equilíbrio com a bateria fica para depois.

## Fontes de travadinha encontradas (e as correções genéricas)

| Causa | Como apareceu | Correção | Arquivo |
|---|---|---|---|
| Leitura de imagem de disco setor por setor (`seekg` + `read` de 2 KB descarta o buffer do `filebuf`) | E/S na thread do jogo em quase todo quadro lento | cache de disco: blocos de 256 KB num LRU de 8 MB por imagem, leitura antecipada numa thread | `nx_disc_cache.cpp` |
| `malloc` do newlib (dlmalloc com trava global) | 12% da thread do jogo em `_malloc_r`/`_free_r` | alocador por classes de tamanho na frente do newlib | `nx_malloc.cpp` |
| Log com `fflush` a cada linha | escrita no SD na thread que loga | buffer de 256 KB no `stderr` e uma thread que grava a cada 2 s | `nx_log.cpp` |
| `stat` periódico de arquivo de configuração na thread do jogo | chamadas de serviço no perfil | uma thread olha o arquivo; a função do jogo só roda quando ele muda | caso de cada jogo |
| Capturas de tela de diagnóstico | picos a cada 5 s | só com um arquivo-gatilho no SD | `nx_frontend.cpp` |
| Thread de áudio sem prioridade própria | som parando | núcleo 2, prioridade 0x28 | `nx_trace.cpp` |
| O profiler despejando o arquivo na prioridade de amostragem | áudio reiniciando logo depois dos dumps | dump numa prioridade baixa, e o quadro dele não entra na conta | `nx_profile.cpp` |
| A thread do log gravando no SD **segurando a trava do `stderr`** (`fflush`) | `[hitch] host 186–240 ms: before 186…` e 5 quadros do jogo pulados no meio da música; no perfil, a thread principal em `log::write` → `mutexLock` | copiar o buffer sob a trava (microssegundos) e gravar com `write()` depois de soltá-la | `nx_log.cpp` |
| Alvo de renderização refeito com `dkQueueWaitIdle` ao mudar de tamanho | 4 a 5 quadros seguidos de 50 ms (`record 19 ms`) ~10 s depois de a música começar; no perfil, `targetImage` → `Queue::waitIdle` | a imagem antiga vai para uma fila e é destruída `kRetireAfter` quadros depois, em `retire()` | `nx_scene_renderer.cpp` |
| Cache do upstream sem chave: `read_symlink("/proc/self/exe")` falha no Switch | o boot refaz fontes e pôsteres sempre (75–82% do boot em `vector_fonts::inside`) | `/proc/self/exe` passa a ser `cache/build-id`, com um hash do código, regravado só quando muda | `nx_build_id.cpp` |

### O cartão SD que às vezes demora 200 ms

Uma leitura do SD leva poucos milissegundos, mas de vez em quando a mesma leitura de 32 KB leva de 100 a 200 ms. Se ela acontece na thread do jogo, todas as outras esperam. No God of War, que toca música e ambiente direto do disco, era um quadro atrasado a cada ~15 s, e o fps médio quase não mostrava.

- **Correção (`switch/gow/src/gow_nx_io.cpp`):** `--wrap` de `fsStorageRead`, por onde passa tudo o que sai do romfs. Uma leitura que continua outra faz uma thread própria carregar os 3 blocos seguintes, de 256 KB. São 128 blocos fixos (32 MB), num LRU. A primeira leitura de um trecho também guarda o bloco dela, porque sons se repetem. `GOW_IO_READAHEAD=0` desliga.
- Serve para qualquer jogo com os dados no romfs, qualquer que seja a API de arquivo do upstream (`fread`, `ifstream`, `read`). O `nx_disc_cache.cpp` faz o mesmo por descritor, para imagens `.iso`.

**Armadilha para quadros atrasados (`GOW_NX_HITCH=1`, com `GOW_PERF_DIAG=1`):** só olha a contagem de quadros do jogo. Quando um passa de 45 ms, amostra todas as threads a cada 3 ms até ele sair, e escreve onde estavam e o que foi lido do disco nesse quadro. Um único teste mostrou a causa, coisa que o perfil de 20 s dilui. Os endereços saem com `addr2line`, como no profiler.

### Executável sem `/proc/self/exe`

Um cache "faz uma vez e guarda" costuma usar o tamanho e a data do próprio executável como chave, achado por `/proc/self/exe`. No Switch não há `/proc`: a chave sai vazia e o cache nunca vale. No GH Classic (`made_cache.cpp`) isso refazia as fontes vetoriais e os pôsteres a cada boot. `nx_build_id.cpp` embrulha `std::filesystem::read_symlink` (`-Wl,--wrap=_ZNSt10filesystem12read_symlinkERKNS_7__cxx114pathERSt10error_code`): para `/proc/self/exe` devolve `cache/build-id` na pasta de dados, um arquivo com um hash FNV-1a dos segmentos de código e de dados só-leitura (tamanhos e uma palavra a cada 4 KB, via `svcQueryMemory`). Ele só é regravado quando o hash muda, então tamanho e data ficam estáveis entre boots da mesma build. Procurar a nota `.note.gnu.build-id` na memória não deu certo: a varredura achou outros bytes antes. Procure `/proc/self` no código de qualquer jogo novo.

### Cache de disco

`nx_disc_cache.cpp` reconhece os descritores abertos em `.iso` e `.bin`, nos wraps de `_open_r`, `_read_r`, `_lseek_r` e `_close_r`. Só entram arquivos **abertos somente para leitura e com pelo menos 32 MB**. Sem esse filtro, o save do GH (`save.bin`) foi servido pelo cache e nenhuma gravação chegava ao cartão; a extensão sozinha não identifica um disco. Para cada imagem:
- abre um descritor próprio e lê blocos de 256 KB com `lseek` + `read` sob uma trava. Funciona no SD e no romfs;
- guarda 32 blocos (8 MB) num LRU;
- mantém a posição de cada descritor do jogo no próprio cache;
- uma thread busca o bloco seguinte antes de ele ser pedido.

O `.chd` fica de fora: a libchdr já lê e guarda por hunk.

### Alocador

`nx_malloc.cpp` atende de 16 a 2048 bytes em 24 classes, numa arena de 48 MB tirada do próprio newlib (`__real__memalign_r`), dividida em runs de 64 KB. Cada classe tem uma lista livre sob um `Mutex` da libnx. O resto vai para o dlmalloc.

**Armadilha:** o `realloc`, o `calloc` e o `memalign` do newlib chamam `_malloc_r` de outro objeto, ou seja, pelo wrap. Se receberem um bloco da arena, tratam-no como chunk do dlmalloc e corrompem o heap. Embrulhe os seis: `_malloc_r`, `_free_r`, `_realloc_r`, `_calloc_r`, `_memalign_r` e `_malloc_usable_size_r`.

## Pipeline de threads com filas (God of War, 2026-12-12)

Um runtime com várias threads em cadeia (EE → VU1 → montagem do GS → worker GL → host) anda no ritmo da etapa mais lenta, e as outras esperam espaço na fila. O perfil por amostragem mostra isso como esperas, não como custo. O roteiro que funcionou:

- **Ache a etapa que nunca espera a seguinte.** Agrupe as amostras de espera de cada thread pelo primeiro chamador fora da libc (`build/prof/waits.py`, no mesmo formato do `busy.py`). No God of War, a montagem do GS passava 57% esperando espaço na fila do worker GL, e o VU1 29% esperando a montagem: o gargalo era o worker GL.
- **Fila mais funda só ajuda se ninguém esperar a fila esvaziar.** Uma chamada síncrona no fim da fila (apresentar o quadro, ler a VRAM) espera tudo o que está na frente. Com a fila 16 vezes mais funda, o latch do quadro passou de 27 para 220 ms. Coloque essas chamadas *na* fila e receba o resultado por callback (veja `switch/gow/patches/async-ram-present.patch`).
- **Meça o atraso, não só a taxa.** Para uma fila mais funda, registre o tempo entre pedir o quadro e recebê-lo (`GOW_PRESENT_DIAG=1` no God of War). Uma taxa maior com 200 ms de atraso piora o jogo.
- **Uma partida varia até 50%.** O mesmo ajuste deu 17 e 11,8 quadros por segundo em duas partidas: o que está na tela depende de onde o personagem parou. Compare médias de várias rodadas alternadas (`switch/gow/tools/ab_ship.sh`), nunca uma janela só.

- **Meça o teto de cada etapa antes de otimizá-la.** Descarte o trabalho a jusante e veja se a taxa sobe. No God of War, `PS2X_GS_DISCARD_DRAWS=1` pula o renderer inteiro, e o navio continuou a ~15,5 fps, igual a com os desenhos: o renderer, que o perfil apontava, não era mais o limite, e sim a VU1. Duas a quatro semanas de deko3d teriam rendido quase nada. Faça esse teste antes de qualquer reescrita grande.
- **O perfil por amostragem conta como ocupada uma thread que espera núcleo.** O profiler pausa a thread e lê onde ela está, esteja ela rodando ou pronta na fila do agendador. Como o Horizon não reveza threads de mesma prioridade, duas threads pesadas no mesmo núcleo aparecem as duas "99% ocupadas". Antes de concluir que uma etapa é cara, confira no log do `nx_threads` em que núcleo cada thread está.
- **Dê um núcleo só para a etapa crítica.** O aplicativo tem os núcleos 0 a 2. No God of War, a VU1 e o EE preferiam o núcleo 1, e o worker GL e o áudio, o núcleo 2. Com a VU1 sozinha no 1 (`NX_THREAD_CORES=1:1:2,...`), o EE no 2 e o worker GL no 0, junto com o host (que quase só dorme), a tela de título foi de 33,5 para 35,0 fps, sem recompilar. Os números de cada jogo ficam na ficha dele.

Armadilhas encontradas nesse caminho:

- **`WaitTime` da raylib não dorme no Switch.** Sem `SUPPORT_PARTIALBUSY_WAIT_LOOP` com sleep da plataforma, o limitador de quadros dela é um spin, que ocupou o núcleo do host. Desligue o limitador (no God of War, `TOBIICHI_VENTANA_FPS=0` com `TOBIICHI_VSYNC=1`) e deixe o vsync ritmar.
- **Divida os núcleos pelo tempo real de CPU, não pelo profiler.** `svcGetInfo(InfoType_ThreadTickCount)` por thread, a cada poucos segundos (`nx_threads::busyLine`), mostra quanto cada uma rodou de fato. O profiler por amostragem e os contadores de tempo do runtime contam espera por núcleo. No God of War, a VU1 parecia lenta, mas estava dividindo o núcleo com o EE enquanto outro núcleo ficava pela metade.
- **Aplique em lote e meça uma vez.** A/B por item, com variação de 5-8% entre partidas e ~40 min por rodada, consumiu horas sem conclusão. Juntar tudo o que a análise sustenta e medir uma vez no fim deu o maior salto da noite.
- **Prioridade maior só para thread que bloqueia.** O Horizon não reparte o núcleo entre threads de mesma prioridade, então subir a da etapa crítica parece ganho fácil (`NX_THREAD_PRIO`). No God of War, a VU1 a 0x2B (uma acima das outras, 0x2C) dividia o núcleo 1 com o EE, gira à espera de pacotes e deixou o áudio mudo por segundos no navio. Antes de manter uma prioridade, confira se toda thread de saída (áudio, apresentação) segue sendo chamada.
- **`threadCreate` da libnx não passa pela numeração do `nx_threads`.** Threads auxiliares do porte criadas direto na libnx não deslocam o núcleo e a prioridade que `NX_THREAD_CORES` dá às threads do upstream (pela ordem de criação). Use `switch/gow/src/side_thread.h` para elas.
- **O núcleo 3 existe** (no Ghost Rider, o estágio do GS foi para ele, liberando um núcleo para a VU1). (O teste abaixo foi feito com a trava de quadros presa a um relógio atrasado: o "não mudou" não vale como conclusão.) Com `highest_cpu_id` 3 no NPDM (`main.npdm` no exefs), o jogo pode criar threads no núcleo 3, que o sistema usa para os serviços. No God of War, mover uma etapa para lá não mudou a taxa.
- **Intervalo de swap 2 no host** (`eglSwapInterval`) libera trava e GPU para a etapa de render, mas só vale quando o host apresenta mais vezes que o jogo troca de quadro.

- **Meça fora da primeira fase.** O código nativo de VU1 vem dos microprogramas gravados, e o que não foi gravado cai no interpretador, dezenas de vezes mais lento. No PC um JIT esconde isso. No God of War só o convés estava coberto. Se uma fase é muito mais lenta que outra, procure `stepInterpreted` no perfil antes de otimizar, e capture todas as fases ([como](../jogos/god-of-war/desempenho.md#microprogramas-sem-código-nativo-2026-12-13-tarde)).

## O driver do Mesa numa thread própria (Midnight Club 3, 2026-12-16)

Quando a thread que chama o OpenGL é o limite e o perfil dela se espalha por dezenas de funções do Mesa e do nouveau, não há função para otimizar. O Mesa tem a *glthread*, que põe as chamadas numa fila e roda o driver em outra thread. O EGL do `switch-mesa` nunca a liga. `switch/mc3/src/nx_gl.c` liga à mão, com quatro cuidados:

1. **`thrd_create`:** o Mesa espera 0 para sucesso e o `thrd_success` do newlib é 4. Sem corrigir, ele acha que a thread não subiu, libera a fila que ela está usando e o jogo cai logo depois (`exception 0x101`, endereço sem relação). A correção é um `--wrap=thrd_create` só para essa criação.
2. **Pilha:** os 128 KB padrão são poucos, porque os shaders compilam nessa thread. Usar 2 MB.
3. **Gancho do EGL:** a thread chama `set_background_context`, que o EGL do Switch não tem. O ponteiro no contexto é trocado por uma função nossa. Os deslocamentos valem para o `switch-mesa` 20.1.0-5 e o código confere as instruções antes de escrever.
4. **Troca de quadro:** `eglSwapBuffers` mexe no contexto fora da fila, então antes dela é preciso `_mesa_glthread_finish`.

Resultado: o tempo em chamadas de desenho caiu de 17,1 para 4,5 ms por quadro. O fps só sobe se essa thread for mesmo o limite: confira a folga de cada thread antes e depois.

## A fila da glthread do Mesa 20.1 (Midnight Club 3, 2026-12-16)

A `util_queue` do Mesa usa um mutex e duas condições. Entregar cada lote de 8 KB custava 12,5% da thread de OpenGL. `switch/mc3/src/nx_gl.c` a troca por um anel de um escritor e um leitor, que só entra no kernel se o outro lado dorme.

- **Não submeta o laço com `job` nulo:** `util_queue_thread_func` pula trabalhos nulos. O laço nunca roda, a fila de 7 lotes enche e o jogo para no carregamento.
- **`_mesa_glthread_finish` precisa esperar também os trabalhos próprios** que entram no anel, não só o último lote do Mesa.

## Travada ao enviar texturas no nouveau

Sintoma: 0,5 a 0,9 s parado quando o jogo carrega dezenas ou centenas de texturas, mesmo pequenas. São três custos, nesta ordem:

1. **Um buffer temporário por nível de textura.** `nvc0_miptree_transfer_map` chama `nouveau_bo_new`, que aloca, muda o atributo da memória, mapeia na GPU e zera; depois tudo é desfeito. Solução: `switch/mc3/src/nx_bo.c` guarda esses buffers e os reaproveita. Uma contagem de referências igual a 1 quer dizer que só o depósito o tem, e `nouveau_bo_map` espera a GPU. Reduziu a travada quase pela metade.
2. **BGRA para RGBA texel por texel** (`convert_ubyte`, 85% do `glTexImage2D`). Solução: trocar com NEON antes e entregar RGBA.
3. **Chamadas síncronas.** Com a glthread, toda chamada que lê memória do app espera a fila esvaziar. Solução: copiar os texels e pôr o envio na fila do driver. Sozinha não reduz a travada grande, só a muda de thread.

### Quando o jogo cria texturas o tempo todo (Ghost Rider, 2026-12-17)

O depósito acima cobre só os buffers de envio. Um jogo de PS2 troca centenas de texturas por quadro, e aí a memória da própria textura também custa. `switch/ghostrider/src/nx_bo.cpp` guarda os dois tipos, separados por tamanho, tipo de memória e *tiling*, e descobre que uma memória ficou livre interceptando `nouveau_bo_ref` (contagem 1 = só o depósito a tem). Antes de depender dele, reduza as criações: procure a imagem pelo conteúdo, não pelo endereço, e defina `GL_TEXTURE_MAX_LEVEL = 0` em texturas sem mipmap, ou o Mesa refaz cada uma no primeiro desenho.

## Lock global do guest: acordar só o próximo (xboxrecomp, 2026-12-16)

Runtimes que imitam um console de uma CPU só deixam o código do jogo rodar sob um lock. Se ele for uma fila com mutex e `WakeAll`, cada troca acorda todas as threads e elas brigam pelo mutex. No perfil isso aparece como `svcArbitrateLock` (briga, 12%) ao lado de `svcWaitProcessWideKeyAtomic` (espera, 11%).

- **Uma palavra por senha**, com `svcWaitForAddress` e `svcSignalToAddress`: quem solta acorda só o próximo, e sem disputa não há chamada de sistema (`switch/mc3/src/nx_gil.c`).
- **Desligue o pedido de "me dê a vez" ao receber o lock.** Deixá-lo ligado enquanto houver fila fez o lock trocar de mão a cada função: de 5 mil para 16 mil trocas por segundo, sem ganho.
- **Sem `sched_yield` ao ceder:** a fila já garante a vez do outro, e o *yield* pode entregar o núcleo por uma fatia de 10 ms.

## Queda lenta com o tempo: lista de recursos do nouveau

Medições de poucos minutos não mostram o que acumula. No God of War, uma partida deixada parada na mesma cena foi de 30 fps a 14 em ~25 minutos, com a thread principal subindo de 16% para 78% de um núcleo.

Causa, no nouveau do switch-mesa 20.1.0 (`nvc0_switch_pipe_context`, `nve4_compute_validate_surfaces`):

- cada troca entre os contextos GL do processo marca todas as imagens como alteradas;
- a validação do compute soma a imagem à lista `NVC0_BIND_CP_SUF`, sem esvaziá-la antes;
- a lista só é esvaziada quando a associação da imagem **muda** (`nvc0_bind_images_range`). Quem envia sempre para a mesma textura, como o host com o quadro do jogo, nunca a muda;
- cada `glDispatchCompute` percorre a lista inteira.

Correção (`switch/gow/src/gs_upload.cpp`): alternar o acesso da imagem entre `GL_WRITE_ONLY` e `GL_READ_WRITE` a cada envio. Para o shader não muda nada; para o driver a associação é outra, e a lista é esvaziada.

Para achar esse tipo de problema, compare o perfil por janela de tempo, não a soma: a função que cresce de uma janela para a outra é a suspeita. **Antes de entregar, deixe o jogo aberto meia hora e compare o fps do começo com o do fim.**

## Custo por instrução do código gerado (PS2Recomp)

Depois de tirar as travadinhas de E/S e alocação, o que sobra é a thread do jogo, que fica perto de um núcleo inteiro nas cenas pesadas. Três custos fixos do runtime pesam em toda instrução ou chamada do guest. Os três se corrigem sem tocar no `upstream/`.

### Acesso à memória do guest

As macros `READ*`/`WRITE*` do upstream perguntam `Ps2IsSpecialAddress` antes de cada acesso. A pergunta testa KSEG2/3, BIOS, scratchpad, IO, GS e VU: umas 20 instruções e seis desvios. Só depois disso vem o acesso, ainda com máscara e checagem de limite.

Todas as faixas especiais começam em `0x10000000` ou acima, ou seja, depois da RAM do EE (128 MB). Um endereço abaixo de `PS2_RAM_SIZE - tamanho` é sempre RAM comum, e é o caso de quase todo acesso do jogo.

- **Correção:** o header que sombreia (`switch/shadow/ps2_runtime_macros.h`) redefine as dez macros. Primeiro uma comparação; se ela passa, `memcpy` direto. O resto segue o caminho do upstream, sem mudança.
- **Resultado no assembly:** o acesso comum virou `cmp; b.hi; ldr`. Um `static_assert` garante a premissa sobre as faixas especiais.

**Beco sem saída:** pôr `__restrict` em `rdram` e `ctx` nas funções geradas, para o GCC manter os registradores do guest em registradores do host. O tamanho do código não mudou (16 bytes numa função de 8 KB): o GCC não aproveita a informação através das lambdas das macros. Não vale reescrever 12 mil arquivos por isso.


### Contabilidade do EE em lotes

Cada chamada entre funções do guest cobra 8 ciclos, e cada desvio para trás cobra 32, via `EeScheduler::accountCycles`. Cada cobrança, por menor que seja:
- avança os 4 timers do EE (`PS2Memory::advanceEeTimers`): uma busca num `unordered_map` (GIF_STAT) e, por timer ativo, duas divisões de 64 bits;
- roda o IOP por esses ciclos (`IopSubsystem::runEeCycles`): a rodada inteira de agendamento dele (filas de DMA e callbacks, timers, lista de prontos) para 1 a 4 ciclos do IOP.

Isso acontece centenas de milhares de vezes por quadro.

**Correção:** `switch/src/nx_ee_fast.cpp`, por wraps. Os dois recebem os ciclos em lotes de `GHC_EE_BATCH_CYCLES` (1024 ciclos, 3,5 µs do EE). O total de ciclos é o mesmo. As interrupções dos timers e o progresso do IOP chegam até um lote depois. O que poderia notar a diferença continua exato:
- leitura ou escrita do guest nos registradores dos timers (`0x10000000`–`0x10001FFF`) atualiza os timers antes;
- a espera do agendador pelo próximo timer desconta os ciclos retidos;
- o reset dos timers descarta os ciclos retidos.

`-DGHC_EE_BATCH_CYCLES=1` devolve o comportamento do upstream, para comparar.

**Risco conhecido:** se o EE bloquear esperando o IOP exatamente quando faltam menos de 1024 ciclos para o IOP concluir, a conclusão fica para o próximo prazo do agendador (no máximo um vblank). O upstream já tem essa granularidade; o lote só desloca a fronteira.

### Despacho de chamadas

`dispatchGuestBranch` (toda `jal`/`jalr`) passa por `hasFunction` e `lookupFunction` fora de linha. `lookupFunction` ainda grava o pc num histórico `thread_local`, que só serve à mensagem de erro; com `-mtp=soft`, isso custa uma chamada para obter o ponteiro da thread.

**Correção:** o wrap faz o caminho de chamada inline, passo a passo igual ao do upstream: checkpoint, chamada, as mesmas regras de retorno. Saltos, retornos e funções ausentes continuam no caminho do upstream.

### Inline que o GCC recusa (God of War, 2026-12-12)

O código gerado é compilado em lotes de unidade (centenas de arquivos por `.cpp`), e cada função gerada é grande. Com isso, o GCC estoura os seus limites de crescimento (`inline-unit-growth`, `large-function-growth`) e passa a deixar fora de linha até funções `inline` de três instruções. O upstream é feito e medido com clang, que inlina esses trechos. No God of War, o checkpoint de relógio do EE (`EeCheckpointClock::advanceQuiet`, dentro de `PS2Runtime::eeCheckpointDue`), que roda dezenas de milhões de vezes por segundo, virou uma chamada em cada ponto do código gerado. No código com registradores locais (`ps2_cg.h`), cada chamada ainda obriga a salvar e restaurar os registradores do guest em volta dela.

**Como achar:** liste os símbolos com tamanho e conte as cópias locais da mesma função pequena. Uma cópia por lote de unidade é o sinal de que ela não foi inlinada.

```sh
aarch64-none-elf-nm -C -S build/gow-nx/gow.elf > gow.nm
awk '($3=="t"||$3=="W"||$3=="T") && length($2)==16 {sz=strtonum("0x"$2); n=""; for(i=4;i<=NF;i++) n=n" "$i; sub(/ \[clone [^]]*\]/,"",n); if (sz<=256) {c[n]++; s[n]=sz}} END {for (k in c) if (c[k]>=4) print c[k], s[k], k}' gow.nm | sort -rn | head
```

As `Ps2FastReadWrapped`/`Ps2FastWriteWrapped` aparecem na lista, mas são `PS2_NOINLINE` de propósito (acesso que dá a volta no fim da RAM, raro). O `Ps2IsSpecialAddress` também fica fora de linha de propósito: só o acesso fora da RAM (scratchpad, MMIO) chega nele.

**Correção:** `switch/gow/patches/inline-hot-helpers.patch` põe `__attribute__((always_inline))` em `advanceQuiet`, `eeCheckpointDue`, `eeCheckpointQuiet` e `Ps2ScratchpadFastPtr`. O patch é a última opção da lista de técnicas, mas aqui ela é a única: são funções-membro de um header que o código gerado inclui, e sombrear `ps2_runtime.h` inteiro seria pior. As 830 cópias viraram uma. Como muda um header do código gerado, o jogo recompila as ~6.400 unidades.

### PGO (otimização guiada por perfil)

O upstream do God of War mediu ~9% na VU1 com PGO do clang. O build do Switch tem a opção `GOW_PGO`:
- `generate`: build instrumentado (`-fprofile-generate=sdmc:/gowpgo`). Uma thread grava os contadores quando passam `GOW_PGO_DUMP_SECS` (env.txt, padrão 240) do início, porque o jogo nunca sai sozinho e a gravação de saída do libgcov nunca roda.
- `use`: build normal otimizado a partir dos `.gcda` em `GOW_PGO_DIR` (padrão `build/gow-pgo-data`), com `-fprofile-partial-training`.

`sh switch/gow/tools/pgo_train.sh [segundos] [pasta do build]` instala o build instrumentado como substituição de exefs, joga até o navio, espera o `[pgo] dump done` no log, copia os `.gcda` do SD e tira a substituição.

Armadilhas do GCC hospedado no Windows:
- Com `-fprofile-generate=DIR`, o nome do arquivo é `DIR\<caminho do objeto com # no lugar de />.gcda`, usando o separador do Windows. O FAT do SD recusa `\`. O build instrumentado embrulha `fopen` (`switch/gow/src/gow_pgo.cpp`) e troca a barra.
- Sem `-fprofile-prefix-path`, o caminho do objeto vem inteiro (`C~\Github\...`). O prefixo precisa estar na forma que o `getpwd` do GCC devolve, `C:\...`, com o C maiúsculo: a comparação diferencia maiúsculas, e com `c:\` o GCC só avisa `does not start with profile prefix`. O CMake converte o `/c/...` do MSYS.
- O perfil precisa casar com o código: uma mudança em header do código gerado (como o patch de inline) invalida o perfil. Treine de novo depois dela.
- **O profiler de chamadas indiretas do libgcov derruba o jogo.** Ele guarda o estado em variáveis thread-local, e com o modelo de TLS do build (`-mtp=soft`, local-exec) dá Data Abort em `__gcov_indirect_call_profiler_body`. Use `-fno-profile-values` (só contagem de arestas).
- **Não instrumente o código que roda antes do `main`.** Com alocador, threads, caminhos e startup instrumentados, o build instrumentado ficou em tela preta, sem nem abrir o log. O CMake tira a instrumentação desses arquivos (`-fno-profile-arcs` por arquivo).
- **Os contadores não são atômicos.** Threads disputam os mesmos contadores, e o build `use` para com `corrupted profile info: number of executions for edge ... thought to be -1`. Compile o `use` com `-fprofile-correction`, ou o `generate` com `-fprofile-update=atomic` (mais lento para treinar).
- **Treine com todo tipo de cena.** O perfil do Ghost Rider feito só na primeira fase deixou a moto e os chefes com os palpites do compilador. Os contadores se somam no cartão entre uma abertura e outra, então basta abrir várias fases seguidas (`switch/ghostrider/tools/pgo_train.sh 240 1_1 1B_1 ...`).
- **Itere sem PGO e deixe o PGO para o build final.** Com o PGO, qualquer mudança de flag recompila tudo (~45 min no God of War), e o perfil fica velho a cada mudança no código gerado.

### Antes de trocar a thread do driver, conte os desenhos (Ghost Rider, 2026-12-17)

Com a thread de OpenGL a 91% e o custo espalhado pelo Mesa, a saída conhecida era a *glthread*. Mas ela só muda o trabalho de núcleo, e os outros dois já estavam ocupados. A sequência de estados de um quadro mostrou que dois terços dos desenhos eram a mesma malha alternando entre duas passadas. Juntar passadas que dão a mesma imagem reduz o trabalho em todos os núcleos. Ordem sugerida: motivo do fim de cada lote (`GOW_GS_BATCH_STATS=1`), sequência de um quadro, e só então a glthread.

Outras lições do mesmo jogo:

- **Extraia o microcódigo do executável** em vez de capturar jogando (`vu1_programs.py`): é completo e leva segundos.
- **Junte pelo laço, não pelo programa.** Passar de um trecho nativo a outro custa ~1 µs na VU1; o que importa é que nenhum laço atravesse a fronteira. Componentes fortemente conexos do grafo de blocos acham esses laços sem inchar o código.
- **Acorde só quem dorme.** Um `notify` por item, com a outra thread já acordada, é uma chamada ao kernel jogada fora.
- **Procure o recurso de desenvolvimento.** Muitos jogos deixam no executável a leitura de um arquivo de partida (`start.cfg` aqui). Abrir qualquer fase direto trocou horas de jogo por uma volta automática em todas elas.
- **Uma trava tomada a cada chamada precisa de caminho sem mutex.** A do OpenGL virou uma palavra atômica; e quem faz um lote a toma uma vez, com as chamadas só aninhando.
- **O laço do despachante não pode alocar.** `std::deque` vazio já aloca na libstdc++; numa volta que roda milhares de vezes por quadro isso virou um sexto do carregamento.

## GPU

### Teto de quadros

O padrão do upstream é `frame_rate_cap = 60`. Uma instalação sem `settings.ini` (a pasta de uma edição nova, por exemplo) rodava a 60. Isso dobra o trabalho da thread do jogo e da GPU.

`nx_startup.cpp` agora escreve um `settings.ini` inicial com `frame_rate_cap = 30`. Numa edição, ele copia o da pasta compartilhada, se existir. O upstream completa as outras linhas com o template dele.

### O relógio do guest

Em runtimes que contam ciclos no código recompilado (PS2Recomp), o relógio do console emulado anda pelos ciclos contados enquanto o jogo calcula. Se o aparelho gasta mais tempo real que isso, o relógio atrasa e ninguém o recupera: o jogo fica em câmera lenta, o som atrasa, e toda espera medida nele (uma trava de fps, por exemplo) dura mais do que deveria. No God of War, 33 ms viraram 45, e o jogo parou em 22,4 fps por um dia inteiro de otimizações que não apareciam ([números](../jogos/god-of-war/desempenho.md#o-relógio-do-jogo-atrasado-2026-12-13-tarde)).

**Antes de otimizar, confira duas coisas em qualquer jogo:**
1. a razão entre o relógio do guest e o real na cena pesada. Tem de ser 1,00;
2. onde a thread do jogo espera na cena pesada. Se for na trava de fps, o número medido é o da trava.

E meça sempre com a trava desligada pelo menos uma vez.

### Resolução dinâmica

O frontend desenha a cena numa fração do tamanho da imagem, e o blit linear para a tela faz o aumento. A decisão é tomada uma vez por segundo, com os números do `[pace]`:
- **desce um degrau** (100, 88, 78, 69, 60%) quando o pior quadro de GPU passou de 90% do período do jogo, ou a média passou de 75%;
- **sobe um degrau** depois de 4 s seguidos com o pior quadro abaixo de 55%.

Cada troca refaz as imagens da cena no tamanho novo, o que custa uma espera pela GPU uma vez. Por isso a troca é lenta. O `render_scale` do `settings.ini` é o máximo. O log mostra `[nx] render scale N%`.

**Variante do GS do PS2Recomp (God of War II):** a escala interna do backend GL (`PS2X_GS_HW_SCALE`) muda com o jogo rodando. `setScale` refaz cada alvo e cada profundidade no tamanho novo com `glBlitFramebuffer`, e a decisão é tomada a cada quadro pelo fps e pelo atraso da GPU, com espera que dobra quando a subida falha (`switch/gow2/src/dynamic_scale.cpp`, `GOW_DYN_SCALE=1,1.25,1.5`). Nas lutas, com a VU1 cheia, ela fica em 1x. Nas partes leves, sobe sozinha. Serve para qualquer jogo nesse backend.

### Clocks reaplicados

Esse foi o maior problema encontrado. Os clocks que o app pede no início não ficam: ir ao menu HOME, entrar em espera, colocar ou tirar do dock, tudo isso põe os clocks nos valores do modo (no dock, CPU 1020 e GPU 768 MHz), e eles **ficam lá até o app pedir de novo**. No GH, 74% do tempo de música de uma sessão rodou a 1020 MHz depois de uma ida ao HOME.

**Correção:** `nx_keep_clocks` (em `nx_startup.cpp`) confere os três clocks e reaplica o que caiu, só com o app em foco (no HOME, os clocks são do sistema). É chamada:
- por um hook do applet (`appletHook`), quando o app volta ao foco, ao sair da espera e na troca de modo;
- a cada 5 s pela thread do `[diag]`, como reserva.

O `[diag]` mostra `clocks raised again: N`.

**Como ver no log:** o `[diag]` a cada 5 s traz `clocks cpu N gpu N mem N MHz`. Qualquer valor abaixo do pedido no início, com o jogo em foco, é esse problema. `cpu 1020 gpu 307 mem 1331` é o próprio menu HOME.

**Cuidado:** um sys-clk instalado aplica os próprios perfis por título e pode brigar com o app.

**Perfil do `apm`: o sistema para de derrubar o clock.** O sistema reaplica o **perfil de desempenho** dele, e é isso que derruba um `clkrstSetClockRate`. Pedir um perfil oficial ao `apm` muda o que o próprio sistema reaplica:
- `apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, 0x92220008)` no portátil = CPU 1020 / **GPU 460,8** / memória 1331 MHz. O padrão é `0x92220007` (GPU 307,2). Devolva o padrão na saída. É o perfil que jogos comerciais pedem; não é overclock.
- Na base, o sistema já dá GPU 768 e memória 1600.
- **Não use `ApmCpuBoostMode_FastLoad` durante o jogo:** ele sobe a CPU para 1785 MHz e **derruba a GPU para 76,8 MHz**.
- **A testar no GH:** os perfis do modo Normal não chegam à CPU de 1785 que pedimos. O próximo passo é listar no console os perfis que o `apm` aceita e combinar `apm` (para o sistema parar de derrubar) com `clkrst` (para a CPU).


### Ritmo de quadros

- Se o jogo conta o tempo pelos ciclos do console original, um vblank mais longo produz menos quadros do **mesmo** jogo. Isso permite cravar 30 fps sem acelerar nem desacelerar a jogabilidade.
- Abaixo de 31 fps, use intervalo de swap 2 (cada quadro fica dois refreshes na tela).
- Meça quantos presents repetiram o quadro anterior e quantos quadros do jogo foram pulados. É o número que o jogador sente.

## Instrumentação: uma rodada só

Uma rodada no console é cara: copiar, abrir, jogar uma música, ler o log. Ponha toda a medida no mesmo build, em vez de uma suspeita por rodada.

| Linha no log | O que mostra | Onde |
|---|---|---|
| `[pace]` por segundo | presents, quadros novos, repetidos, pulados; tempo médio e pior de GPU por etapa | frontend |
| `[hitch] host` | laço da thread principal acima de 45 ms, por etapa (fence, acquire, espera do quadro, gravação, envio), com a E/S e as travas desse quadro | frontend |
| `[hitch] game` | quadro do jogo acima de 45 ms, com E/S e travas, e as pilhas desse quadro num arquivo próprio | `nx_profile.cpp` |
| `[diag]` por segundo | `_read_r`, `_write_r`, `_open_r`, `_stat_r` por tipo de thread (chamadas, KB, tempo, pior); a abertura mais lenta, com o caminho; a trava mais lenta, com quem chamou; o cache de disco; a arena do alocador. A cada 5 s, clocks e temperatura do SoC | `nx_diag.cpp` |
| tempo de GPU | `dkCmdBufReportCounter(DkCounter_Timestamp)` entre as etapas do quadro, lido depois da fence do slot. Cada relatório tem 16 bytes; o carimbo é a segunda palavra de 64 bits, **em ticks da GPU**: converta com `dkTimestampToNs` (`ts * 625 / 384`, em `deko3d.h`) | frontend e renderer |
| uso de núcleo por thread | `svcGetInfo(InfoType_ThreadTickCount, handle, UINT64_MAX)` sobre `armGetSystemTick`, por segundo | `nx_threads.cpp` |

**Erro de unidade, corrigido em 2026-12-10:** `switch/src/host/nx_frontend.cpp` (`readGpuTimes`) tratava o carimbo como nanossegundos, inclusive os que o `nx_scene_renderer.cpp` grava. Os tempos de GPU do `[pace]` medidos antes disso estão **~1,63x menores que os reais**, e a resolução dinâmica decidia com eles. Agora a diferença passa por `dkTimestampToNs`.

- **Tire o vsync da conta.** Ponha a espera da imagem da swapchain na fila (`dkQueueWaitFence`) entre dois carimbos e subtraia o intervalo. Contar o vsync como GPU fazia a geração de quadros pausar à toa.
- **Diagnóstico por desenho, amostrado:** uma vaga a cada 4 ganha carimbos em volta de cada desenho; os tempos são agregados por (alvo, hash do vertex shader, hash do fragment shader), e o log traz os 25 mais caros. A chave aponta direto o shader culpado. Gargalo: GPU ocupada acima de 85% do tempo entre apresentações → GPU; CPU esperando a fence mais de 25% → GPU com a CPU parada; senão, CPU ou ritmo do jogo.

Notas:
- Para medir travas, conte o `pthread_mutex_lock` só quando o `trylock` falha. Assim o custo fica só na contenção.
- Temperatura: `tsOpenSession(TsDeviceCode_LocationInternal)` + `tsSessionGetTemperature` a partir do firmware 10, com `tsGetTemperature` como alternativa.

### Banco de testes com cenário

Para comparar builds com números, e não com impressão, o `switch/bench/` roda **a mesma música em autoplay** e mede boot, carregamento e ritmo:

- `song.dta`: um cenário do upstream (`--scenario`, só na build de desenvolvimento) que espera o menu, monta um quickplay em autoplay, espera a música acabar e confere a pontuação e a maior sequência (se mudarem, a build mudou o jogo). Marcadores `[bench] ...` no log separam as fases;
- `bench.py`: converte o ELF em NSO, instala como **substituição de exefs do Atmosphère** (`/atmosphere/contents/<título>/exefs/main`) sobre um NSP completo já instalado, abre o título pelo agente, espera o fim e resume o log (segundos de `[diag]` entre marcadores, `[pace]` e `[hitch]` durante a música). `--profile` liga o profiler; `--cleanup` tira a substituição. `BENCH_USB=1` usa o agente pelo cabo;
- `-DGHC_BENCH=ON` compila a build de teste: pasta de dados própria (`/switch/ghc-bench`, os saves do usuário não são tocados), o cenário nos argumentos e o watchdog do cenário desligado (ele encerra o jogo após 8 s sem consulta à UI, e o único teste dele é `gh2::moviePlaying`, embrulhado para devolver `true`).

Por que a substituição de exefs e não um NRO: o disco do GH II tem 4,6 GB e o cartão é FAT32 (máximo de 4 GB por arquivo), e um NRO não consegue montar o romfs de outro título (`romfsMountDataStorageFromProgram` → `0xcbf39a02`; `fsOpenFileSystemWithId` → `2002-6000`, permissão). A substituição usa o disco que já está dentro do NSP. **Rode duas vezes** quando a mudança mexe em cache: a primeira o monta, a segunda é o boot de todo dia.

### Comparar numa cena que já bate no teto

Com o jogo em 30 de 30, uma otimização não aparece no fps. Prenda a CPU num clock menor (1020 MHz) e compare as duas versões na mesma cena parada. Duas ressalvas: o limite pode ser outro em clock cheio, e dirigir sem ver não serve de comparação, porque cada volta passa por cenas diferentes.

### Profiler por amostragem

`switch/src/nx_profile.cpp`, ligado só se existir `profile.on` na pasta de dados. Ele roda no núcleo 2, com prioridade 0x20, e a cada 1 ms, para cada thread observada:
1. pausa a thread (`svcSetThreadActivity(..., ThreadActivity_Paused)`);
2. lê os registradores (`svcGetThreadContext3`);
3. sobe a cadeia de frame pointers;
4. solta a thread.

O mapa de contagens só é atualizado depois de soltar a thread, para não travar num lock que ela esteja segurando (o do `malloc`, por exemplo).

- **Precisa de `-fno-omit-frame-pointer`.** Sem ele, o GCC do AArch64 usa o x29 como registrador comum.
- **Saída:** a cada 30 s grava `profile/NNN.txt` com linhas `contagem pc chamador...`, em offsets do `.text`.
- **Dar nome:** `switch/tools/profile_report.sh` resolve os offsets com `aarch64-none-elf-addr2line -f -C -e <elf>`. Ponha o `devkitA64/bin` no PATH.
- **Quanto tempo é espera:** a espera em `svcWaitProcessWideKeyAtomic` na thread do jogo é o agendador ocioso até o próximo vblank. É folga, não custo.

## Overclock seguro no Mariko (Horizon OC, 2026-12-13)

Sem kip de overclock, o `pcv` limita a CPU do Mariko a 1785 MHz: um `clkrstSetClockRate(1963500000)` lê de volta 1785. O que destrava é um *loader kip* que substitui o `loader` do Atmosphère e corrige as tabelas do `pcv`. Hoje o mantido é o [Horizon OC](https://github.com/Horizon-OC/Horizon-OC); o OC Switchcraft EOS foi arquivado e o Switch-OC-Suite, descontinuado.

- **A versão do kip tem que bater com a do Atmosphère**, ou a tela fica preta no boot. A versão do console está no cabeçalho do `atmosphere/package3`: a palavra em 0x3C, `0x010b0100`, quer dizer 1.11.1, e a de 0x38, `0x16010000`, firmware 22.1.0. Para o 1.11.1, a versão do Horizon OC é a 1.2.1 (a nota de lançamento diz "Recompiled for ams 1.11.1"); para o 1.12.2, a 2.6.1.
- **Copie só o `atmosphere/kips/hoc.kip`.** O `dist.zip` inteiro troca o sys-clk instalado pelo dele.
- **Os padrões não são só CPU.** A configuração fica na tabela `CUST` dentro do kip (sem compressão na 1.2.1, em 0x4B18C). A 1.2.1 sobe o teto da memória para 1866 MHz; as 2.x, para 2133 MHz, com undervolt na GPU. Para deixar só a CPU destravada, edite no kip `marikoEmcMaxClock` (+0x20) para 1600000 e as latências (+0x4C, +0x50) para 32 e 14. Antes de editar, confira cada valor contra o `customize.cpp` da mesma tag.
- **CPU segura:** 1963,5 MHz é o valor nominal do T214 (`marikoCpuMaxClock`), com teto de 1120 mV (`marikoCpuMaxVolt`, o valor nominal da Nvidia) e sem undervolt. Acima disso a tensão sobe; não usamos.
- **Hekate:** uma entrada nova, cópia da de sempre, com `kip1=atmosphere/kips/hoc.kip`. A entrada original fica como rota de volta. Sem autoboot, quem escolhe a entrada no boot é a pessoa.
- **O kip derruba o patch de assinatura.** Ele substitui o `loader`, e o `.nosigchk` do `bootloader/patches.ini` (ou o `.ips` de `kip_patches/loader_patches`) é amarrado ao build ID do loader original. Os jogos comerciais abrem, mas todo NSP assinado por nós dá **2009-0011** ("Não foi possível iniciar o software"). A correção é o mesmo byte no kip (`cmp w0, w1` → `cmp w0, w0`): `py switch/gow/tools/sign_hoc_kip.py hoc.kip hoc-sig.kip`, enviar como `atmosphere/kips/hoc.kip` e reiniciar.
- **O efeito no console inteiro:** o kip só destrava o teto, e cada jogo segue no clock normal até alguém pedir mais. A exceção é o modo boost do sistema (carregamentos), que passa de 1785 para 1963,5 MHz (`marikoCpuBoostClock`). No console de teste, desde 2026-12-13, `[Unlocked]` carrega o kip e `[Unlocked sem OC]` é a volta. Ao atualizar o Atmosphère, entre pela sem OC e troque o kip pela versão correspondente.
- **O jogo pede o clock sozinho** (`gow_nx_startup.cpp`: 1963,5, depois 1785). Um sys-clk sem perfil para o título pode devolver a CPU ao padrão quando o contexto muda, por exemplo ao encaixar na base; o log `[gow-nx] clock` mostra o que o console concedeu.

## O clock pedido uma vez só pode se perder (2026-12-14)

O jogo pede o clock máximo em `userAppInit`. Na mesma hora o sistema encerra o modo acelerado de carregamento (CPU a 1963,5, GPU a 76,8). Se o encerramento vem depois do pedido, a CPU volta a 1020 MHz e fica assim até fechar, embora o log do jogo diga 1963. É uma corrida: entre nove aberturas do God of War, aconteceu em uma, e a primeira luta caiu de 28 para 18 fps.

- **Como reconhecer:** todos os custos sobem pela mesma razão (1963/1020 = 1,92), inclusive em telas paradas, no menu. Uma regressão de código não faz isso.
- **Como provar:** `sdmc:/config/sys-clk/log.txt`, que registra cada troca com a hora, mesmo sem perfil para o título.
- **Correção:** uma thread auxiliar confere os três clocks a cada segundo e pede de novo o valor concedido no início, sem passar dele (`keepClocks` em `switch/gow/src/gow_nx_startup.cpp`), só com o jogo em foco. O GH Classic já fazia isso (`nx_keep_clocks`, `switch/src/nx_startup.cpp`), por causa do menu HOME e da base; ao portar outro jogo, leve essa parte junto.
- **Antes de comparar duas versões**, confira o clock das duas sessões.
