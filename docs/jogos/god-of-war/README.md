# God of War e God of War II (God of War Collection, PS Vita)

Ficha de **estudo**. O porte ainda não começou neste repositório. Existe um porte de terceiros, pronto e funcionando no console: [gerisson1996/gow-collection-nx](https://github.com/gerisson1996/gow-collection-nx) (v1.4-nx, novembro de 2026). Esta pasta registra o que aprendemos lendo esse porte, para (1) alimentar o guia e (2) servir de ponto de partida quando formos gerar os NSPs.

O conhecimento extraído foi separado assim:

| Doc | Assunto |
|---|---|
| [referencia.md](referencia.md) | o projeto de referência: cadeia de build, dependências, layout no SD, opções, o que falta para reproduzir |
| [runtime.md](runtime.md) | recompilação ARMv7 → C, HLE do Vita, camada `platform/nx`: memória, threads, clocks, áudio, entrada, E/S, falhas |
| [renderer.md](renderer.md) | GXM → deko3d e GXM → Vulkan (NVK): shaders, sincronização, pós-processamento, FSR, geração de quadros |
| [launcher.md](launcher.md) | launcher, mod menu, troféus, atualizador, CI, empacotamento |
| [nsp.md](nsp.md) | plano para gerar os NSPs, com o que muda em relação ao NRO |

O que é genérico subiu para o [guia](../../guia); aqui fica o caso concreto.

## Ficha

| Campo | Valor |
|---|---|
| Upstream | runtime e recompilador: **vitaRT** (`luisxl15/vitaRT`, commit `63d899f`), hoje **fora do ar** (o GitHub responde 404 desde dezembro de 2026). Camada do Switch: `gerisson1996/gow-collection-nx` (MIT, segundo o README; o GitHub não reconhece a licença). Versão de PC do mesmo autor do vitaRT: `luisxl15/GOD-OF-WAR-HD-COLLECTION` |
| Console original | PlayStation Vita (a coletânea de Vita é ela mesma um porte dos jogos de PS2/PS3) |
| Recompilador | vitaRT / `vitarecomp`: estático, ARMv7/Thumb → C, uma função C por função do jogo |
| Disco de entrada | PKG americano **PCSA00126** + licença `work.bin` (decriptação feita no PC). O ISO de PS2 **não** serve |
| Módulos recompilados | `gow1`, `gow2`, `libc`, `libfios2` (os dois últimos iguais nos dois jogos) |
| API gráfica do console | GXM (GPU do Vita), com shaders USSE/GXP |
| Como desenha | **tradução da API do console** (`sceGxm*` → deko3d ou Vulkan). Não é renderer nativo interceptado como no GH, nem emulação de chip |
| Fronteira quadro/desenho | a fila de operações `RecOp` entre a thread `Render` do jogo e a thread de gravação |
| RAM do console | um bloco único apontado por `arc_mem`; o código gerado acessa `arc_mem + endereço` |
| Threads do console | threads reais do Horizon, uma por thread do Vita (HLE do kernel sobre primitivas da libnx) |
| Janela, entrada, áudio | libnx direto: `NWindow`, `PadState`, `audout`. Sem SDL |
| Código do jogo | gerado no PC a partir do PKG do usuário |
| Shaders | GXP → SPIR-V no PC (ferramentas do vitaRT); SPIR-V → DKSH no PC (`spirv-cross` + `uam`). GoW1: ~4.700 programas; os dois jogos: ~9.700 |
| Dados no SD | ~4 GB em `sdmc:/switch/gow-nx/` (jogo decriptado, `shaders.pak`, `shaders_dk.pak`, saves, logs) |

## Estado neste repositório

| Etapa | Estado |
|---|---|
| Estudo do porte de referência | feito (2026-12-10) |
| Fonte do vitaRT no commit `63d899f` | **bloqueio**: o repositório saiu do ar. Precisamos de uma cópia (clone de alguém, release, fork) |
| PKG `PCSA00126` + `work.bin` | depende do usuário |
| NVK estático para Switch (`libnvk.a`) | a obter ou compilar; ou um patch que tire o Vulkan do link |
| NRO | não começado |
| NSP | plano em [nsp.md](nsp.md) |

## Números do porte de referência (Switch real, portátil)

| Jogo | Configuração | Resultado |
|---|---|---|
| GoW II | CPU 1020, 1x, 30 fps | 23–25 fps no início; **30 fps estáveis** depois das otimizações de CPU |
| GoW I | Vulkan, 720p, GPU 307 MHz (v1.2) | ~22 fps → ~45–60 fps |
| GoW I | deko3d, 1271x720, FSR, GPU 460,8 MHz, geração de quadros 1/2 | 30 quadros reais → 60 na tela; GPU ~9–10 ms na cena + ~9,5–10 ms na geração |

## Comparação com o GH Classic (para a matriz)

| Aspecto | GH Classic | God of War (referência) |
|---|---|---|
| Console / recompilador | PS2 / PS2Recomp | Vita / vitaRT |
| Linguagem do código gerado | C++ | C |
| Desenho | renderer nativo do engine | tradução da API gráfica (GXM) |
| Shaders | 8, GLSL do upstream | ~9.700, traduzidos do console, coletados jogando |
| Biblioteca de plataforma | SDL3 | libnx direto |
| Troca de thread do console | exceção C++ | threads reais |
| Vários executáveis do console no mesmo NRO | não | sim: módulos ligados com símbolos renomeados (`objcopy --redefine-sym`) |
| fps alvo / atingido | 30 / 30 | 30 / 30 (60 na tela com geração de quadros) |
