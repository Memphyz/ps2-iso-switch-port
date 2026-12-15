# God of War II: desempenho no Switch

Meta: 30 quadros por segundo nas cenas mais pesadas. Cena de referência, escolhida pelo usuário: **a luta do lado de fora contra o Colosso, no pátio da catapulta**.

Método: o mesmo do God of War I ([desempenho](../god-of-war/desempenho.md)). Juntar tudo o que já se sabe, aplicar de uma vez e medir uma vez só.

## Primeira partida no console (2026-12-14)

Executável com 201 das 256 capturas da VU1 e sem regiões.

| Trecho | fps do jogo | VU1 | Jogo (EE) | GS |
|---|---|---|---|---|
| Menu | 30 | 35-60% | 33% | 12% |
| Primeira luta | 14-19 | 90% | 50% | 26% |
| Pátio do Colosso | **7,6-9, por dois minutos** | 97% | 27% | 10% |
| Ao lado do altar, parado | 22,2 | 94% | - | 24% |

VU1 cheia com o GS quase parado é a assinatura de microprograma sem código nativo, o mesmo problema da hidra no primeiro jogo. **Lição:** não entregar para jogar um build sem todas as capturas.

## Com as 256 capturas e as regiões

395 regiões, 5.679 blocos. `sh switch/gow2/tools/try_env.sh` com `GOW_WARP`, relatório por `switch/gow2/tools/zone_report.py`. No salto o Kratos fica parado na entrada da área: os números dizem o custo do cenário, não o da luta.

| Cena | fps | Pior janela | VU1 |
|---|---|---|---|
| Primeira luta | 19-25 | 19,1 | 88% |
| `RHOD10`, sala dos soldados | 25-27 | 21,3 | 83-88% |
| `RHOD40` | 29,0 | 27,9 | 87% |
| `RHOD55` | 27,8 | 24,4 | 62% |
| `RHOD15`, `20`, `25`, `45`, `50` | 29,6-30 | 28,8 | 45-66% |

### Partida do usuário com a luta inteira do Colosso (2026-12-14, 16:58)

Disco original, mesmo executável, `GOW_PERF_DIAG`, `GOW_NX_PROFILE` e captura de programas ausentes ligados. CPU a 1963 MHz.

| Trecho (s desde o início) | fps | VU1 | Jogo (EE) | GS |
|---|---|---|---|---|
| 196-276 | 19,6-26,9 | 74-90% | 65-78% | 41-59% |
| 296-316 | 26,1-27,3 | 88% | 46-56% | 46-53% |
| 321-356 | 22,9-25,4 | 89% | 59-75% | 51-61% |
| 361-441 | 27,0-30,1 | 66-89% | 34-75% | 19-52% |

O log não diz a zona, então a divisão entre a primeira luta e o pátio não é certa. Nenhum trecho de luta ficou abaixo de 19,6 (antes: 7,6-9 no pátio). Nenhum programa novo foi gravado e o interpretador não passa de ~1% da VU1 em nenhuma janela: **as capturas cobrem a luta**. Os mesmos dois programas pesam nela toda (22-35% da VU1 na conta própria).

O `GOW_NX_PROFILE` não para na janela 11: grava uma a cada 20 s enquanto o jogo roda.

Hipótese descartada: entrada e saída das regiões (copiar os registradores) somam só ~4%. Dentro das regiões pesam o controle de tempo e de flags e a divisão (5,9%).

`switch/gow2/tools/region_hot.py` diz em que bloco cada região gasta. `r00d8_ab614ac6` (14,1% da VU1): dois terços no laço `0x0cd8`-`0x0d80`, o recorte de triângulos, um vértice por volta. `r0420_3289f402` (13,0%): 31% só em entrada e saída.

Quadros repetidos: não há. Na luta o jogo fez 24,0 quadros por segundo e a tela apresentou 24,1.

## Para onde vai o tempo (primeira luta e `RHOD10`)

`switch/gow2/tools/profile_symbols.py` soma as amostras pela função verdadeira (tabela de símbolos); o `profile_report.py` mostra só a ajuda embutida mais interna. Separe as janelas de jogo das de vídeo antes de somar.

**VU1 (98% ocupada):** 55% nas regiões, só 1,4% em blocos fora delas e nada no interpretador. O resto: saída de regiões (~10%), `UNPACK` (~6%), cópias (~4%), VIF1 (3%). `r00d8_ab614ac6` e `r0420_3289f402` somam 35% na conta inclusiva; no God of War I nenhum programa passava de 6%. O custo dentro deles é espalhado (a linha mais cara tem 0,3%).

**Jogo:** 12% em espera. `countPath2Finish` 5,4%, espera do quadro anterior em `0x186E08` 5%, IOP ~10%, `fesetround` 1,7%. No pátio do Colosso o EE gastou ~32 ms por quadro, quase os 33 disponíveis: resolvida a VU1, pode ser o próximo limite.

## Lote de otimizações

