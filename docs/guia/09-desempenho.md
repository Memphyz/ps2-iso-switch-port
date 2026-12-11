# 09 - Desempenho e travadinhas

O que se aprendeu fazendo um recomp rodar liso no Switch. As regras e ferramentas valem para qualquer jogo. Os números de cada jogo ficam na ficha dele, por exemplo [GH Classic](../jogos/gh-classic/desempenho.md).

## Regras do Horizon que mudam tudo

- **Sem fatiamento de tempo entre threads de mesma prioridade.** Só a prioridade 0x3B, nos núcleos 0 a 2, é preemptiva. Uma thread em espera ativa segura para sempre outra de mesma prioridade no mesmo núcleo. Consequências:
  - **nada de spin lock;** use o `Mutex` da libnx;
  - **threads de tempo real** (áudio, vídeo, streaming) ganham núcleo e prioridade próprios ([04-console.md](04-console.md));
  - a **thread principal** fica sozinha no núcleo 0, e as outras usam a máscara `0x6` (núcleos 1 e 2).
- **Fixar uma thread por núcleo pode ser pior.** Duas threads pesadas que caem no mesmo núcleo dobram o tempo. Deixe cada uma preferir um núcleo, com uma máscara que permita os outros, e meça.
  - **Exceção: exatamente três threads pesadas.** O God of War fixa `main` no núcleo 0, `Render` no 1 e a gravação de comandos de GPU no 2, cada uma sozinha (prioridades 0x2A, 0x2A, 0x2B), e deixa o resto com máscara `0x7`, rodando onde uma das três espera. O áudio fica a 0x28 e o log a 0x3B. No GoW II, isso junto com o `present` sem a trava global levou a cena pesada de 23–25 para 27–35 fps.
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

## Custo por instrução do código gerado (PS2Recomp)

Depois de tirar as travadinhas de E/S e alocação, o que sobra é a thread do jogo, que fica perto de um núcleo inteiro nas cenas pesadas. Três custos fixos do runtime pesam em toda instrução ou chamada do guest. Os três se corrigem sem tocar no `upstream/`.

### Acesso à memória do guest

As macros `READ*`/`WRITE*` do upstream perguntam `Ps2IsSpecialAddress` antes de cada acesso. A pergunta testa KSEG2/3, BIOS, scratchpad, IO, GS e VU: umas 20 instruções e seis desvios. Só depois disso vem o acesso, ainda com máscara e checagem de limite.

Todas as faixas especiais começam em `0x10000000` ou acima, ou seja, depois da RAM do EE (128 MB). Um endereço abaixo de `PS2_RAM_SIZE - tamanho` é sempre RAM comum, e é o caso de quase todo acesso do jogo.

- **Correção:** o header que sombreia (`switch/shadow/ps2_runtime_macros.h`) redefine as dez macros. Primeiro uma comparação; se ela passa, `memcpy` direto. O resto segue o caminho do upstream, sem mudança.
- **Resultado no assembly:** o acesso comum virou `cmp; b.hi; ldr`. Um `static_assert` garante a premissa sobre as faixas especiais.

**Beco sem saída:** pôr `__restrict` em `rdram` e `ctx` nas funções geradas, para o GCC manter os registradores do guest em registradores do host. O tamanho do código não mudou (16 bytes numa função de 8 KB): o GCC não aproveita a informação através das lambdas das macros. Não vale reescrever 12 mil arquivos por isso.

**Contraponto do vitaRT:** lá, a base da RAM do Vita é um **global** (`arc_mem`). Sem mais nada, todo store na memória do guest podia, para o compilador, ter alterado o próprio ponteiro, e ele recarregava o global depois de cada escrita. Declarar `extern uint8_t *const arc_mem` para o código gerado (gravável só nos dois arquivos que o iniciam) levou uma função quente de 54 para 2 recargas, e a cena pesada do GoW II de 27–35 para 31–46 fps. No PS2Recomp, `rdram` chega como parâmetro e fica num registrador, então esse problema não existe; o que sobra é o aliasing com o `ctx`, que o `__restrict` não resolveu. Ao avaliar outro recompilador, olhe primeiro se a base da RAM é global.

### Outros padrões do vitaRT

