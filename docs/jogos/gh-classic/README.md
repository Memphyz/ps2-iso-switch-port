# GH Classic (Guitar Hero II, PS2)

Primeiro jogo portado com este repositório. Tudo aqui é específico dele; as técnicas gerais estão em [docs/guia](../../guia).

## Ficha

| Campo | Valor |
|---|---|
| Upstream | [noahbaxter/GHClassic](https://github.com/noahbaxter/GHClassic), submódulo em `upstream/GHClassic`, commit `4432149` (v0.9.2) |
| Console original | PlayStation 2 |
| Recompilador | PS2Recomp (estático, MIPS R5900 → C++) |
| API gráfica do upstream | Vulkan, isolada em 2 arquivos (`src/host/scene_renderer.cpp`, `vulkan_frontend.cpp`; cerca de 5 mil linhas) + 8 shaders GLSL |
| Como desenha | **renderer nativo**: intercepta o engine Milo da Harmonix (`PsMat::Select`, meshes, partículas); o GS e as VU1 ficam fora do caminho principal |
| Fronteira quadro/desenho | `src/render/frame.h` (`Frame`, `Camera`), sem tipos Vulkan |
| RAM do PS2 | `new uint8_t[]` simples (`ps2_memory.cpp`), sem fastmem |
| Threads do PS2 | uma thread executora; a troca de thread do PS2 usa **exceção C++** (`EeDispatcherTransfer`) |
| Janela, entrada, áudio | SDL3, 102 funções em `host/` |
| ARM | sim, o PS2Recomp traz o sse2neon |
| Dependência escondida | `ps2_host_backend.h` inclui `raylib.h`; o pad lê teclado pelo raylib |
| Código só de um SO | pouco: log de crash, caminhos, atualização automática |
| Código do jogo | gerado do ISO do usuário em tempo de build |
| Discos | GH II (obrigatório); GH1 e Rocks the 80s montados por cima dele (`content/games.h`) |

## Estado (2026-12-11)

| Etapa | Estado |
|---|---|
| Build sem editar o upstream | feito |
| Boot no console | feito; chega aos menus e às músicas |
| Entrada e áudio | feitos |
| Renderer deko3d | sombreamento do PS2 feito; visual do 360 escrito, ainda não visto no console |
| Desempenho | 30 fps na música; o carregamento de ~9 s no início de cada música segue em aberto |
| NRO | feito |
| NSP leve e completos (um por jogo) | feitos; o completo do Rocks the 80s rodou 21 músicas em 47 min ([desempenho.md](desempenho.md#edição-gh80s-a-30-fps-2026-12-09-segunda-sessão)) |

## Documentos

| Doc | Assunto |
|---|---|
| [build.md](build.md) | geração do código (comando, símbolos), PS2Recomp no PC, erros de compilador deste upstream |
| [boot.md](boot.md) | o que foi específico do GH no primeiro boot: scripts DTA lentos, controles, `ownsControllers` |
| [renderer.md](renderer.md) | o `SceneRenderer` do GH em deko3d: sombreamento do PS2, visual do 360, o que falta |
| [desempenho.md](desempenho.md) | os números das músicas, a rodada instrumentada e o que cada correção resolveu |
| [nsp.md](nsp.md) | IDs, edições GH2/GH1/80s, wraps de `main` e `lastGame`, ícones |

## Tempo e esforço (para a matriz)

| Data | O que foi feito |
|---|---|
| 2026-12-08 | ambiente, build sem editar o upstream, sondagem no console, código gerado |
| 2026-12-09 | primeiro boot (incluindo o problema do sse2neon), renderer deko3d, travadinhas com uma rodada instrumentada, NSP leve e completos |

Com assistência de IA e um console de teste na rede, o porte inteiro levou dois dias de calendário. O que mais custou: o problema do sse2neon, que precisou ler o disassembly, e o renderer.

| Medida | Valor |
|---|---|
| Arquivos gerados | 12.264 (lotes de 32 no unity build) |
| Recompilar todo o código gerado | uns 30 min |
| NRO / NSP leve | ~100 MB / ~45 MB |
| Erros de compilador no upstream | 6 arquivos de cerca de 220 |
| Linhas do renderer reescrito | ~2.100 (`nx_scene_renderer.cpp`) + ~870 (`nx_frontend.cpp`) |
