# Ghost Rider no Switch

A primeira versão abriu e chegou à fase, com três queixas: imagens piscando, poucos quadros e som "estourado". Eram defeitos diferentes, e quase todos só aparecem neste jogo.

| Medida na primeira fase | Primeira versão | Agora |
|---|---|---|
| Quadros por segundo, parado | 10 a 19 | 30 (limite) |
| Quadros por segundo, lutando | não medido | ~24, limitado pelo EE |
| Estalos no som (5 s de gravação no PC) | 330 | 0 |
| Falhas na fila de áudio | constantes | 0 |

## O jogo esperava o vídeo a cada passo

O EE passava 68% do tempo esperando a fila do GS. O RenderWare lê `VIF1_STAT` e `GIF_STAT` e escreve `GIF_MODE` em volta de cada textura; cada acesso esvaziava a fila inteira. `patches/zz-gr-pipelined.patch` responde sem esperar, porque os envios já são copiados e entram em ordem. `0x2456E0` (`sceGsSyncPath`) virou uma função que não espera. O atraso fica limitado a um quadro: `0x244788` espera o fim do quadro anterior.

`GOW_GS_PIPELINED` é uma soma de partes, para isolar defeitos: 1 `VIF1_STAT`, 2 `GIF_STAT`, 4 `GIF_MODE`, 8 registradores de tela, 16 espera do quadro anterior, 32 FINISH imediato, 64 `sceGsSyncPath`, 128 escritas na FIFO da VIF1.

A mesma função acerta o relógio do jogo com o real (`GOW_CLOCK_CATCHUP`) e limita a 30 quadros (`GOW_FRAME_CAP`). Sem o acerto, o jogo e o som andam em câmera lenta.

A trava do OpenGL (`gl_lock.cpp`) acordava quem esperava a cada chamada, sem poder entregar a vez: quase metade do tempo de duas threads. Agora quem espera dorme até a vez poder mudar.

## As cinco piscadas

| O que se via | Causa | Correção |
|---|---|---|
| blocos de uma cor só em telas com textura | o cache de texturas (`gs-texture-park-live-scale.patch`) devolvia a imagem a um endereço novo sem preencher o tamanho, que ficava 0 | `zz-gr-texpark-size.patch` |
| quadros pela metade (sem personagem, lava por cima do chão) | a troca era anunciada na hora do jogo, com o desenho ainda na fila; e o pedido de exibição era montado e enfileirado sob travas separadas | a troca vai como marca na fila (`gsDisplayStore(8, 0)`); pedido e envio sob a mesma trava |
| partes do HUD e do chão | o `sceGsPutDispEnv` nativo escrevia os registradores fora da fila e a escrita seguinte repunha os antigos: o circuito 2 ficava num buffer só, e onde a imagem tem transparência aparecia o quadro velho | `putDispEnv` em `ghostrider_overrides.cpp`; os dois circuitos mostram o mesmo buffer |
| tela tremendo 1 linha | o jogo desloca a imagem conforme o campo (`CSR.FIELD`), para TV entrelaçada | o tratador `0x2F3C28` recebe sempre o mesmo campo |
| tela de carregamento alternando com fundo preto | a resolução dinâmica refazia os buffers e perdia um fundo desenhado uma vez só | `GOW_DYN_SCALE=0`. A causa dentro de `setScale` não foi achada |

## O som estourado

O RenderWare Audio move todo volume com **rampas** do SPU2 (bit 15 do volume) e lê `VOLX` para saber onde a rampa está. O motor de som não fazia rampa: ia direto ao volume máximo ou a zero. O driver via o alvo passado, mandava voltar, e o som ligava e desligava no máximo 94 vezes por segundo. `zzzz-gr-volsweep.patch` faz a rampa passo a passo. Afeta também o PC.

**Contador que engana:** `missing` do `[audio-stats]` fica em ~75% com o som perfeito, porque o amortecedor do Switch pede 4096 amostras só para esvaziar a fila. Use `GOW_AUDIO_JITTER_DIAG=1` (`silent`, `gaps`). E contar amostras não diz se o som está certo: procure saltos na onda da gravação (`GOW_AUDIO_RAW`).

## HUD e paredes distorcidos conforme a câmera

