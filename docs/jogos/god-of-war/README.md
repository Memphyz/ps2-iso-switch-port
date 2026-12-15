# God of War (God of War, PS2)

Porte do God of War I de PS2 (NTSC-U, SCUS-97399) para o Switch, pela mesma rota do GH Classic: recompilação estática do executável com o PS2Recomp. A base é um porte para PC que já roda o jogo jogável, e o trabalho aqui é trocar a camada de plataforma por libnx.

Começado em 2026-12-11. Uma rota anterior, pela coletânea de PS Vita (vitaRT), foi estudada e descartada: o vitaRT saiu do ar e ela exige o PKG de Vita.

## Ficha

| Campo | Valor |
|---|---|
| Upstream | [gow-native-pc](https://github.com/Vnnc1/gow-native-pc) (Vnnc1, GPL-3.0), submódulo em `upstream/gow-native-pc`, commit `3ee49ad` (2026-11-13). Ele não traz o runtime: usa o [Tobiichi-Port](https://github.com/YYOzcan/Tobiichi-Port) (YYOzcan, GPL-3.0) no commit fixado em `engine/runtime.toml`, que é o submódulo `upstream/Tobiichi-Port` em `471c831` (2026-10-16), e aplica por cima os patches de `engine/patches/` |
| Console original | PS2 |
| Recompilador | PS2Recomp (ran-j), com as extensões de Waffle565, KIexster e YYOzcan. É o mesmo recompilador do GH Classic, numa versão bem mais avançada |
| API gráfica do upstream | OpenGL 4.3 core mais extensões de 4.4 e 4.5: `glBufferStorage`, `glTextureBarrier`, `glCopyImageSubData`, compute e SSBO. Os shaders são 7 em `#version 430 core` e 1 em `330`, no `ps2xRuntime/src/lib/gs/gpu/` |
| Como desenha | **emulação do chip gráfico.** O GS é um renderer GL com render targets na GPU, e o VU1 roda na CPU (pré-compilado para C++, com JIT x86 e interpretador como reserva) |
| Fronteira quadro/desenho | os pacotes GIF que chegam ao GS (`gs_frontend` → `gs_hw_backend`) |
| RAM do console original | o `ps2_memory` do PS2Recomp, igual ao do GH |
| Threads do console original | o `EeScheduler` do PS2Recomp, mais threads do host (19 usos de `std::thread`: VU1, GS, som, IOP) |
| Janela, entrada, áudio | raylib: janela, teclado e controle (~190 chamadas, quase todas de entrada) e um `AudioStream` |
| ARM | sim, pelo mesmo caminho do GH: `USE_SSE2NEON` troca `immintrin.h` por `sse2neon.h`. O upstream tem builds para Android e Vita. O JIT de VU1 (`ps2_vu1_x64.inl`, `ps2_vu1_jit.inl`) é só x86 |
| Dependências escondidas | raylib e rlImGui (painel de depuração); libmpeg2 embutida; `sigaction`/`AddVectoredExceptionHandler` em `gow_cancelar.cpp` e `ee_watch.cpp` |
| Código do jogo | gerado no PC pelo pipeline do gow-native-pc (`tools/pipeline/build.ps1`) a partir da ISO do usuário |
| Discos | uma ISO NTSC-U. O que conta é o SHA-1 do `.text` do `SCUS_973.99`: uma tradução que só muda dados gera o mesmo programa |

## A ISO do usuário

**Desde 2026-12-13: `ISOS/God of War (USA) Redump/God of War (USA).iso`** (8.522.792.960 bytes, SHA-1 `8dabdfd1fbda148f253d590f86839a03553410c3`; hash ainda não conferido no site do Redump). Comparada arquivo a arquivo com a traduzida, descrita abaixo: o `SCUS_973.99` é idêntico byte a byte, e também todos os WAD (217), VPK (339) e VAG (278). Só mudam os 120 vídeos (PSS/PSW, 6,1 GB contra 4,0 GB) e o `SANITY.TXT`. Consequências:

- não precisa gerar código nem perfil de novo;
- a tradução não explica o fps nem a distorção da música;
- o NSP cresce ~2,1 GB, e os vídeos vêm sem o logo: ao empacotar com ela, desligar o `mpeg_delogo` (`GOW_DELOGO=0`), que deixa faixas visíveis no canto superior direito dos vídeos. O NSP usa esta ISO desde 2026-12-14.

A anterior:

`ISOS/GOW/God of War I com Legendas PTBR.iso`, 4,17 GB (o disco original tem ~8 GB). O `tools/disc/identify.py` do upstream a aceita sem problemas: executável `SCUS_973.99` com CRC `D6385328` (o do original), edição `usa`, com os vídeos widescreen, sem `PART2.PAK`.

```sh
cd build/gow-pc
py -I tools/disc/identify.py "<caminho da ISO>"
```

Os vídeos dessa ISO trazem o logo dos tradutores ("BS", verde e amarelo) queimado no canto superior direito. `switch/gow/src/mpeg_delogo.cpp` intercepta o `mpeg2_parse` do libmpeg2 (`-Wl,--wrap`) e entrega à conversão para RGBA uma cópia do quadro com o retângulo do logo preenchido a partir da borda, como o filtro delogo do FFmpeg. O libmpeg2 só escreve o `display_fbuf`, nunca o lê para decodificar, então os quadros de referência ficam intactos. Os vídeos são 640x480; `GOW_DELOGO=x0,y0,x1,y1` (frações do quadro) muda o retângulo, e `GOW_DELOGO=0` desliga.

Os botões vão por posição, como no PS2: B = X (pular), Y = quadrado (ataque leve), X = triângulo (ataque pesado), A = círculo (agarrar), L/R = L1/R1 e ZL/ZR = L2/R2. Isso depende de `TOBIICHI_DMC5_CONTROLS=0`, padrão do porte desde 2026-12-13: sem ela, o runtime usa um layout inspirado no Devil May Cry 5 (ataque leve em cima, pesado à direita, agarrar à esquerda, L2 e R2 trocados). O SDL3 dá ao controle do Switch o mapeamento `a:b1,b:b0,x:b3,y:b2` (registrado no log como `[raylib-nx] gamepad`).

## Estado

| Etapa | Estado |
|---|---|
| Avaliação (guia 00) | feita em 2026-12-11 |
| GL do switch-mesa | suficiente: GL 4.3 core com todas as extensões que o renderer usa ([guia 07](../../guia/07-renderer.md#o-que-o-opengl-do-switch-mesa-oferece)) |
| Build do PC (geração do código, captura do VU1) | pronto: código gerado (6.418 arquivos) e executável usado como referência nos testes ([build.md](build.md)) |
| Benchmark do VU1 no Switch | feito: 49,8 ms no Switch contra 44,3 ms no PC (JIT), 0 divergências ([desempenho.md](desempenho.md)) |
| Build sem editar o upstream | runtime e código do jogo compilam e linkam para aarch64 sem editar o upstream ([build.md](build.md#2-switch-switchgow), [nsp.md](nsp.md)) |
| Boot no console | chega ao jogo (abertura, vídeo, navio), imagem correta, controle funcionando ([renderer.md](renderer.md)) |
| Entrada e áudio | controle com o layout do PS2 por posição; áudio do SPU2 a 48 kHz com buffer adaptativo (`audio_jitter.cpp`), sem os estalos das cenas pesadas ([desempenho.md](desempenho.md#áudio-estalos-nas-cenas-pesadas)) |
| Renderer | GS em OpenGL 4.3 no switch-mesa: trava GL, quadro pela RAM, envios e leitura por compute shader; os números de fps estão na linha Desempenho ([renderer.md](renderer.md)) |
| Desempenho (fps alvo e atingido) | alvo 30, travado em 30. Partida real de 2026-12-13, do começo à segunda hidra: média 28,2, mínimo 23,0; 38% do tempo em 29 ou mais, 60% entre 25 e 29, 1% abaixo de 25 ([desempenho.md](desempenho.md#partida-real-e-queda-com-o-tempo-2026-12-13)). Versão de 2026-12-14: primeira luta 29,5 de média e 28,4 de mínimo, convés da hidra ~29,9 ([estabilidade.md](estabilidade.md#aceitação-da-versão-de-2026-12-14)) |
| Defeitos visuais conhecidos | na transição do menu para o jogo, a camada do fogo sai deslocada ~1/18 da tela para a direita, também em escala 1× e sem o host copy (emulação do GS do upstream, a investigar); a linha roxa de 1 px na borda foi corrigida ([renderer.md](renderer.md)) |
| Efeitos faltando (2026-12-13) | o caixote de `ATHN03C` solta tábuas no PC e no Switch. A parede de vigas do porão (`ATHN01C`) some sem pedaços **também no PC**: não é perda do porte. Falta comparar com o jogo original no PCSX2 ([desempenho.md](desempenho.md#conferir-um-efeito-quadro-a-quadro-pc-e-switch-2026-12-13)) |
| Estabilidade | travamento numa troca de área (sessão começada por atalho de teste) contido; reserva de memória do menu escondido corrigida ([estabilidade.md](estabilidade.md)) |
| NRO | `gow.nro` linka (100 MB) ([nsp.md](nsp.md)) |
| Save | imagem de cartão de PS2 em `sdmc:/switch/gow/mc0/Mcd001.ps2`; salvar, sobrescrever e carregar testados no console em 2026-12-14 ([nsp.md](nsp.md#onde-o-jogo-lê-e-grava)) |
| NSP | 8,6 GB, com o disco original (Redump) no romfs, ID `01004757C0D10000`; iteração por substituição de exefs ([nsp.md](nsp.md)) |

## Como o upstream é montado

- `upstream/gow-native-pc` não é editado nem usado como diretório de trabalho, porque o pipeline grava `data/` dentro do próprio checkout. O pipeline roda numa cópia em `build/gow-pc` (`git clone upstream/gow-native-pc build/gow-pc`).
- O estágio `fetch` clona o Tobiichi-Port no commit fixado e aplica os patches em ordem de nome. Conferido em 2026-12-11: os 85 patches aplicam limpos sobre `471c831`, e só `85-vu1-helper-dedupe.patch` está vazio.
- O build do PC usa a pasta curta `C:\gow-build` (`-BuildRoot`), porque as dependências do runtime passam do `MAX_PATH` em caminhos longos.

## Risco principal: o VU1 na CPU

No PC, o VU1 gasta ~19 ms por quadro em combate pesado (medido pelo autor do upstream). Um Cortex-A57 a 1785 MHz deve levar várias vezes isso. Antes do porte completo, medir o VU1 no console com o replay isolado de tarefas do upstream (patch 37). Esse número decide se 30 fps travados são viáveis com o VU1 pré-compilado e otimizado para ARM, ou se é preciso levá-lo para compute shaders na GPU.

O God of War de PS2 mira 60 fps: ainda falta conferir se a lógica do jogo depende do quadro antes de travar em 30.
