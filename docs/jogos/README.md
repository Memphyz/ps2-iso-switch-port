# Jogos portados

Uma pasta por jogo, com o que só vale para ele. Para começar um jogo novo, copie [\_modelo.md](_modelo.md) para `docs/jogos/<id>/README.md`.

| Jogo | Console | Recompilador | Estado | Ficha |
|---|---|---|---|---|
| GH Classic (Guitar Hero II, GH1, Rocks the 80s) | PS2 | PS2Recomp | jogável a 30 fps; NSP gerado, aguardando teste | [gh-classic](gh-classic/README.md) |

## Matriz comparativa

Uma coluna por jogo. É a base de estudo para a ferramenta automatizada ([guia/11-automacao.md](../guia/11-automacao.md)). Quando o mesmo achado aparece em dois jogos, ele é um candidato a virar padrão do porte ou da ferramenta.

| Aspecto | GH Classic |
|---|---|
| Console / recompilador | PS2 / PS2Recomp |
| API gráfica do upstream | Vulkan (2 arquivos, ~5 mil linhas, 8 shaders) |
| Desenho | renderer nativo (engine interceptado) |
| Biblioteca de plataforma | SDL3 |
| Troca de thread do console | exceção C++ |
| Arquivos gerados | 12.264 |
| Erros de compilador (arquivos) | 6 de ~220 |
| Problemas de runtime do guia 06 | todos os 7 |
| Problemas de runtime novos | scripts DTA lentos no boot |
| Linhas de renderer escritas | ~3.000 (renderer + frontend) |
| Wraps do jogo | 4 (`main`, `rereadGraphics`, `ownsControllers`, `lastGame`) |
| Travadinha principal | leitura do disco setor por setor |
| fps alvo / atingido | 30 / 30 |
| Disco no NSP | sim (instalação portátil) |
| Duração do porte | 2 dias |
