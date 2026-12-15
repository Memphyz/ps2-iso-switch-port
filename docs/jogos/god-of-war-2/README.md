# God of War II (God of War II, PS2)

Porte do God of War II de PS2 (NTSC-U, SCUS-97481) para o Switch, reaproveitando o porte do [God of War I](../god-of-war/README.md). Começado em 2026-12-14. Comandos em [build.md](build.md), medidas em [desempenho.md](desempenho.md).

## Dá para usar o porte do 1?

A base sim, o jogo não. O runtime, o renderer e a camada do Switch servem; o código do jogo e tudo o que cita um endereço dele são outros.

| Parte | Reaproveita? |
|---|---|
| Camada do Switch (`switch/gow`: GL, áudio, apresentação, núcleos, clocks, NSP) | sim |
| Runtime com os 85 patches do gow-native-pc e os do Switch | sim, mais os consertos abaixo |
| Controles por posição (B = X, Y = quadrado, X = triângulo, A = círculo) | a tradução do controle sim; o override de `libpad2` é o do GoW 2. Conferido jogando no console |
| Módulos do GoW 1 no runtime (`gow_trucos`, `gow_fijar`, `gow_video`, `gow_espera`, `gow_cancelar`, `gow_iconos`) | não, e não atrapalham: só ativam com `SCUS_973.99` |
| Mapa de funções, config do recompilador, overrides | não: vêm do GoW2-nativo-PS2 |
| `frame_cap.cpp`, `stale_listener_guard.cpp`, `pool_reserve.cpp` (wraps de `sub_0017A1D0` e outras) | não: são endereços do GoW 1. Precisam sair do link do GoW 2 |
| Código nativo da VU1, regiões e PGO | não: o microcódigo é outro. Capturar, gerar e treinar de novo |

## Fontes