O quarto vértice de cada quadrado saía com a coordenada errada, e o erro mudava com a câmera. A causa é o registrador `Q` da VU1: o resultado de um `DIV` só aparece 7 ciclos depois (`RSQRT`, 13), e enquanto isso quem lê recebe o quociente **anterior**. O gerador de blocos do upstream escrevia na hora, o que só serve a programas que usam `WAITQ`, como os do God of War. Os laços do RenderWare contam com o atraso: 187 divisões, em 89 dos 90 programas.

Correção: `delayed_q` em `tools/vu1_regions.py` (blocos e regiões) e `patches/zz-gr-vu-delayed-q.patch` (o atraso que cruza a fronteira de um bloco).

- `tools/vudis.py <imagem de 16 KB> <início> <fim>` desmonta um programa da VU1.
- **O PC não refaz os blocos quando o gerador muda.** Apague `vu1n*` em `C:\gr-build-clang\ps2xRuntime\vu1n_generado` antes de compilar, e rode com `GOW_VU1N_X64=0`: o JIT x64 do PC ainda tem o defeito.

## As lutas a 17 a 23 quadros: o perfil contra o palpite

O palpite era "o processador do PS2 está no limite", e estava errado. O perfil por amostragem de uma luta inteira mostrou quatro custos, todos no caminho do vídeo:

| Onde | Tempo | Causa | Correção |
|---|---|---|---|
| thread de OpenGL | 45% | o nouveau cria a memória de cada textura nova (`nvMapCreate` e o mapeamento na GPU) | `src/nx_bo.cpp`: as memórias soltas ficam guardadas e voltam a ser usadas |
| thread de OpenGL | 12% | cada envio percorria todas as texturas conhecidas (3 mil) para invalidar as atingidas | índice por página da memória do GS |
| thread de OpenGL | (parte dos 45%) | a mesma imagem era decodificada de novo até 460 vezes por segundo | três mudanças no cache, abaixo |
| EE | 68% parado | `0x2F36B8` escreve códigos na FIFO da VIF1 entre duas texturas, e a escrita esvaziava a fila | a escrita entra na fila (`GOW_GS_PIPELINED`, parte 128) |

O cache de texturas (`patches/zzz-gr-texture-cost.patch`) refazia imagens que já tinha:

1. **O hash cobria páginas inteiras.** Texturas pequenas dividem a página, e um envio ao lado fazia a imagem parecer nova. Agora ele cobre só os blocos da imagem, na ordem da figura, e por isso também vale em outro endereço.
2. **A imagem procurada estava com outra entrada.** O jogo põe a mesma textura em endereços diferentes; a imagem ficava presa à entrada antiga, já inválida. Agora ela é achada pelo conteúdo e passa de uma entrada para a outra.
3. **Paletas pela cor**, não pela CLUT inteira, da qual uma textura de 4 bits lê só 16 cores.

Medido no PC na mesma luta: de 1.200 a 2.300 decodificações a cada 5 segundos para 14 a 42.

O Mesa também criava cada textura duas vezes: uma com um nível e outra, no primeiro desenho, com todos os mipmaps. `GL_TEXTURE_MAX_LEVEL = 0` evita a segunda.

## O resto do jogo era mais lento que a primeira fase (2026-12-17)