| Item | Origem |
|---|---|
| 256 capturas e regiões refeitas com os saltos observados | God of War I |
| PGO treinado na primeira luta e na `RHOD10`; sem frame pointer | God of War I |
| `zzzz-gow2-finish-scan.patch`: pula pacotes GIF cujo cabeçalho não tem registro A+D. Conferido com 400 mil cabeçalhos aleatórios | novo |
| `zzzz-gow2-arm-fpu-nearest.patch`: divisão e raiz do EE trocam o arredondamento no FPCR, sem `fesetround` | novo |
| `patches/gs-stage-spill.patch`: com a fila do GS cheia, os pacotes vão para um segundo anel de 8 MB já reservado, e a VU1 não espera | novo (a 1ª versão, com `malloc`, piorou o jogo: veja abaixo) |

Fila do GS: na luta do Colosso a VU1 passava ~3,4% do tempo parada em `waitSpace`, com o estágio do GS ocupado só 60%. A fila tem 768 KB por causa do L2 (`gs-ring-cache.patch`, feito para o God of War I), e as rajadas do II não cabem. Teste isolado no PC, com rajadas: 27,4 → 25,5 ms por quadro quando a fila enchia, igual quando não enchia; 660 mil pacotes em ordem, sem erro. Com a fila cheia o tempo todo não há ganho. Ainda não medido no console.

Os três novos valem também para o God of War I, que tem o mesmo código; lá só entram se o ganho medido aqui compensar.

### Armadilha: a primeira versão da fila usava `malloc`

Na partida do usuário (18h40), a versão que guardava o excesso com `malloc` derrubou áreas novas para 17–20 fps e o fim, antes do save, para **9–12 fps**. No perfil, o estágio do GS passava até 55% do tempo em `_free_r`, e a VU1 ~40% esperando a trava do alocador do newlib. O teste no PC não mostrou nada, porque o alocador de lá não tem esse problema. Com o segundo anel reservado na partida do jogo, sem `malloc`, a disputa sumiu.

| Partida (só o tempo jogado) | média | pior janela de 5 s | abaixo de 25 |
|---|---|---|---|
| Colosso, build antigo | 25,0 | 19,6 | 46% |
| Colosso e área seguinte, fila com `malloc` | 27,0 | 21,7 | 18% |
| a partir do save seguinte, fila com segundo anel | 29,2 | 18,7 | 5% |

As áreas são diferentes: a última linha **não** é comparação direta com o Colosso. As quedas que sobraram nela (18,7–22,6 e 24,1–26,2) vêm do lado do desenho (`gs_ms` ~90%, worker GL copiando e convertendo texturas), com a VU1 ~27% do tempo esperando espaço na fila.

## A VU1 pode ser dividida em dois núcleos? (2026-12-14)

Teste no PC, com o interpretador exato: 1.024 tarefas **seguidas** (`GOW_VU1_TASK_STRIDE=1`) da primeira área. Para cada uma, trocar por lixo o que as anteriores deixaram e ver se os pacotes do `XGKICK` mudam. Código em `switch/gow2/tools/vu1_split/` (diferenças sobre a bancada de `build/vu1dev`).

- **Registradores: nenhuma dependência** (VF, VI, ACC, Q, clip e MAC), nem nas 1.024 seguidas, nem nas 1.024 salteadas do Colosso (97 imagens de microcódigo).
- **Memória escrita por programas anteriores: de 0 a 2 qwords por tarefa**, sempre em 4 endereços (`0xF6`, `0x24B`, `0x13B`, `0x290`), os mesmos dos dois buffers do `TOP`. Dois são modelo de GIF tag, de que o programa só reescreve parte. Os outros dois ainda não foram explicados.
- **Mais quatro cenas** (`RHOD10`, `RHOD40`, `RHOD55`, `PAL30`, de 6 a 12 imagens cada): 1 a 2% das tarefas dependem **de verdade** da anterior (VI 11 e 13, 8 qwords em `0x235`–`0x321`), sempre a entrada `0x18` de um mesmo programa. Dividir exigiria uma lista do que pode correr separado.
- **Armadilha da gravação:** com `GOW_VU1_TASK_DELAY` curto, o corpus pega o vídeo ou o carregamento: uma imagem só, `kick=240`, e zero dependências. Confira as imagens e o tamanho dos pacotes antes de acreditar num resultado limpo.
- **Por que não foi feito:** com `GOW_NX_BUSY=1` no console (2026-12-14, `RHOD10`), o núcleo 1 tem a VU1 a 98%, e os núcleos 0 e 2 somam 188% de 200% (EE 58%, worker GL 67%, estágio GS 52%, principal 11%). Não sobra núcleo para a segunda metade da VU1.

## Texturas guardadas pelo conteúdo e resolução dinâmica (2026-12-14)

`patches/gs-texture-park-live-scale.patch` e `src/dynamic_scale.cpp`.