| O quê | De onde |
|---|---|
| Perfil do gow-native-pc | `games/gow2/game.toml` existe, mas vazio (`status = "planned"`) |
| Parte do jogo | [GoW2-nativo-PS2](https://github.com/cxldsakeb/GoW2-nativo-PS2) (GPL-3.0, commit `5145dad`, 2026-10-28): 6.607 funções, 76 stubs, tabela `[mmio]` e `gow2_overrides.cpp`. No PC chega à primeira área (Rodes), com som, vídeos e save. O resto do jogo não foi conferido por eles |
| Runtime deles | [DaniSBR1/PS2Recomp](https://github.com/DaniSBR1/PS2Recomp), branch `godofwar2`, `55cadbf`. Mesma origem (Waffle565) do nosso |
| Alternativa | [Arboff/GoW2-Recomp](https://github.com/Arboff/GoW2-Recomp): versão PAL e renderer Vulkan; serve de consulta |

O GoW2-nativo-PS2 é o submódulo `upstream/GoW2-nativo-PS2` (`5145dad`). Cópias de estudo dos outros em `build/gow2-ref/` (fora do git).

**Decisão:** manter o runtime do GoW 1, que tem as otimizações do Switch, e levar para ele o que falta do fork, em vez de portar o fork.

### Consertos do fork que faltam no nosso runtime

Conferido com `git apply --check`, sem aplicar:

| Commit | O que faz | Aplica? |
|---|---|---|
| `b14b951` | `ioman` abre e lê o disco; sem ele o `GODOFWAR.TOC` volta vazio | sim |
| `5b1a25a` | `argc`/`argv` do boot; sem ele nenhum IRX carrega. **Trava o GoW 1 no boot**, segundo o gow-native-pc: só pode valer para o GoW 2 | sim |
| `9ccffe1` | `LIBSD.IRX` do GoW 2, nomes `;1` e registro Count (o Count já vem no patch 11) | 1 arquivo em conflito |
| `afd5c2c`, `55cadbf` | desempenho | não. Comparar com os nossos, que mexem nos mesmos trechos |
| `6d3379b`, `ddcc548` | DMA intercalado, MOVZ/MOVN | já temos (patches 05 e 06) |

O que foi aplicado está em `switch/gow2/games/gow2/pc-patches/zzzz-gow2-runtime.patch`, só na árvore do GoW 2. Além dos três primeiros, ele traz:

- `ps2_perf::setGameFramePc`, que o override deles chama e o nosso runtime não tinha (vazia: a função do quadro vem de `GOW_PERF_FRAME_PC`);
- `gow_integracion.cpp` com os endereços do 2 (quadro `0x14E380`, controle `0x2B7AE0`);
- **sem as escritas de widescreen do GoW 1.** `gowPanoramicoVBlank` grava em `0x32F1B0`, `0x2FD930` e outros a cada VBlank, sem conferir qual é o jogo: no 2 corromperia a memória em silêncio.

## O disco

**Em uso desde 2026-12-14, à tarde: o disco original**, `ISOS/God of War II (USA)/God of War II (USA).iso`, 8.533.671.936 bytes, camada dupla. `SCUS_974.81` v1.01, SHA-1 `e6a62a0f3e781c29513f563f4625b9b3a9103c56`, CRC `2F123FD8`, o mesmo de referência do GoW2-nativo-PS2.

- A segunda camada começa no setor 2.083.872 e tem seu próprio volume ISO 9660, com um só arquivo, o `PART2.PAK` (4.265.340.928 bytes). O extrator do pipeline já lê as duas.
- No `GODOFWAR.TOC`, setor abaixo de 10.000.000 conta do início do `PART1.PAK`; a partir daí, do início do `PART2.PAK` (setor − 10.000.000). Conferido nos 236 recursos com mais de uma cópia: todas as cópias são iguais.
- São 913 recursos e 7,38 GB sem repetição: 2,68 de vídeo 4:3, 2,39 de vídeo widescreen, 1,62 de som e 0,66 de fases.
- Não precisa de `gow2_toc.py --fix` nem de `gow2_hero_fix.py`.
- No PC: menu, vídeo, abertura e primeira luta sem erro no log e sem microprograma novo da VU1.

### A ISO modificada, usada antes

`ISOS/GOW2/God Of War 2 IE.iso` ("Infernal edition"), 4.266.180.608 bytes, SHA-1 `1f74533086e38421da1d7eaf2185bdbeff0f9add`. Serviu para o porte até o primeiro boot no console; os dados estão em `build/gow2-mod-disc`. Conferida em 2026-12-14:

- **O executável é o original**, byte a byte: `SCUS_974.81` v1.01, SHA-1 `e6a62a0f3e781c29513f563f4625b9b3a9103c56`, CRC `2F123FD8`, o mesmo de referência do GoW2-nativo-PS2. O mod só muda dados, então o mapa de funções, os overrides e o código gerado valem sem ajuste.
- **Uma camada só**, sem `PART2.PAK`. O TOC tem 913 recursos, todos dentro do `PART1.PAK`, com as fases todas (RHOD, PEGA, BOG, ISLE, SPIR, ATLAS, PAL, ZEUS).
- **37 dos 39 vídeos widescreen (`.PSW`) são o mesmo clipe de 5,2 MB repetido.** Só `DEATHATHENA` e `PHOENIXFLIGHT` são reais. Como o porte liga o widescreen, o jogo tocaria o clipe: `switch/gow2/tools/gow2_toc.py --fix` aponta esses nomes para os vídeos 4:3 (`.PSS`).

- **O mod altera o Kratos, e não é defeito do porte.** Em `R_HERO00.WAD` (a roupa de Rodes) e `R_HERO01.WAD` a textura da cabeça e da gola (`GFX_kratos01_1` e a paleta) está zerada: alfa 0, e o Kratos aparece sem cabeça. No menu (`R_SHELLA.WAD`, `kratos06_1`) o globo ocular é branco, sem íris. Conferido decodificando as texturas direto do disco. `switch/gow2/tools/gow2_hero_fix.py` devolve a cabeça e a íris com as texturas do `R_HERO02.WAD`, que usa o mesmo modelo 3D; só muda o `PART1.PAK` extraído, e `--undo` desfaz.

**Lição:** com disco modificado, abra o recurso no WAD antes de caçar um defeito de imagem no renderer. As texturas são `GFX_` (cabeçalho de 24 bytes, índices de 8 bits embaralhados no formato PSMT8) e `PAL_` (256 cores, com os blocos 8–15 e 16–23 trocados).

O `GODOFWAR.TOC` do 2 tem outro formato: `u32` com a quantidade; registros de 36 bytes (nome de 24, tamanho, número de cópias, índice da primeira); depois a lista de setores, contados do início do `PART1.PAK`. O `parse_toc` do gow-native-pc lê lixo aqui, por isso `toc = ""` no perfil.

## Equivalências com o GoW 1

Os dois jogos têm o mesmo motor; as funções abaixo são iguais instrução por instrução, só mudam os endereços. Para achar outra, compare os comentários de assembly do código gerado (`data/<jogo>/recomp/out`).

| Papel | GoW 1 | GoW 2 |
|---|---|---|
| Espera do VBlank no fim do quadro | `0x17A1D0` (retorno `0x17A36C`) | `0x186D38` (retorno `0x186EEC`) |
| VBlanks desde o último quadro | `[0x29C7D4]` | `[0x2D8108]` |
| Passo de tempo medido | `0x17D778` | `0x18A0E0` |
| Passo medido ligado / um passo fixo | `[0x29C65C]` / `[0x29C660]` | bits 0 e 1 de `[0x2D80E0]` |
| Taxa pedida (60) | `[0x29C640]` | `[0x2D80B8]` |
| GS terminou (1 esperando, 2 pronto) | `[0x29C7D0]` | `[0x2D8104]` |
| Troca do quadro na tela | chamada por `0x1837B8` | `0x18AD10` → `0x18A8B8` |

O passo vai de 1 a 4 campos (60 a 15 quadros por segundo) com o tempo real, então limitar a 30 não deixa o jogo lento. `switch/gow2/src/frame_cap.cpp` usa esses endereços.

| `LoadForWarp(nome)` | script `0x1AFAD0`, id 4 | `0x1DB6B8` |
| `Warp()` | script `0x1AFAD0`, id 5 | script `0x1D99D0` (caso em `0x1D9E34`) → `0x1DD038(0)` |
| Quem executa o salto | `0x1B25C8` | `0x1DD058` |
| Fase carregando / carregada / pedida | `[0x29CAB0]` / `[0x29CAB4]` / `[0x29CAB8]` | `[0x2D8484]` / `[0x2D8488]` / `[0x2D848C]` |
| Estado do jogo (11 = jogando) | `[0x29E560]` | `[0x2D8EC0]` |
| Fim da memória do jogo | `0x1FF7FF8` (`0x138CB0`) | `0x1FF7FF8` (`0x146318`) |

Durante os vídeos a função do quadro não roda: `guest_flip_hz=0.00` por uns dois minutos na abertura é normal, não travamento.

## Riscos

- **Desempenho.** No PC deles o GoW 2 fica em ~44-59 fps na primeira área. O jogo espera o GS terminar cada quadro (`0x14E380` → `0x18ADD0`), então o EE e a VU1 se somam em vez de andarem juntos. O alvo continua 30.
- **Jogo além de Rodes:** sem conferência em nenhum porte.
- **VU1:** capturar o microcódigo de todas as zonas, como no GoW 1 ([desempenho.md](../god-of-war/desempenho.md#microprogramas-sem-código-nativo-2026-12-13-tarde)). O atalho de fases (`GOW_WARP`) já existe aqui: [build.md](build.md#saltar-de-fase).

## Pilhas de interrupção dentro da memória do jogo

O runtime tira as pilhas das interrupções (16 KB cada) do alto da RAM, logo abaixo da pilha principal: `0x1FE8000` para baixo. A memória do jogo vai até `0x1FF7FF8`, então elas ficavam **dentro dela**: com a memória cheia, um lado sobrescreve o outro. O `zzzz-gow2-stacks.patch` as leva para `0x80000`–`0xA0000`, livre. Na primeira luta são três.

**O GoW 1 tem a mesma sobreposição** (o fim da memória é igual). Não foi observada nenhuma falha nele por isso, e ele não foi alterado.

## O que veio do GoW 1 depois

Copiado de `switch/gow` em 2026-12-14, **compilado e ainda não medido no GoW 2**: versões enxutas do shader do GS, leitura antecipada do disco, armadilha de quadro atrasado (`GOW_NX_HITCH=1`), uma apresentação por quadro e imagem em 720p com FXAA e FSR1. As medidas do 1 estão em [desempenho.md](../god-of-war/desempenho.md). Meça pelo que aparece na tela (`GOW_GL_READBACK_DIAG=1`, `host frames`), não só por `guest_flip_hz`.

## Plano

1. Extrair a ISO e conferir o SHA-1 do executável.
2. PC: perfil `gow2`, consertos do runtime, recompilar e chegar a Rodes.
3. `switch/gow2`: cópia de `switch/gow` com o que é do GoW 2. O GoW 1 não precisa de build novo.
4. Capturar VU1 e IOP no PC e gerar o código nativo.
5. NRO no console: boot, controle, som, save.
6. Regiões da VU1, trava de 30, PGO. Depois, NSP com ID próprio.

## Estado

| Etapa | Estado |
|---|---|
| Avaliação (guia 00) | feita em 2026-12-14 |
| ISO | executável idêntico ao de referência; vídeos widescreen redirecionados |
| Versão de PC | **jogável** (2026-12-14): menu, vídeo de abertura e a primeira luta em Rodes, em 16:9. Falta conferir som, save e as outras fases |
| Switch | **versão definitiva instalada como NSP** (2026-12-14), ID `01004757C0D20000`: ~28 fps de média em jogo, trava de 30, resolução dinâmica de 1x a 1,5x, save e carregamento conferidos jogando. Medidas e o que ficou de fora em [desempenho.md](desempenho.md#versão-definitiva-2026-12-14) |