A primeira fase chegou a 30 quadros e o resto não: a moto, os chefes e as fases finais ficavam entre 20 e 25. Dez partes do jogo, abertas direto (veja [Abrir qualquer fase](#abrir-qualquer-fase)), mostraram três causas.

### Microprogramas da VU1 sem código nativo

Nas fases de moto e nos chefes a thread da VU1 ficava a 95–99%, com 60 a 80% desse tempo no interpretador. A receita herdada do `ghost-rider-pc` monta as imagens dos programas da primeira fase; a moto e os chefes usam outros 21, que nunca tinham sido vistos.

**Não é preciso jogar para achar os programas.** Todo o microcódigo está no executável, dentro de listas de DMA, como códigos `MPG` da VIF em sequência. `tools/vu1_programs.py` percorre o arquivo, junta os códigos seguidos e grava cada programa:

| | Antes | Depois |
|---|---|---|
| Programas da VU1 | parte, montada por receita | 66, todos |
| Programas da VU0 | nenhum | 8 |
| Blocos nativos | 4.056 | ~14.600 |
| Regiões nativas | 161 | 598 |

`--check <capturas>` confere: cada uma das 21 imagens capturadas no console contém um dos programas extraídos, inteiro.

### A VU0 também era interpretada

Nas lutas contra vários inimigos (`2B_1_A`), 35 a 40% da thread do jogo era o interpretador da VU0, incluindo `long double` de 128 bits, que no AArch64 é feito por software. Os 8 programas de até 4 KB passaram a usar o mesmo gerador da VU1.

- `GOW_VU0_NATIVE=0` desliga; `GOW_VU0_VERIFY=1` refaz 1 execução em 16 no interpretador exato e compara (`[vu0-verify]` no log).

### Desenhos demais

No último chefe (`5_Boss`) quem limitava era a thread de OpenGL, a 92%: o custo se espalha pelo Mesa porque há desenhos demais, não por um ponto quente. Cada carga de paleta e cada `TEXFLUSH` encerrava o lote de triângulos, mesmo sem tocar no que ele lia. Agora só encerra quando a memória atingida está em uso pelo lote (`GOW_GS_LAZY_FLUSH=0` volta ao antigo). `GOW_GS_BATCH_STATS=1` mostra por que cada lote terminou.

### A mesma malha duas vezes, pedaço por pedaço

`GOW_GS_BATCH_STATS=1` mostrou que 99% dos lotes do `5_Boss` terminavam trocando mistura, textura e paleta ao mesmo tempo. A sequência de um quadro (`GOW_GS_MESH=0 GOW_GS_HW_DUMPALL=1 GOW_GS_HW_DUMPAT=<s>` no PC) explica: o RenderWare manda cada pedaço de ~60 vértices de uma malha com brilho **duas vezes seguidas**, uma base opaca e um brilho somado por cima, cada um com a própria textura e paleta. Base, brilho, base, brilho. E a base ainda vale dois desenhos, por causa do teste de alfa com `AFAIL = FB_ONLY` (quem falha grava a cor e não o Z).

`submitMesh` guarda as bases de uma malha de um lado e os brilhos do outro, e desenha cada grupo de uma vez. O quadro gravado cai de **1.048 para ~330 desenhos** (`build/gr-tools/pairsim.py` faz a conta sobre o log).

Por que a imagem é a mesma:

- As duas passadas testam o Z com `GEQUAL` e o gravam. Com todas as bases prontas, só o brilho do pedaço mais próximo ainda passa (Z igual), que é o resultado da ordem original.
- O teste de alfa da base é dispensado quando há brilho: ele só impedia a gravação do Z, e o brilho sobre os mesmos triângulos grava esse Z de qualquer forma. Se a base não tiver brilho, ela é desenhada como antes.
- Só entram pares com os mesmos triângulos nas mesmas posições (comparados byte a byte), mesmo alvo, mesmo recorte, sem máscara, e sem ler o próprio alvo como textura.

Cada grupo guarda a paleta com que veio, então a carga de paleta entre um pedaço e outro não encerra mais nada. E como o jogo recarrega as mesmas poucas paletas em cada pedaço, `GSTextureStore::LoadClut` compara 1 KB com a última carga daquele endereço em vez de separar e somar as 256 cores. `GOW_GS_PAIR=0` desliga a junção.

Na primeira tentativa sobraram ~900 lotes por quadro no chefe. As paletas das últimas fases ficam logo depois do Z na memória de vídeo, e `pendingWrites` supunha alvos de 512 linhas de 32 bits. Com o tamanho real (as linhas do recorte e o formato do Z, de 16 bits), a carga de paleta deixou de parecer uma escrita em cima do lote.

| `5_Boss`, por quadro | Antes | Só a junção | Com o tamanho real |
|---|---|---|---|
| Lotes | ~1.300 | ~900 | ~220 |

### Custos por troca de programa

O RenderWare troca o programa da VU1 várias vezes por quadro, e cada troca custava mais que o programa: comparava os 16 KB inteiros e recalculava o atraso de entrada de cada bloco. `patches/zzzzz-gr-vu1-swaps.patch` compara só o trecho enviado e lembra o atraso pelos últimos blocos executados.

## Travamento na primeira fase de moto (2026-12-17)

`1B_1` fechava depois de 25 a 40 segundos, com *Alignment Fault* e PC igual a LR, os dois com um valor que parecia lixo: `0x003b392f81e52b7d`. As duas metades são um par de instruções da VU. Microcódigo no lugar do endereço de retorno quer dizer que alguém o copiou para a pilha além do limite.

`nativeExtent` (`ps2_vu1_native.inl`) para em 64 pares, mas se o 64º for um desvio ela ainda guarda o par seguinte (o *delay slot*): 65 pares num vetor de 128 palavras. Só os programas novos, tirados do executável, têm um bloco assim. O vetor passou a 130. O defeito é do runtime comum, então vale para o God of War.

## Três limites diferentes (2026-12-17)

O perfil por fase mostrou que "o jogo está lento" eram três casos:

| Fases | Thread no limite | O que pesava | Correção |
|---|---|---|---|
| moto (`1B_1`, `2B_1_A`, `3B_3_A`, `5B_2_A`) | EE, 88 a 95% | a volta ao despachante fazia duas alocações e três travas mesmo sem nada pendente (~15%); cada chamada da VU0 zerava o estado três vezes (~5%) | caminho rápido em `processPendingEvents`, `VU1Interpreter::rewind`, threads do IOP em vetor (`zzzzzz-gr-ee-overhead.patch`) |
| combate (`2_4`, `4_5`, `1_Boss`) | VU1, 99% | uma região (`r2320`) com 24% do tempo, compilada sem perfil | perfil treinado em várias fases |
| `5_Boss` | OpenGL, 91% | ~1.300 desenhos por quadro, a ~27 µs cada; a trava das chamadas GL tomava um mutex duas vezes por chamada (~12%) | trava com caminho rápido atômico (`gl_lock.cpp`), leitura da paleta sem montar coordenadas |

O perfil (PGO) anterior foi treinado só na primeira fase. Código que ela não executa, como o da moto e o dos chefes, ficava com os palpites do compilador. `pgo_train.sh` agora abre várias fases, e os contadores se somam no cartão.

O som falha durante o carregamento das fases: `silent` em `[audio-jitter]` conta amostras que faltaram, e chega a 90% de uma janela. O EE fica a 100%, o relógio do jogo anda mais devagar que o real e o IOP, que segue esse relógio, não produz som a tempo; quando a fase abre, o atraso chega de uma vez e é cortado (`cuts`). No carregamento de `2_4`, 70 a 80% do tempo do EE era o mesmo despachante das fases de moto: alocações e travas, não trabalho do jogo.

## O que ainda limitava (2026-12-17, tarde)

### O recortador de triângulos saía da região a cada triângulo

Uma região junta os blocos de um microprograma numa função C++. Sair dela custa de 1 a 1,3 µs (flags, atraso das unidades, procura do próximo bloco), e isso era de 22 a 25% da thread da VU1 em `4_5`.

O jogo mantém um programa residente e troca pedaços em volta dele, e uma região só juntava blocos que estiveram sempre juntos na memória. O laço que recorta triângulos na borda da tela passa por **dois** pedaços: cada triângulo recortado saía de uma região e entrava em outra, duas vezes.

- `vu1_regions.py` agora junta pedaços diferentes quando os blocos estão no mesmo **laço** (componentes fortemente conexos, `loops()`). Juntar tudo daria 391 mil pares de instruções; só os laços, 119 mil, contra 108 mil antes.
- Os destinos de `JR`/`JALR` só se conhecem rodando. `GOW_VU1_EDGES=<arquivo>` grava cada um, com `GOW_VU1N_INLINE_CHAIN=0` para que nenhum salto escape. A volta pelas 84 fases levou `vu1_dyn.txt` de 33 para 91 destinos, e achou 6 entradas e 2 imagens novas.

### EE e fila do GS

| Custo | Correção |
|---|---|
| um `notify` sob trava por `XGKICK`, mesmo com a thread do GS acordada (2,4% da VU1) | quem envia só avisa se o outro lado disse que ia dormir (`zzzzzz-gr-stage-wake.patch`) |
| `malloc` de buffers de DMA grandes (~5% do EE em `1_Boss`) | até 96 buffers guardados (eram 4), com teto de 24 MB |
| cada lista de DMA lida de novo para contar os `FINISH` do PATH2 | contados enquanto a lista é montada; `GOW_FINISH_CHECK=1` compara com a conta antiga. Na volta inteira, nenhuma diferença |
| fim de programa da VU0 passava pela fila de flags da VU1 | flags lidas direto dos anéis |

### As 84 fases

A volta completa (56 s por fase, com os gravadores ligados, que atrapalham o desempenho) não travou e não gravou relatório novo em `/atmosphere/crash_reports`.

### Volta com perfil nas 84 fases (2026-12-17, noite)

Sem os gravadores de captura, com perfil de todas as threads nas janelas de 40 a 80 s (`TOUR_PROFILE="2 3"`):

- 46 fases com mínimo de 29 ou mais, 19 entre 26 e 29, e as piores: `2_9` 21,1 (mínimo 18,8), `1_7` 24,7, `4_Boss` 26,1, `5_10` 28,1 (21,4), `5_3` 27,5, `3B_3_A` 29,2 (24,1), `1_Boss` 28,2.
- **Em 14 das 16 fases lentas o limite é a VU1, a 99%.** As outras duas são de moto, com o EE a ~85-94%.
- Na VU1 das oito piores: 52% nas regiões, ~25% na passagem entre trechos nativos (`regionFlushFlags`, `regionLeave`, `chainFull`, `regionTimingFull`, `slotFor`), ~8% em cópias e `UNPACK`, ~3% esperando a fila do GS.
- Som: só falha no carregamento. Durante o jogo, 1 a 2 buracos em poucas fases; 4 na `3_6_1`.
- Nenhuma fase fechou, nenhum relatório novo em `/atmosphere/crash_reports`.

**Lição deste dia:** o caminho estava escrito em `god-of-war-2/desempenho.md` (VU1 em dois núcleos, deixada de lado lá por falta de núcleo livre) e em `09-desempenho.md` (o núcleo 3). Medir e corrigir aos poucos custou o dia. A regra de ler tudo antes virou a primeira do `CLAUDE.md`.

### A VU1 pode ser dividida aqui?

O teste do GoW II (`switch/gow2/tools/vu1_split/`, aplicado sobre uma cópia de `src/lib/vu` deste runtime, em `build/gr-test/split`), com 1.024 tarefas **seguidas** gravadas no PC em quatro fases lentas (`GOW_VU1_TASK_RECORD`, `GOW_VU1_TASK_STRIDE=1`, `GOW_VU1_TASK_DELAY=50`, com `GR_START`):

| Fase | Tarefas que leem registrador da anterior | Que leem memória escrita pela anterior |
|---|---|---|
| `2_9` | 57 (só `VF7`) | 6 (`0xAA`, distância 1) |
| `1_7` | 59 | 6 |
| `4_Boss` | 58 | 6 |
| `5_10` | 57 | 7 |

- Todas as tarefas começam em `pc=0`: o RenderWare escolhe o caminho pelos dados. 10 imagens de microcódigo por fase.
- O `VF7` muda em ~90% das tarefas: é rascunho, e cerca de uma tarefa em 18 lê o que a anterior deixou. Não é constante que se possa copiar uma vez.
- **94% das tarefas são independentes.** Dividir é possível, mas as sequências com `VF7` e `0xAA` têm de ficar na mesma metade. O desenho mais seguro é por quadro (uma metade no quadro N, outra no N+1, com memória própria e saída reordenada, texturas do PATH3 incluídas).

### Núcleo 3

`nsp/gow.json` passou a `highest_cpu_id: 3`, e o estágio do GS foi para lá (`NX_THREAD_CORES=...,3:3:8,...`). O núcleo 2 fica só com o worker GL (~30%), livre para a segunda metade da VU1. O `main.npdm` vai junto com o `main` na substituição do exefs (`build/gr-tools/install.sh`, `pgo_train.sh`).

## Os filmes não tocavam

O jogo seguia em silêncio para a fase, sem abertura nem cenas, e o título nunca chegava ao filme de demonstração. Nada no log.

O Bink tem um módulo próprio para o IOP, guardado dentro do executável (`0x5A4580`, 7 KB). O jogo o copia para a memória do IOP e chama `sceSifLoadModuleBuffer` com **um endereço do IOP**. O runtime lia esse endereço na memória do EE, não achava um módulo e devolvia erro; o Bink então respondia "Error opening file." a todo filme.

- Correção: `patches/zzzzz-gr-module-buffer.patch`. O carregador também passou a avisar no log (`[IOP] no IRX at ...`).
- Com a leitura certa, **todos** os módulos passaram a entrar por buffer (o jogo tenta o buffer primeiro e, com o erro, caía no arquivo). Por buffer eles não têm nome, e as funções nativas são achadas pelo nome: o boot parou no título. Agora o nome vem da tabela de código nativo, pela impressão digital do código.
- O módulo do Bink ocupa `0x62A00`, onde ficava o `MC2_D.IRX`, que foi para `0x63C00`. O código nativo do IOP vale para um endereço só: os dois precisaram de novo `PS2X_IOP_DUMP_MODULES` (pode ser uma pasta do cartão SD) e `iopn_gen.py`.
- **Cores verdes com listras verticais:** `PMFHL.UW` junta os quatro produtos ímpares guardados em HI e LO, de 128 bits; o recompilador usava só a metade baixa, e metade das colunas repetia a outra. Só os três conversores de cor do Bink usam a instrução. `pc-patches/zzzz-gr-pmfhl.patch` corrige `LW`, `UW` e `LH`. **Um patch no recompilador só vale depois de gerar o código de novo:** `pc_build.sh recomp,sync`. O `sync` sozinho deixou os três conversores antigos no build, e os filmes seguiram verdes no console com o patch já aplicado.
- O fundo do menu principal também é um filme (`FMV.BIK`). O fundo preto parecia normal.
- O `elf2nso` recusa arquivo acima de 2 GB ("Failed to open input!"), tamanho que o `gow.elf` passou só com informação de depuração. Os scripts convertem uma cópia sem ela (`strip -g`).
- O texto de erro do Bink fica em `0x5D3ED0`: `GR_PEEK=5d3ed0,5d3ed4` o mostra. `[gr-movie]` no log diz cada filme aberto.
- Os filmes ficam em `DATA/MOVIES`: `N` para 4:3 e `W` para tela larga. `FMV1` a `FMV13` são cenas das fases, `MC01` a `MC04` os extras, `ATTRACT` a demonstração.

## Abrir qualquer fase

O jogo tem dois recursos de desenvolvimento que ficaram no executável:

- `0x2441D0` lê `start.cfg`, que não está no disco, com a fase e o ponto de partida. `GR_START=<fase>[ <ponto>]` responde no lugar dele. As fases são os nomes sem extensão no `GR.ARC`: `1_1`…`1_7`, `1B_1` (moto), `1_Boss`, até `5_Boss`.
- A tabela de trapaças fica em `0x3A63C0`. `GR_CHEATS=1,7` liga invencibilidade e corrente infinita, para uma luta durar o teste inteiro.

`tools/zone_tour.sh <saída> <segundos> <fases...>` percorre uma lista e guarda quadros por segundo, fotos e log.

## Save

Testado no console com o cartão padrão em branco e com um já usado: o jogo formata, grava, e carrega depois de fechar e abrir. A pergunta "Are you sure you wish to save?" vem com **Cancel** marcado: confirmar direto parece uma falha de gravação.

A data do save saía 12 horas atrás: o relógio do PS2 é sempre a hora do Japão e o jogo converte; `sceCdReadClock` devolvia a hora local. Correção em `patches/zzzzz-gr-rtc.patch`.

## Lições do método

- **Sincronize antes de compilar.** O build do Switch usa a cópia de `ghostrider_overrides.cpp` dentro do runtime, que só o `pc_build.sh sync` atualiza. Uma correção certa pareceu não funcionar por várias rodadas porque não tinha sido compilada.
- **Atualize o patch antes do `ninja`.** Se a árvore difere do patch, o configure falha e o `gow.elf` antigo continua lá: confira o fim do log antes de enviar.
- Miniaturas de uma cena parada não mostram tremor. Tire fotos seguidas em tamanho cheio e compare por região; a tela de carregamento é o melhor alvo, porque quase nada nela se mexe.
- Thread ocupada não é o mesmo que thread que limita. Some as esperas do perfil por cadeia de chamadas (`svc…` mais quem chamou): foi isso que mostrou as memórias de textura e a FIFO.
- Sintoma que some sozinho não está corrigido: volte ao defeito com uma chave, no mesmo binário.

## Em aberto

- Os defeitos do cache de texturas, da ordem da troca e do `sceGsPutDispEnv` estão no código comum ao God of War II; não foram vistos lá e nada foi mudado lá.
- A versão atual roda por `exefs` sobre o NSP antigo. Falta o NSP novo.
- Save, vídeos, fases de moto, 30 minutos seguidos, dock e repouso.