- **Texturas:** o jogo passa muitas texturas pelos mesmos endereços do GS, e cada troca reconvertia a nova por cima da velha (`ReadIndexRun` + `TexSubImage2D`, ~20% do worker GL no Colosso). A imagem velha agora fica guardada pelo hash do conteúdo, que o upstream já calculava (`textureSourceUnchanged`), e volta quando os mesmos bytes voltam. Limite: `GOW_GS_TEXPARK=<MB>` (32; 0 desliga). Cheio, o mais antigo do mesmo tamanho é reaproveitado, sem alocar. No PC, 59% das conversões sumiram, e com 64 ou 112 MB nada muda. No Switch, ~80% (1.200 reaproveitadas para 300 conversões a cada 5 s).
- **Resolução:** `setScale` refaz cada alvo no tamanho novo, com `glBlitFramebuffer` da cor (linear) e de cada profundidade (nearest). O degrau é escolhido a cada quadro pelo `gow_dynamic_scale`: sobe depois de 1 s a 30 com a GPU em dia (`gow_gs_newest_frame_done`, o marcador do readback) e volta a 1x em 0,5 s. Se cair em menos de 10 s, a espera dobra (3 s até 60 s). `GOW_DYN_SCALE=1,1.25,1.5` (`0` desliga). No PC, `GOW_GS_SCALE_FLIP=<escala>:<quadros>` alterna as duas escalas para testar.
- **Medido no console (lutas de `RHOD10`/`RHOD40`):** a 1,25x a GPU atrasa em 10 a 14 de 15 quadros, e ele volta a 1x. Nas lutas, fica quase sempre em 1x. Nenhuma troca derrubou o fps abaixo de 29,6 na janela de 5 s.


## Comparação com o God of War I

Arquivos de `switch/gow/src` que o II não tem: `mpeg_delogo.cpp` (logotipo de um disco legendado, não se aplica), `pool_reserve.cpp` e `stale_listener_guard.cpp` (travamento ao descarregar uma fase).

- O alocador de blocos do II é `0x14AE10`, igual ao `0x13DA10` com outros deslocamentos (`livres` +4, tamanho +0x10, crescimento +0x16), e tem 181 chamadores. A reserva extra do I ficava em `0x80000`-`0xA0000`, que no II guarda as pilhas de interrupção. `src/pool_watch.cpp` só avisa no log (`[pools] empty`).
- A lista de avisos de fase (`0x17ED88`) não tem função gêmea no II.

`switch/gow2/tools/find_twin.py <endereços>` procura no II as funções do I, instrução por instrução.

A base `gow-native-pc` foi conferida em 2026-12-14: `3ee49ad` (v0.6.1) ainda é a versão mais recente.

## Última rodada na VU1: o enxugamento das regiões não ganha (2026-12-14)

A ideia: tirar das regiões geradas (`vu1_regions.py`) a anotação que quase nunca é lida, ou seja, o registro de cada bloco (`f.blk`), os sinais das contas guardados para depois (`VU1RMac`) e as conferências de parada e de confirmação em cada aresta (`regionStop`, `regionCommitDue`). Pelo perfil do console, parecia uns 15% da VU1.

**Bancada no PC** (`build/gow2-test/vb/`): o replay de tarefas do upstream (`replayTasks`, com o digest de cada tarefa impresso) ligado aos blocos de `build/gow2-vu1n` e às regiões, compilado com o clang do pipeline. São 1.024 tarefas seguidas de `RHOD10`, `RHOD40`, `PAL30` e uma amostra espaçada de Rodes, cerca de 6 ms cada conjunto (regiões desligadas: ~7,8 ms).

**Limite superior, medido apagando as linhas** (o resultado fica errado, só a velocidade conta), mínimo de 3 corridas com 15 repetições:

| Variante | `RHOD10` | `PAL30` |
|---|---|---|
| como está | 6,04 ms | 5,63 ms |
| sem `VU1RMac` | 5,69 ms | 6,22 ms |
| sem as conferências por aresta | 6,35 ms | 5,83 ms |

Nem apagando tudo a diferença sai do ruído (±6%), então nada foi mudado. O custo da VU1 está na conta em si e na saída das regiões (`regionLeave` + `regionFlushFlags`, ~7% no console), no `unpack` do VIF1 (~7,5%) e na fila do GS (~7%). Não está no corpo do laço. **Por que o perfil enganou:** a amostra cai na instrução que espera a memória, e essas linhas ficam ao lado das contas que realmente demoram.

## Versão definitiva (2026-12-14)

`build/gow2-test/gow-dyn.elf`, instalada como NSP. Tem a fila do GS com o segundo anel, as texturas guardadas pelo conteúdo, a resolução dinâmica e o PGO. Medida jogando (sessão 6, 8 min com lutas): **28,1 de média em jogo**, pior janela de 5 s 20,2, 14% das janelas abaixo de 25. Nas lutas a resolução fica em 1x, e nas partes leves sobe para 1,25x ou 1,5x. O `env.txt` foi limpo, sem diagnóstico nem log. A cópia do de testes está em `build/gow2-test/env-play3.txt`.

