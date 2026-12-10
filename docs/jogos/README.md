# Jogos portados

Uma pasta por jogo, com o que só vale para ele. Para começar um jogo novo, copie [\_modelo.md](_modelo.md) para `docs/jogos/<id>/README.md`.

| Jogo | Console | Recompilador | Estado | Ficha |
|---|---|---|---|---|
| GH Classic (Guitar Hero II, GH1, Rocks the 80s) | PS2 | PS2Recomp | jogável a 30 fps; NSP gerado, aguardando teste | [gh-classic](gh-classic/README.md) |
| God of War e God of War II (God of War Collection) | PS Vita | vitaRT | estudo de um porte de terceiros (gow-nx); NSP planejado | [god-of-war](god-of-war/README.md) |

## Matriz comparativa

Uma coluna por jogo. É a base de estudo para a ferramenta automatizada ([guia/11-automacao.md](../guia/11-automacao.md)). Quando o mesmo achado aparece em dois jogos, ele é um candidato a virar padrão do porte ou da ferramenta.

A coluna do God of War descreve o porte de terceiros que estudamos, não um porte feito aqui. "?" é o que o repositório dele não diz.

| Aspecto | GH Classic | God of War (gow-nx, estudado) |
|---|---|---|
| Console / recompilador | PS2 / PS2Recomp | Vita / vitaRT |
| API gráfica do upstream | Vulkan (2 arquivos, ~5 mil linhas, 8 shaders) | GXM do console, traduzida para deko3d ou Vulkan (NVK estático); ~9.700 shaders traduzidos |
| Desenho | renderer nativo (engine interceptado) | tradução da API gráfica do console |
| Biblioteca de plataforma | SDL3 | libnx direto |
| Troca de thread do console | exceção C++ | threads reais do Horizon |
| Arquivos gerados | 12.264 | ? (uma função C por função ARMv7; 4 módulos) |
| Erros de compilador (arquivos) | 6 de ~220 | ? |
| Problemas de runtime do guia 06 | todos os 7 | ? |
| Problemas de runtime novos | scripts DTA lentos no boot | os de 8 a 12 do guia 06 (saída pelo hbloader, threads destacadas, E/S na RAM emulada, FFmpeg e `sdmc:`, `pread`) |
| Linhas de renderer escritas | ~3.000 (renderer + frontend) | ~2.500 (deko3d) + ~2.000 (Vulkan), em patch |
| Wraps do jogo | 4 (`main`, `rereadGraphics`, `ownsControllers`, `lastGame`) | `fsFs*` da libnx (diagnóstico); o resto em patches |
| Travadinha principal | leitura do disco setor por setor | CPU do runtime (base da RAM recarregada, notificações à toa) e cópias de alvo na GPU |
| fps alvo / atingido | 30 / 30 | 30 / 30 (60 na tela com geração de quadros) |
| Disco no NSP | sim (instalação portátil) | não (o porte só gera NRO; dados no SD) |
| Duração do porte | 2 dias | ? (v1.0 a v1.4 em cerca de um mês) |