- **Caches por thread com contador de geração.** Um array `thread_local` pequeno, indexado por hash do endereço, com `(chave, geração, valor)` em cada entrada; um contador atômico global sobe quando a tabela muda. Sem trava e sem `shared_ptr` no caminho quente. Usado para imports (512 entradas), ponteiros de função entre módulos (256), objetos do kernel por UID (16) e contexto da GPU (1).
- **Contadores de estatística em lote:** incremente um contador `thread_local` e só faça `fetch_add(256)` a cada 256. O `fetch_add` por chamada fazia duas threads disputarem a mesma linha de cache.
- **Cache direto de 16K entradas** antes da busca binária nos saltos indiretos (`arc_dispatch`). Candidato a medir no `lookupFunction` do PS2Recomp.
- **Sem `malloc` por desenho:** vetores `static` reaproveitados com `clear()`. O `malloc` por desenho disputava a trava do heap com a thread de gravação.
- **Não realinhar vértices:** a GPU do Tegra lê vértice desalinhado. Copiar todos os vértices para alinhar era o maior custo de CPU por desenho.
- **min/max de índices com NEON** (`vminq_u16`/`vmaxq_u16` + `vminvq`/`vmaxvq`, 16 por volta).
- **Gravação de comandos de GPU em outra thread:** os desenhos viram registros compactos numa fila SPSC; a gravadora só é acordada com 8 ou mais pendentes, e espera ativa por pouco tempo antes de dormir. Os dados que estão na RAM do console só têm o espaço reservado no anel; a cópia é feita por essa thread, porque o console só os reusa depois da cena.
- **Log:** 256 KB de buffer, gravado por uma thread a 0x3B a cada 1 s. Antes, o `fflush` pela thread do jogo travava 50–90 ms a cada 10 s (o mesmo achado do nosso `nx_log.cpp`).
- **Abrir arquivo no SD custa ~20 ms.** Milhares de arquivos pequenos viram um pacote com índice.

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

## GPU

### Teto de quadros

O padrão do upstream é `frame_rate_cap = 60`. Uma instalação sem `settings.ini` (a pasta de uma edição nova, por exemplo) rodava a 60. Isso dobra o trabalho da thread do jogo e da GPU.

`nx_startup.cpp` agora escreve um `settings.ini` inicial com `frame_rate_cap = 30`. Numa edição, ele copia o da pasta compartilhada, se existir. O upstream completa as outras linhas com o template dele.

### Resolução dinâmica

O frontend desenha a cena numa fração do tamanho da imagem, e o blit linear para a tela faz o aumento. A decisão é tomada uma vez por segundo, com os números do `[pace]`:
- **desce um degrau** (100, 88, 78, 69, 60%) quando o pior quadro de GPU passou de 90% do período do jogo, ou a média passou de 75%;
- **sobe um degrau** depois de 4 s seguidos com o pior quadro abaixo de 55%.

Cada troca refaz as imagens da cena no tamanho novo, o que custa uma espera pela GPU uma vez. Por isso a troca é lenta. O `render_scale` do `settings.ini` é o máximo. O log mostra `[nx] render scale N%`.

### Clocks reaplicados

Esse foi o maior problema encontrado. Os clocks que o app pede no início não ficam: ir ao menu HOME, entrar em espera, colocar ou tirar do dock, tudo isso põe os clocks nos valores do modo (no dock, CPU 1020 e GPU 768 MHz), e eles **ficam lá até o app pedir de novo**. No GH, 74% do tempo de música de uma sessão rodou a 1020 MHz depois de uma ida ao HOME.

**Correção:** `nx_keep_clocks` (em `nx_startup.cpp`) confere os três clocks e reaplica o que caiu, só com o app em foco (no HOME, os clocks são do sistema). É chamada:
- por um hook do applet (`appletHook`), quando o app volta ao foco, ao sair da espera e na troca de modo;
- a cada 5 s pela thread do `[diag]`, como reserva.

O `[diag]` mostra `clocks raised again: N`.

**Como ver no log:** o `[diag]` a cada 5 s traz `clocks cpu N gpu N mem N MHz`. Qualquer valor abaixo do pedido no início, com o jogo em foco, é esse problema. `cpu 1020 gpu 307 mem 1331` é o próprio menu HOME.

**Cuidado:** um sys-clk instalado aplica os próprios perfis por título e pode brigar com o app.

**Perfil do `apm`: o sistema para de derrubar o clock** (do porte do God of War, [jogos/god-of-war/runtime.md](../jogos/god-of-war/runtime.md)). O sistema reaplica o **perfil de desempenho** dele, e é isso que derruba um `clkrstSetClockRate`. Pedir um perfil oficial ao `apm` muda o que o próprio sistema reaplica:
- `apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, 0x92220008)` no portátil = CPU 1020 / **GPU 460,8** / memória 1331 MHz. O padrão é `0x92220007` (GPU 307,2). Devolva o padrão na saída. É o perfil que jogos comerciais pedem; não é overclock.
- O `clkrst` continua como reforço: o God of War confere a GPU a cada 15 quadros (~0,25 s) e reaplica se caiu.
- Na base, o sistema já dá GPU 768 e memória 1600.
- **Não use `ApmCpuBoostMode_FastLoad` durante o jogo:** ele sobe a CPU para 1785 MHz e **derruba a GPU para 76,8 MHz**.
- **A testar no GH:** os perfis do modo Normal não chegam à CPU de 1785 que pedimos. O próximo passo é listar no console os perfis que o `apm` aceita e combinar `apm` (para o sistema parar de derrubar) com `clkrst` (para a CPU).

Política diferente da nossa: o God of War voltou ao clock de fábrica na v1.1 e chegou a 30 fps no GoW II com a CPU a 1020 MHz, otimizando o runtime. Para nós, primeiro o máximo; o equilíbrio vem depois.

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

- **Tire o vsync da conta.** O God of War põe a espera da imagem da swapchain na fila (`dkQueueWaitFence`) entre dois carimbos e subtrai o intervalo. Contar o vsync como GPU fazia a geração de quadros pausar à toa.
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
