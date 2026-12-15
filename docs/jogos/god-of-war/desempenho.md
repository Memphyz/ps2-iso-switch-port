# Desempenho do God of War no Switch

## A luta das três hidras a 30 (2026-12-14)

O ataque em que as hidras menores arrastam a cabeça no chão enche a tela de água. O jogo seguia perto de 30, mas a tela mostrava de 20 a 24 quadros. Cena de teste: save logo antes da luta, vida infinita, Kratos parado no meio da arena, 1x + FXAA + FSR.

| Build | Quadros mostrados: média | Pior janela de 5 s | Quadros acima de 45 ms |
|---|---|---|---|
| antes | 20-24 | ~20 | não medido |
| [versões enxutas do shader do GS](renderer.md#versões-enxutas-do-shader-do-gs-2026-12-14) | 29,9 | 28,6 | ~7 em 160 s, de 48 a 240 ms |
| + [leitura antecipada do disco](../../guia/09-desempenho.md#o-cartão-sd-que-às-vezes-demora-200-ms) | 30,1 | 30,0 | 0 em 7 min |

A CPU não era o limite aqui (VU1 em 73-78%): a tela esperava a GPU. Um perfil da primeira luta, a cena mais pesada da VU1, mostrou que nenhum microprograma passa de 6% da thread. Reescrever um à mão não compensa. O PGO atual já foi treinado com a zona da hidra.

Partida do usuário com esta build, cerca de 18 min de jogo: 30,1 quadros mostrados de média, pior janela 29,0; ritmo do jogo 30,0, pior janela 27,2 (na entrada de um vídeo); 11 quadros acima de 45 ms, os piores (190 e 238 ms) depois do vídeo. É a versão instalada por NSP desde 2026-12-14, 13:37.

Ainda não medido com esta build: a primeira luta, onde o limite é a VU1 (28,4 de mínimo na versão anterior).

## O relógio do jogo atrasado (2026-12-13, tarde)

**Todas as medidas de fps do convés entre a criação da trava de 30 e esta correção estão limitadas pela trava, não pelo hardware.**

O relógio do EE (`EeScheduler`) soma os ciclos contados no código recompilado enquanto o jogo calcula. No Switch esses ciclos são menos que o tempo gasto, e nada recuperava a diferença. Os VBlanks são presos ao relógio real, mas `delayCurrent` conta a partir de agora. No convés o relógio andava a **0,747** do real:
- a trava de 30 fps (33,3 ms no relógio do jogo) durava 45 ms: 30 × 0,747 = **22,4 fps**, o número que nenhuma otimização mudava;
- o jogo, de passo variável pelo timer do EE, rodava a ~75% da velocidade;
- o IOP (som) segue o mesmo relógio.

Correção em `src/frame_cap.cpp`: no fim de cada quadro, `catchUpToHost` (do upstream, usada só nos vídeos) alcança o relógio real antes da trava. Relógio depois: 1,00.

| Convés | fps | relógio | VU1 (CPU) |
|---|---|---|---|
| antes | 21,5-22,5 | 0,72-0,75 | 80-83% |
| depois | 24,9-26,4 | 1,00 | 95-98% |

Como foi achado: `PS2X_GS_WORKER_TRACE=<s>` mostrou a VU1 e o EE um depois do outro, e não em paralelo; `GOW_THREAD_WATCH=1` mostrou o EE parado em `0x17A1D0` com espera externa, que só a trava usa. O ciclo impresso por ele, dividido pelo tempo, dá a razão dos relógios.

Na mesma função, o quadro pronto sai sem esperar o próximo VBlank (`GOW_FRAME_VBLANK=1` volta ao original): um quadro de 37 ms saía em 50.

**Armadilha:** voltar de um `--wrap` com `ctx->pc` ainda na entrada não é "chame de novo": `dispatchGuestBranch` entende como função terminada e segue. Sem isso a trava sumiu (490 fps na tela de morte). O retorno ao escalonador se faz com `delayCurrent(1)`.

## Microprogramas sem código nativo (2026-12-13, tarde)

**A hidra e o porão eram lentos porque parte da VU1 rodava no interpretador.** O código nativo da VU1 é gerado dos microprogramas capturados numa partida gravada, e a gravação do upstream só passa pelo convés. Nas outras zonas o jogo carrega microprogramas que ninguém capturou. No PC não se nota, porque o JIT x64 os compila na hora; no Switch não há JIT, e cada bloco sem código cai no interpretador exato, dezenas de vezes mais lento.

Como foi achado: `GOW_WARP=ATHN01D` + `GOW_GOD_MODE=1` (ver [zonas](#testar-qualquer-zona-sem-jogar)) levou ao trecho da hidra sem jogar, e o perfil (`GOW_NX_PROFILE=1`) mostrou ~20% da thread da VU1 em `stepInterpreted`, `execUpper` e `normalizeFmacResult`. No convés esses nomes não aparecem.

Correção: capturar todas as zonas no build do PC, com a janela escondida, uma partida por zona. `GOW_VU1_CAPTURE_MISSES=1` grava só a micromemória de um bloco que faltou. Só a `ATHN01D` trouxe 14 imagens novas.

Resultado: 106 de 107 zonas visitadas (a `ATHN01B` não chegou), 300 imagens no total. Os blocos foram a 4.380 e as regiões de 221 para 368. Na `ATHN01D`, 19,5 → 24-25 fps, sem interpretação e sem crash novo. O extrator do disco (`vu1_from_disc.py`) não ajuda: acha só 6 programas, porque o jogo monta os outros em tempo de execução.

Gravações de tarefas em 4 zonas (`GOW_VU1_TASK_RECORD`) conferem o código novo: 0 diferenças na `ATHN03C`, `PAND04C` e `ATHN05A`, e 5 em 1.003 na `ATHN01D`. Estas vêm do modo rápido da VU (`GOW_VU1_FAST=1`), que o upstream mediu na mesma proporção (23 em 4.000).

### Custo fixo por programa da VU1 (2026-12-13)

A `ATHN01D` roda ~32 mil programas da VU1 por segundo, com ~46% da thread fora do código das regiões. Mudanças:

| Custo | Mudança |
|---|---|
| OPMULA, OPMSUB, EFU simples, WAITP e RNEXT iam ao interpretador (~500 ciclos cada) | código nativo (`inline_ops` em `vu1_regions.py`; os blocos também passam por ele, com `--blocks`) |
| troca de microcódigo (260/s, ~300 mil ciclos cada) | compara 64 bytes por vez e só visita os slots alterados; slots de região preenchidos sob demanda |
| flags MAC com três buscas em tabela | uma soma horizontal em NEON |
| anel do GS fora do L2, com campos disputados pelas duas threads | `gs-ring-cache.patch` |
| trava das variáveis `static` locais | `-fno-threadsafe-statics` em `ps2_vu1_core.cpp` e `ps2_vif1_interpreter.cpp` |

Bancada no PC: 6 a 15% mais rápida. Sobram 1 ou 2 diferenças por 1.024 tarefas, porque OPMULA/OPMSUB deixam de marcar underflow, como as outras contas nativas do upstream. Nesses casos os pacotes, a memória de dados e os registradores vetoriais são idênticos.

No Switch, com o PGO treinado de novo (`ATHN01D`, navio, `ATHN03C`, `PAND04C`): hidra antes do vídeo 24,7 → 26,8 fps. Depois do vídeo não mudou (~24), porque ali o limite era outro: a seção seguinte.

### Troca de canais refeita a cada quadro (2026-12-13)

**Na hidra depois do vídeo, 42% da thread do OpenGL (~16 ms por quadro) ia para `tryShuffle`.** Ela reconhece os sprites que trocam canais de cor (um alvo de 32 bits visto como 16) e divide cada um em blocos de 8x8, com a mesma conta em todo quadro. A lista de vértices crescia do zero a cada sprite, e devolver os blocos intermediários ao newlib custava 32% da thread: o `_free_r` percorre uma lista encadeada para achar o lugar de blocos médios e grandes.

Como foi achado: perfil da cena (`GOW_NX_PROFILE=1`) e a soma das amostras que passam pela função, não só das que param nela.

Correção: `gs-shuffle-cache.patch` guarda os vértices por chave (retângulo, deslocamento, formatos e endereços dos dois alvos). O que é desenhado não muda. Resultado na mesma cena, com o estágio do GS no núcleo 3: 22-25 → 27-28 fps, e a thread do OpenGL caiu de ~82% para ~56%. O limite volta a ser a VU1 (99%).

O patch mantém o número de linhas do arquivo, para não invalidar o perfil do PGO das funções abaixo dele (o GCC confere a linha de cada função).

### Testar qualquer zona sem jogar

| Variável | Efeito |
|---|---|
| `GOW_WARP=<zona>` | 0,5 s depois de o jogo começar, usa o salto de fase do próprio jogo. As zonas são os nomes dos WAD do `GODOFWAR.TOC` (108). Uma por partida |
| `GOW_WARP_STAY=<s>` | quanto ficar na zona |
| `GOW_GOD_MODE=1` | vida sempre cheia |

Navio: `ATHN01A`/`B` início, `ATHN01C` escadas abaixo do convés, `ATHN01D` convés com o altar e a hidra, `ATHN01E` convés superior, que leva à luta das três hidras. Funciona igual no PC e no Switch.

## Fechamento da VU1 no convés (2026-12-13, tarde)

| Build | Trecho pesado do convés | Resto do convés |
|---|---|---|
| relógio corrigido | 24,9-26,4 | - |
| trava corrigida + PGO retreinado com as regiões | ~26,3 (VU1 99%) | 30 |
| + saída enxuta das regiões, trava do GIF, pré-carga do anel | ~28,3 (VU1 99%) | 30 (VU1 68%) |

- **Saída enxuta da região** (`vu1n-regions.patch`): só grava flags e histórico que ainda podem ser vistos. Bancada: 21,89 → 20,72 ms, 0 diferenças em 1.024 tarefas.
- **`gif-arbiter-fast-path.patch`**: um XGKICK sem fila toma uma trava, e não quatro.
- **Pré-carga do anel do GS**: o anel (8 MB) é maior que o L2, e a publicação esperava as escritas chegarem à RAM. Substituída depois por `gs-ring-cache.patch` ([abaixo](#custo-fixo-por-programa-da-vu1-2026-12-13)).

Becos sem saída: deixar de fora as regiões de entradas curtas (20,74 contra 20,72 ms); guardar o estado da divisão em variáveis locais da região (20,67 contra 20,56 ms).

## Caminho de malhas do GS (2026-12-13)

O plano previa agrupar desenhos, mas o convés tem só ~137 lotes por quadro. O custo estava nos dados: ~83 mil triângulos, 250 mil vértices, 16 MB por quadro. `patches/gs-mesh-path.patch` converte laços inteiros de triângulos dos pacotes GIF em vértices de 32 bytes com índices, sem passar por `vertexKick` e sem repetir vértices. O que não se encaixa segue o caminho antigo, em ordem.

- **Conferência** (`GOW_GS_MESH_CHECK=1` roda os dois caminhos e compara): 109.669.792 triângulos, 0 diferenças.
- **Worker GL:** de 75% para 46% de um núcleo; `gs_ms` de ~4.400 para ~1.760 por 5 s.
- `GOW_GS_MESH=0` desliga. `GOW_GS_BATCH_STATS=1` mostra os contadores (custa fps: não meça com ele).
- deko3d (parte 3 do plano) não se justifica hoje: o driver GL é ~4 ms por quadro.

## Pacote de 2026-12-13: tudo de uma vez, medido uma vez

O método que funcionou: aplicar tudo o que se sustenta pela análise e medir uma vez no fim, em vez de A/B por item. A/B de mudanças de poucos % no console custa ~40 min cada, e a variação entre partidas (5-8%) engole o sinal.

| Item | O que é | Onde |
|---|---|---|
| Cache de estado GL | pula uniform, programa, blend, profundidade, framebuffer e `glTexParameteri` repetidos; `glGetError` devolve 0 | `src/gl_state_cache.cpp` |
| Encadeamento inline da VU1 | a passagem entre dois blocos de tempo ocioso, sem flags, tail nem escalar, feita dentro do próprio bloco gerado; o resto vai a `chainFull` | `patches/vu1n-inline-chain.patch` |
| `musttail` do GCC 15+ | profundidade do encadeamento 64 → 4096 (o GCC já fazia a chamada final; o ganho é a profundidade) | `patches/vu1n-gcc-musttail.patch` |
| Núcleos pelo uso real | `1:1:2,2:2:5,3:2:5,4:0:5,5:0:5`: VU1 sozinha no núcleo 1; EE e áudio no 0; worker GL e estágio GS no 2 | `gow_nx_startup.cpp` |
| Trava em 30 | atraso no relógio do EE na entrada da espera de quadro (`0x17A1D0`); passo de tempo variável, sem câmera lenta | `src/frame_cap.cpp`, `GOW_FRAME_CAP` |
| Áudio | velocidade de reprodução que muda devagar (sem vibrato na música), alvo 150 ms | `src/audio_jitter.cpp` |
| Clocks | CPU pede 1963,5 MHz (topo da tabela, tensão de fábrica), depois 1785; sem kip de overclock o console concede 1785 | `gow_nx_startup.cpp` |

**O que decidiu a divisão dos núcleos** foi o tempo real de CPU por thread (`GOW_NX_BUSY=1`, `svcGetInfo(ThreadTickCount)`), não o profiler nem os `*_ms` do runtime, que contam espera por núcleo. No navio, antes: VU1 88%, worker GL 57%, EE 45%, estágio GS 35%, principal 17%. A VU1 e o EE dividiam o núcleo 1 (núcleos 1 e 2 a ~190%) com o núcleo 0 pela metade. Depois: a VU1 a 95% no núcleo dela, o único teto.

| Cena | início da noite | pacote completo |
|---|---|---|
| Convés do navio | ~16-17 fps | **21-25 fps** |
| Luta da hidra (porão) | 6-12 fps | **~16 fps** |

**Com 1963,5 MHz (kip de OC) e o PGO novo**, medido em 2026-12-13 de manhã: convés ~22 fps (19-25), hidra ~17,5 (16,5-20). O sys-clk não registrou queda de clock durante a partida. Na hidra os três núcleos estão quase cheios: VU1 80-95% no núcleo 1; worker GL ~72%, estágio GS ~45%, EE 43-52% e principal ~17% nos núcleos 0 e 2. Para chegar a 30 falta ~1,7x, e aliviar só a VU1 não basta: o lado do GS/GL também precisa cair.

**Becos sem saída da noite:**
- Reduzir sombra e partículas pelos endereços do estudo do upstream (`docs/research/pr26`, `0x29F6B0`, `0x29F6E0`, `0x29F6EC`): **os endereços estão errados**. No executável USA original ali há uma tabela de inteiros de 16 bits, não os floats citados. A conferência do valor original em `frame_cap.cpp` impediu a gravação, então nenhum efeito foi reduzido.
- Log ao vivo pela rede (`GOW_LOG_HOST`) em partida longa: em 2026-12-13 o Wi-Fi do console caiu, o log parou no meio de uma linha e o som parou por volta do mesmo minuto, com o jogo ainda desenhando. Suspeita, não provada: o `printf` do áudio travado no envio TCP. O log no SD, por sua vez, só tinha os primeiros 2,9 KB depois de a partida fechar.
- Prioridade maior para a VU1 (`NX_THREAD_PRIO=1:2b`): a VU1 gira à espera de pacotes, segurou o núcleo do EE e deixou o áudio mudo por segundos. Fora.
- Áudio no núcleo 2 com o worker GL e o estágio GS (65% + 55%): fila do som sem dados, buracos. Foi para o núcleo 0.
- Overclock acima de 1963,5 MHz: exige tensão maior (calor, desgaste). Fora, por decisão do usuário.
- O profiler apontou "45% em `chain`"; o modelo de tempo em si (`walkHistory`, `blockTiming`) é pouco, porque o upstream já tem memo (99% de acerto) e atalho para laços. O custo é a passagem entre blocos em si, por isso o encadeamento inline.

## Plano da reestruturação (decidido em 2026-12-13)

Tudo num projeto só, com uma medição de fps no jogo, no fim; cada parte tem conferência automática própria.

1. **VU1 em regiões** (fusão de blocos). Parada: se o replay (`gow_vu1_tasks`) não ficar 35% mais rápido em 2 dias, a hidra a 30 não é viável por aqui.
2. **Lotes de desenho** acima da API gráfica, para servir ao OpenGL e ao deko3d.
3. **deko3d** no lugar do OpenGL, só se o perfil mostrar que o driver GL é a maior parte do worker GL (72% de um núcleo na hidra).

**Por que as regiões devem render.** Código ARM dos 2.821 blocos na variante usada pelo jogo (`VU1N_FAST`), contado por `objdump` (contagem estática, não ponderada pela execução): 243 instruções por bloco médio de 9,2 pares. O ajuste linear dá **~120 fixas por bloco** e 13,4 por par. As fixas são a saída `chain` (histórico, anel de flags, relógio, salto), e cada par ainda lê e grava o estado na memória.

**Por que são possíveis.** Os destinos são quase todos constantes:

| Saída do bloco | Blocos |
|---|---|
| destino constante | 2.549 |
| laço para si mesmo | 178 |
| lê flags de antes do bloco (77 no total: 63 constantes, 14 laços) | 77 |
| com XGKICK | 14 (5 terminam o programa) |
| termina o programa, sem XGKICK | 3 |

**Desenho.** Uma região é um grupo de blocos da mesma imagem de microcódigo, ligados por destinos constantes, numa função só:
- passagem interna vira `goto`; os registradores VF/VI/ACC podem ficar em registradores do ARM;
- a duração de cada bloco é conhecida (`idleEnd`): o relógio soma constantes e o limite de ciclos é conferido uma vez por volta do laço;
- histórico e anel de flags só são escritos na saída da região, com os últimos blocos que ainda podem estar em voo;
- blocos que leem flags de fora ficam fora das regiões na primeira versão;
- uma região só vale se todos os blocos dela tiverem a chave esperada (pc + palavras), e trocar o microcódigo de qualquer um a invalida.

**Conferência:** `--replay tasks.bin` compara o resultado das 1.024 tarefas gravadas com o correto.

### Resultado das regiões (2026-12-13)

Replay no console, modo rápido, CPU a 1785 MHz, um interpretador só para todas as tarefas (`VU1_SHARED=1`: o microcódigo troca entre elas, como no jogo). **Zero divergências** em todas as linhas.

| Versão | 1.024 tarefas |
|---|---|
| sem regiões | 36,05 ms |
| regiões nos trechos conectados | 25,96 ms |
| + atalho de tempo para blocos que leem Q/P | **22,73 ms** (−37%, 1,59×): o critério de 35% passou |

É ganho na VU1, não em fps: o fps só se mede no jogo, no fim do projeto.

Como ficou: `switch/gow/tools/vu1_regions.py` (gerador), `switch/gow/patches/vu1n-regions.patch` (runtime), `GOW_VU1N_REGION_DIR` no CMake. `GOW_VU1N_REGIONS=0` desliga.

O que se aprendeu, e mudou o desenho acima:
- **O jogo troca peças do microcódigo.** 0x0000-0x27FF é quase fixo; 0x2800-0x3FFF tem dezenas de versões, em combinações novas a cada cena (nenhuma das 112 imagens das tarefas estava nas 106 capturadas). Região que mistura as duas partes quase nunca ativa. Por isso uma região só junta blocos que **sempre aparecem juntos** nas imagens.
- **Há saltos por registrador (JR), e muitos:** a tabela acima ("nenhum salto dinâmico") estava errada. Com os destinos observados (`dyn.txt`) a cobertura possível foi de 76% para 94%. Um destino fora da lista só sai da região.
- **Juntar só laços não basta** (75% dos blocos executados); trechos conectados, com EFU e XGKICK dentro, chegam a 98%.
- **Bloco que lê flags e Q refazia toda a linha do tempo a cada volta** (~750 ciclos num laço de 13 pares): o atalho do upstream excluía quem lê Q. A espera da divisão entrou na chave do atalho (`scalarKey`).
- Trocar de microcódigo refazia a análise de cada bloco: a região guarda os blocos prontos.

Armadilhas da bancada:
- região só existe com `GOW_VU1_FAST=1`; sem ela o teste passa **sem exercitar nada**. Confira a contagem de blocos em regiões, não só `mismatches=0`.
- com o receptor de log ligado na porta 28771, a saída do `nxagent run -s` vai para o arquivo dele.
- o teste normal cria um interpretador por tarefa e não exercita a invalidação: use também `VU1_SHARED=1`.

## Onde está o gargalo (2026-12-12)

Números do navio (`to_ship.sh`, janelas depois de t=135 s) e da tela de título (`AB_SCENE=title`), CPU a 1785 MHz.

| Medida | Resultado |
|---|---|
| Navio, build com host copy | ~16 fps (média de 4 rodadas, 14,6 sem host copy) |
| Navio, **descartando todos os desenhos** (`PS2X_GS_DISCARD_DRAWS=1`) | **~15,5 fps**: o renderer não é o limite |
| VU1 descartando os desenhos | 99% das amostras fora de espera; `vu_ms` ~4.600 por 5 s |
| EE descartando os desenhos | 43% esperando a VU1 (`EeScheduler::processPendingEvents`) |
| Onde vai o tempo da VU1 | ~45% no despacho e no modelo de tempo por bloco (`chain` 33%, `finishBlockTiming` 7%, `walkHistory` 2,4%), o resto nos 282 blocos gerados. O maior bloco tem 3,1%; a região 0x2800-0x3dff soma ~38%, e a sombra (0x0c00-0x0dff), ~10% |

**Cuidado com os 99%:** o profiler conta como ocupada a thread pronta que espera núcleo ([09](../../guia/09-desempenho.md)). Pelo log do `nx_threads`, a VU1 (thread 1) e o EE (thread 5) preferiam os dois o núcleo 1, com máscara 1-2, e o worker GL (2) e o áudio (4) ficavam no núcleo 2. Parte dos 99% era a VU1 esperando o EE.

### Divisão dos núcleos

Testado só pelo `env.txt` (`NX_THREAD_CORES=<thread>:<núcleo>:<máscara>,...`, threads na ordem de criação: 1 VIF1/VU1, 2 worker GL, 3 estágio GS, 4 áudio, 5 EE/IOP). Tela de título, 2 rodadas cada:

| Divisão | fps |
|---|---|
| padrão (`3:0:7`: estágio GS livre nos 3 núcleos) | 33,5 |
| VU1 só no 1, EE e worker GL no 2, estágio e áudio no 0 (`1:1:2,5:2:4,2:2:4,3:0:1,4:0:1`) | 34,3 |
| VU1 só no 1, EE e áudio no 2, worker GL e estágio no 0 (`1:1:2,5:2:4,2:0:1,3:0:1,4:2:4`) | **35,0** |

**No navio, as duas pioraram** (3 rodadas cada): 14,0 com a padrão, contra 12,7 e 12,7. No navio, o worker GL é pesado (~70%), e no núcleo 0 ele disputa com o estágio do GS. A divisão padrão fica. Numa cena leve, como a tela de título, ganha quem isola a VU1; numa pesada, não sobra núcleo para isolar ninguém. Por isso a divisão de núcleos se mede na cena pesada.

### PGO

O perfil foi treinado com `pgo_train.sh 300`: 501 arquivos `.gcda`, 6,4 MB, numa partida até o navio. O build `use` precisou de `-fprofile-correction` ([09](../../guia/09-desempenho.md)).

| Cena | sem PGO | com PGO |
|---|---|---|
| Tela de título (`AB_SCENE=title ab_build.sh 3`) | 33,5 | **36,7** (+9,6%) |
| Navio (`ab_build.sh 4 30`, venceu as 4 rodadas) | 15,5 | **16,7** (+7,9%) |

O build do NSP é `build/gow-nx-rel`: PGO, com `GOW_FRAME_POINTER=OFF` (o executável cai de 47,4 para 42,3 MB).

## Áudio: estalos nas cenas pesadas

O usuário ouviu o som distorcido de vez em quando. `GOW_AUDIO_STATS=1` (contador do upstream em `sound_engine.cpp`) mostrou a causa no navio:
- até **6.500 amostras faltando por janela de 5 s** (~135 ms de silêncio em pedaços);
- nível do buffer indo de 1 a 12.000 amostras na mesma janela;
- reprodução até 5% mais rápida para alcançar o atraso, o que muda o tom.

O jogo gera som **em rajadas**: na média dá conta, mas o colchão de 100 ms do upstream não aguenta a pausa entre uma rajada e outra.

`switch/gow/src/audio_jitter.cpp` embrulha `IopSubsystem::drainAudio` (`-Wl,--wrap`) e põe entre o motor e o dispositivo um buffer adaptativo:
- puxa tudo o que o motor tem para um anel de 2 s;
- toca o anel a uma taxa que segue o nível (0,94× a 1,05×, alvo de 120 ms), suavizada para o tom não oscilar;
- se o anel secar, espera meio alvo antes de voltar: um silêncio só, em vez de uma fileira de estalos.

Resultado no navio: **um buraco em todo o teste**, no carregamento, contra buracos em quase toda janela pesada antes; a taxa varia de 1,01 a 1,04. `GOW_AUDIO_JITTER=0` volta ao do upstream, `GOW_AUDIO_TARGET_MS` muda o alvo e `GOW_AUDIO_JITTER_DIAG=1` mostra `silent/gaps/level/rate` a cada 5 s.

### Pesquisa de 2026-12-12 e decisão

Quatro pesquisas (deko3d, VU1 na GPU, conversão do GS na GPU e trabalhos parecidos), resumidas em [13-referencias.md](../../guia/13-referencias.md):
- **VU1 na GPU:** descartada. No Gitaroo, o caminho pela GPU não tira trabalho da CPU, e o shader exato precisa de fp64.
- **deko3d/dkgl:** o sms-switch tem o dkgl (MIT), que corta pela metade o custo do driver GL. Fica para depois que a VU1 deixar de ser o teto, porque com os desenhos descartados o jogo não acelera.
- **Renderer (conversão na GPU, lotes):** propostas concretas (sem `flushPending` em paleta e transferência que não se sobrepõem ao lote, cache de estado e UBO, vértice compacto). Ficam para quando o worker GL voltar a ser o limite.
- **VU1:** o caminho é cortar o custo por bloco e reescrever em nativo os programas mais pesados, com verificação pacote a pacote como o Gitaroo e o Ace Combat 5.

## Benchmark do VU1 (2026-12-11)

O maior custo do jogo recompilado é o VU1 rodando na CPU (no PC, ~19 ms por quadro em combate pesado, medido pelo autor do upstream). Antes do porte completo, ele foi medido isolado no console com a ferramenta de replay do upstream (`tools/test/vu1_tasks.cpp`, patch 37): tarefas reais do VU1, gravadas jogando, repetidas sem jogo, sem GPU e sem disco.

### Como foi medido

1. **Corpus, no PC.** A passada automática do pipeline (`-Stages optimize`, o script de controle de `games/gow1/game.toml`, que começa um jogo novo e luta no navio) com a gravação ligada:

   ```powershell
   $env:GOW_VU1_TASK_RECORD = "...\build\gow-pc\data\gow1\vu1-tasks\tasks.bin"
   $env:GOW_VU1_TASK_LIMIT = '1024'; $env:GOW_VU1_TASK_STRIDE = '64'; $env:GOW_VU1_TASK_DELAY = '60'
   powershell -ExecutionPolicy Bypass -File tools\pipeline\build.ps1 -Game gow1 -Stages optimize -BuildRoot C:\gow-build
   ```

   A mesma passada grava o microcódigo (106 imagens de 16 KB) e os módulos do IOP (8), e gera o C++ do VU1 em `C:\gow-build-clang\ps2xRuntime\vu1n_generado` (12 arquivos, 4,6 MB). O corpus tem 34 MB e é dado do jogo: fica só local.

2. **PC.** A ferramenta compilada à mão com o clang do pipeline, ligada às bibliotecas do build do PC (o alvo só existe no build de testes do upstream):

   ```sh
   cd build/gow-pc
   data/_tools/llvm-mingw-*/bin/clang++.exe -O3 -std=gnu++20 -march=x86-64-v2 -ffp-contract=off -fno-strict-aliasing -fwrapv \
     -DGRAPHICS_API_OPENGL_33 -DPLATFORM_DESKTOP -DPS2X_ENABLE_IOP_RPC_TRACE=0 -I<runtime>/include ... \
     tools/test/vu1_tasks.cpp -o ../vu1bench-pc/gow_vu1_tasks.exe -static <libs do C:\gow-build-clang> -lgdi32 -lopengl32 ...
   ../vu1bench-pc/gow_vu1_tasks.exe --replay data/gow1/vu1-tasks/tasks.bin hybrid 5
   ```

3. **Switch.** O alvo `gow_vu1_tasks_nro` de `switch/gow/` com `-DGOW_VU1N_DIR=/c/gow-build-clang/ps2xRuntime/vu1n_generado`. O corpus vai para `sdmc:/switch/gow/tasks.bin` e o NRO roda pelo nxagent:

   ```sh
   py nxagent/nxagent.py put build/gow-pc/data/gow1/vu1-tasks/tasks.bin /switch/gow/tasks.bin
   py nxagent/nxagent.py run -s --seconds 800 build/gow-nx-bench/gow_vu1_tasks.nro -- --replay sdmc:/switch/gow/tasks.bin hybrid 3
   ```

   O `--` antes das opções do NRO é necessário: sem ele, o argparse do nxagent as toma para si.

### Resultado

| Onde | Caminho do VU1 | Total das 1.024 tarefas (mediana quente) | Por tarefa |
|---|---|---|---|
| PC | JIT x64 em processo (`hybrid`) | 44,3 ms | 43 µs |
| PC | interpretador exato (`exact`) | 625,8 ms | 611 µs |
| **Switch, CPU 1785 MHz** | **C++ pré-compilado (`vu1n_*`), SSE via sse2neon** | **49,8 ms** | **49 µs** |

- **Correção:** 0 divergências nas 1.024 tarefas contra os digests gravados no PC. O teste sintético (`--fixture none 4`) dá `fixture_digest=00001dd5d8c7fc40` nos dois. Isso exige as flags do upstream (`-ffp-contract=off`, `-fwrapv`, `-fno-strict-aliasing`): sem `-ffp-contract=off`, o GCC do ARM funde multiplicação e soma em FMA, e o resultado deixa de ser o do PS2.
- **Velocidade:** no Switch, o VU1 pré-compilado fica só ~12% mais lento que o JIT do PC nesta máquina.
- **O que isso diz sobre 30 fps:** se o VU1 custa ~19 ms por quadro no PC em combate pesado, no Switch deve ficar por volta de 21 ms. Isso cabe nos 33 ms de um quadro a 30 fps, numa thread própria. É uma extrapolação: o número que vale é o do jogo rodando.

### O que custou no caminho

- **Sem saída pelo nxlink.** O NRO precisa chamar `socketInitializeDefault()` + `nxlinkStdio()` e pôr o stdout em buffer de linha. O replay escreve erros no stderr, que vai para o mesmo socket com `dup2`. Tudo isso fica em `switch/gow/src/nx_bench_clock.cpp`, no `userAppInit`.
- **Opções ignoradas.** O nxlink repete o nome do NRO como `argv[1]`, e o `main` do upstream esperava ali `--replay`. Sem a opção, ele saía com código 2 sem imprimir nada. O `userAppInit` remove esse argumento de `__system_argv`.
- **Crash do `hbloader` a cada saída** (`2347-0018`, User Break, em `/atmosphere/crash_reports`). A causa provável são threads do runtime que continuam rodando depois que o `main` retorna, enquanto o carregador libera o NRO. O `userAppExit` encerra o processo inteiro com `svcExitProcess()`, e o console volta para o HOME. Depois disso, nenhum relatório novo.

## Partida real e queda com o tempo (2026-12-13)

Partida jogada no console até a segunda hidra, com a build do cache de troca de canais (janelas de 5 s, sem menu, vídeo e carregamento): média de 28,2 fps; 38% das janelas em 29-30, 60% entre 25 e 29, 1% abaixo de 25 (mínimo 23). O jogo ficou aberto depois disso, parado no convés, e caiu até 14 fps. A causa e a correção estão em [09-desempenho](../../guia/09-desempenho.md#queda-lenta-com-o-tempo-lista-de-recursos-do-nouveau). A thread principal já estava em 45% na altura da hidra, então essa partida também foi medida com o defeito.

## Conferir um efeito quadro a quadro, PC e Switch (2026-12-13)

Relato: poucos pedaços voando quando algo quebra. O caixote do caminho de `ATHN03C` quebra igual nos dois: tábuas voam na poeira e ficam no chão. A parede de vigas cruzadas do porão (`ATHN01C`, no alto da escada, à esquerda do baú vermelho) é diferente: **também na versão de PC** os orbes aparecem e as vigas somem, sem poeira nem tábuas. Não é perda do porte para o Switch. Falta comparar com o jogo original para saber se é defeito do projeto base (o teste chegou ali pelo atalho de zona, mas quem jogou normalmente viu o mesmo).

Como repetir: `GOW_WARP=ATHN03C`, `GOW_PAD_TEST=1` e o roteiro em **quadros** (`f700:lup*42`), que exige `GOW_PERF_DIAG=1` e, no PC, `GOW_PERF_FRAME_PC=0x1837B8`. Em segundos (`g18`) o mesmo roteiro para em lugares diferentes a cada rodada. A foto do warp segura o jogo ~8 s no Switch: comece o roteiro depois dela.
