# Jogos portados

Uma pasta por jogo, com o que só vale para ele. Para começar um jogo novo, copie [\_modelo.md](_modelo.md) para `docs/jogos/<id>/README.md`.

| Jogo | Console | Recompilador | Estado | Ficha |
|---|---|---|---|---|
| GH Classic (Guitar Hero II, GH1, Rocks the 80s) | PS2 | PS2Recomp | jogável a 30 fps, como NRO e NSP | [gh-classic](gh-classic/README.md) |
| God of War (PS2, NTSC-U) | PS2 | PS2Recomp (via gow-native-pc e Tobiichi-Port) | jogável no console a ~30 fps, NSP instalado | [god-of-war](god-of-war/README.md) |
| God of War II (PS2, NTSC-U) | PS2 | PS2Recomp (runtime do God of War I + GoW2-nativo-PS2) | jogável no console, NSP instalado: ~28 fps de média em jogo (cap 30), quedas a 20–25 nas lutas pesadas pela VU1; resolução dinâmica 1x a 1,5x | [god-of-war-2](god-of-war-2/README.md) |
| The Coffin of Andy and Leyley | Windows | nenhum: RPG Maker MV sobre o nx.js | jogável a ~60 fps em português, NSP instalado; falta sessão longa | [coffin](coffin/README.md) |
| Bully: Anniversary Edition | Android | nenhum: a biblioteca arm64 original, por so-loader (bully-NX) | jogável a 30 fps, com sombras; NSP instalado; faltam aulas e sessão longa | [bully](bully/README.md) |
| Midnight Club 3: DUB Edition Remix | Xbox | xboxrecomp (via mcdub3-nx) | NSP instalado; 30 fps, 27 a 30 nas corridas medidas | [midnight-club-3](midnight-club-3/README.md) |
| Ghost Rider (PS2, NTSC-U) | PS2 | PS2Recomp (runtime do God of War + ZarathosRecomp) | NSP gerado (build final com PGO); 28–30 fps de média em 14 das 16 fases mais pesadas, 2_9 a 22 e 4_Boss a 26 (VU1 a 100%); faltam a volta das 84 fases e a sessão longa | [ghost-rider](ghost-rider/README.md) |

## Matriz comparativa

Uma coluna por jogo. É a base de estudo para a ferramenta automatizada ([guia/11-automacao.md](../guia/11-automacao.md)). Quando o mesmo achado aparece em dois jogos, ele é um candidato a virar padrão do porte ou da ferramenta.

| Aspecto | GH Classic | God of War | God of War II | Coffin | Bully | Midnight Club 3 | Ghost Rider |
|---|---|---|---|---|---|---|---|
| Console / recompilador | PS2 / PS2Recomp | PS2 / PS2Recomp (estendido) | PS2 / PS2Recomp (runtime do GoW I + GoW2-nativo-PS2) | Windows / nenhum (JavaScript) | Android arm64 / nenhum (a biblioteca original, por so-loader) | Xbox / xboxrecomp | PS2 / PS2Recomp (runtime do GoW I e II) |
| API gráfica do upstream | Vulkan (2 arquivos, ~5 mil linhas, 8 shaders) | OpenGL 4.3 core + extensões de 4.4/4.5 | OpenGL 4.3, a mesma do GoW I | WebGL 1 (PixiJS 4.5.4) | OpenGL ES (Mesa 26) | OpenGL | OpenGL 4.3, a mesma do GoW I |
| Desenho | renderer nativo (engine interceptado) | emulação do GS (GL) e do VU1 (CPU) | emulação do GS (GL) e do VU1 (CPU), como no GoW I | o próprio Pixi, sobre WebGL2 | o próprio motor do jogo | emulação do NV2A (GL) | emulação do GS (GL) e do VU1 (CPU) |
| Biblioteca de plataforma | SDL3 | raylib | raylib | nx.js | SDL2 e EGL, do bully-NX | SDL2 | raylib |
| Troca de thread do console | exceção C++ | EeScheduler do PS2Recomp | EeScheduler do PS2Recomp | — | — | — | EeScheduler do PS2Recomp |
| Arquivos gerados | 12.264 | — | 6.607 funções (mapa do GoW2-nativo-PS2) | — | — | — | 11.313 (mapa do ZarathosRecomp, corrigido) |
| Erros de compilador (arquivos) | 6 de ~220 | — | 0: a camada do Switch veio pronta do GoW I | — | — | — | — |
| Problemas de runtime do guia 06 | todos os 7 | — | nenhum novo | — | — | — | — |
| Problemas de runtime novos | scripts DTA lentos no boot | — | `argc`/`argv` e `ioman` do boot, pilhas de interrupção dentro da memória do jogo, `malloc` na fila do GS | — | — | — | comandos SIF, interrupção do SPU2, PATH3 mascarado, `switch` cortado no mapa |
| Linhas de renderer escritas | ~3.000 (renderer + frontend) | — | ~300 (texturas guardadas pelo conteúdo, troca de escala) | — | — | — | — |
| Wraps do jogo | 4 (`main`, `rereadGraphics`, `ownsControllers`, `lastGame`) | — | os do GoW I que citam endereço saíram; `frame_cap` com os endereços do 2 | — | — | — | — |
| Travadinha principal | leitura do disco setor por setor | — | microprograma da VU1 sem código nativo (8 fps até capturar tudo) | troca de cena (210 a 320 ms) | nosso registro de fps gravando no cartão (150 a 200 ms) | envio de texturas ao entrar em área nova (901 → 160 ms) | — |
| fps alvo / atingido | 30 / 30 | 30 / — | 30 / ~28 de média em jogo, 20–25 nas lutas pesadas (VU1 a 99%) | 60 / 59–60 | 30 / 29,9 no pátio | 30 / 27–30 nas corridas medidas | 30 / — |
| Disco no NSP | sim (instalação portátil) | — | sim, as duas camadas no romfs (8,6 GB) | sim (510 MB no romfs) | sim (2,9 GB no romfs) | não: os arquivos ficam no cartão | — |
| Duração do porte | 2 dias | — | 1 dia, do zero ao NSP definitivo | 1 dia | 1 noite, sobre um carregador pronto | 1 dia, sobre um porte pronto | — |
