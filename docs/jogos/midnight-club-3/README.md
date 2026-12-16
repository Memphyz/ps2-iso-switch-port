# Midnight Club 3: DUB Edition Remix (Xbox)

Porte do Remix de **Xbox original** pelo [mcdub3-nx](https://github.com/laureladastra/mcdub3-nx), que já roda no Switch. O trabalho aqui é compilar do disco do usuário, otimizar para o Mariko e empacotar em NSP. Começado em 2026-12-16.

## Por que a versão de Xbox

O disco que o usuário tinha é o de PS2 (SLUS-21355). Não achamos recompilação pronta dele: seriam necessários mapa de funções, stubs e a emulação do GS e da VU1, que no [God of War II](../god-of-war-2/README.md) já limita o fps. O disco de PS2 **não serve** para este port, nem os saves de PS2.

## Ficha

| Campo | Valor |
|---|---|
| Upstream | `upstream/mcdub3-nx`, commit `60d033e` (2026-11-06, depois da v1.1.0), MIT. Repositório arquivado pelo autor |
| Console original | Xbox (x86) |
| Recompilador | xboxrecomp, embutido no upstream (`xboxrecomp/`, licença própria) |
| API gráfica do upstream | OpenGL (`nv2a_gl`) numa thread própria; há um caminho Vulkan, que o autor mediu em 14 fps e abandonou |
| Como desenha | emulação do chip gráfico: executa os comandos do NV2A em OpenGL |
| Janela, entrada, áudio | SDL2; vídeos Bink pelo FFmpeg |
| ARM | sim, é o alvo do upstream |
| Discos | Remix USA ou EUR, sem modificação (o hash do `default.xbe` é conferido) |

## Estado

| Etapa | Estado |
|---|---|
| Ambiente e scripts | prontos ([build.md](build.md)) |
| Código do jogo | disco USA traduzido em 2026-12-16: 89 arquivos, 163 MB de C, menos de 6 min |
| Boot no console | de primeira; menus, Arcade, carreira e uma corrida completa, sem crash |
| Controles do PS2 | prontos; mapa conferido na tela de controles do jogo |
| Desempenho | build de desempenho de 2026-12-16 pronta: 30 fps na maior parte; cenas de 1500 a 1850 desenhos passaram de 25 para 27 a 30 |
| NSP | instalado em 2026-12-16 (`01004D4333C10000`, 35 MB); abre, carrega o perfil e grava ([build.md](build.md#4-nsp)) |
| Soak de 30 min, dock, espera | não feitos |

## Desempenho

Medido em 2026-12-16 no Mariko, portátil, 720x480 interno (`RECOMP_FPS_LOG=1`, `MC3_PERF=10`). O teto do jogo é 30.

| | CPU 1020 / GPU 307 (padrão) | CPU 1963 / GPU 921 / memória 1600 |
|---|---|---|
| Cidade, Arcade | 18 a 25 fps | 27,7 a 30 fps |
| Corrida da carreira | não medido | 25,0 a 27,8 fps |

- **O upstream não pede clock nenhum.** `switch/mc3/src/nx_clock.c` pede o máximo e confere a cada segundo, como no God of War.
- **O limite na corrida era a thread de OpenGL (antes da build de desempenho):** 97% de um núcleo, 0% ociosa, cerca de 35 ms por quadro quando o teto pede 33,3. São 1630 desenhos por quadro: 16,7 ms nas chamadas de desenho, 6,2 em vértices, 5,2 em uniforms, 3,3 em texturas. A GPU fica em 24,6 ms e a thread do jogo em 69%.
- **Travadas:** as maiores com causa no log são shader compilado na primeira vez (460 e 685 ms) e envio de texturas no carregamento (318 ms).

Do autor, num Switch V1: 27,5 fps numa corrida na chuva (v0.5.0). O fork [Vilo187/mcdub3-nx](https://github.com/Vilo187/mcdub3-nx) anuncia 45 a 60 fps com overclock, só na DUB Edition comum; serve de fonte de otimizações.

### Build de desempenho (2026-12-16)

Mesma cena (Arcade, San Diego, carro parado), CPU presa em 1020 MHz com `MC3_CPU_MHZ=1020`: em clock cheio a cena já bate no teto de 30 e não mostra diferença. Cada linha soma as de cima.

| Mudança | fps | Onde |
|---|---|---|
| ponto de partida | 24,2 a 25,1 | |
| driver do Mesa numa thread própria | 24,6 a 25,4 | `nx_gl.c` (`MC3_GL_DRIVER_THREAD=0` desliga) |
| lock do guest que acorda só o próximo | 26,8 a 27,3 | `patches/guest-lock.patch`, `nx_gil.c` |
| lock por prioridade e thread do jogo em 58 | 27,8 a 28,4 | `nx_gl.c` (`RECOMP_GIL_EAGER=0`, `MC3_GAME_PRIO=59`) |

- **A thread do driver sozinha não subiu o fps nesta cena.** Ela levou a thread de OpenGL de 0% para 47% de folga (desenho de 17,1 para 4,5 ms por quadro) e o limite passou para a thread do jogo. Continua valendo porque, na corrida, a de OpenGL estava em 97% de um núcleo.
- **Um quarto do tempo da thread do jogo era o lock do guest:** cada troca acordava todas as threads, que brigavam pelo mesmo mutex. Detalhe genérico em [09-desempenho](../../guia/09-desempenho.md).
- **Não ajudou:** juntar os ponteiros de vértice em bindings (`glBindVertexBuffer`): 10,3 contra 10,4 ms. Retirado.
- **Não medido em separado:** `MESA_NO_ERROR=1`, ligado por padrão.
- **O que sobra de espera** é `sub_004163C0`, o laço do D3D que espera a GPU.

**Sessão do usuário em clock cheio** (2026-12-16, 10 min, cidade e corrida, batidas e nitro), comparada com a corrida antiga pelo número de desenhos por quadro, em janelas de 10 s:

| Desenhos por quadro | Antes | Agora |
|---|---|---|
| 1500 a 1850 | 25,0 a 25,1 fps (3 janelas) | 27,2 a 29,9 fps (5 janelas) |
| 2591 (pior cena já vista) | não houve | 23,3 fps (1 janela) |
| Mediana da sessão | 29,9 | 30,0 |

- **Nenhum crash.** O áudio não ficou sem dados.
- **O limite na pior cena voltou a ser a thread de OpenGL:** 0% ociosa, com 14,4 ms por quadro só em uniforms e 8,7 em vértices. A GPU fica em 28,1 ms. Próximo alvo: os uniforms.
- **Travadas:** as maiores (901 e 648 ms) foram ao entrar numa área nova, com 375 e 246 texturas enviadas de uma vez e shaders compilados pela primeira vez.

### Segunda build de desempenho (2026-12-16)

Cena pesada e repetível: largada da corrida "Rites of Passage" (Arcade), carro parado, CPU presa em 1020 MHz, cerca de 1050 desenhos por quadro. Cada build juntou várias mudanças, então o ganho de cada uma não foi separado.

| Build | fps | Uniforms | Texturas |
|---|---|---|---|
| ponto de partida (primeira build) | 21,8 a 22,2 | 8,0 ms | 3,5 ms |
| fila própria no lugar da do Mesa, thread do jogo em 58, funções quentes juntas, ponteiro de thread lido no lugar | 25,5 a 26,4 | 9,7 ms | 3,8 ms |
| só os uniforms que mudaram (`RECOMP_GL_LEAN=1`) | 25,9 a 27,0 | 5,9 ms | 3,1 ms |
| mais texturas no driver, buffers reaproveitados, checagem em quartos (1103 desenhos) | 25,2 a 26,4 | 5,5 ms | 2,9 ms |

A variação entre rodadas da mesma build é de cerca de 1 fps, e o número de desenhos muda de uma rodada para outra: diferenças menores que isso não provam nada.

**Travada de textura** (a mesma sempre, no quadro 643: 507 texturas, 3,9 MB), CPU em 1020 MHz:

| | Quadro | Em texturas |
|---|---|---|
| antes | 788 ms | 589 ms |
| envio na thread do driver | 800 ms | 525 ms |
| mais buffers reaproveitados (`nx_bo.c`) | 437 ms | 228 ms |

- **O custo era criar memória de GPU:** o nouveau cria, zera e apaga um buffer temporário para cada nível de cada textura. Detalhe em [09-desempenho](../../guia/09-desempenho.md#travada-ao-enviar-texturas-no-nouveau).
- **Verificação de mudança:** o renderer relia 256 palavras de cada textura por quadro, quase todas fora do cache. Agora relê um quarto por quadro (`patches/renderer-queue.patch`): conteúdo novo aparece na hora, uma mudança de poucas palavras em até quatro quadros.
- **`FLIP_STALL`:** a cada poucos minutos o aviso de quadro terminado se perde e o upstream esperava 250 ms. Acontece também no NRO original. `patches/flip-stall.patch` desiste em 75 ms: 5 min de corrida do bot sem nenhuma travada de 250 ms. A causa da perda não foi achada.
- **Não feito:** tirar a cópia dupla de vértices. A primeira cópia é a que paga o cache frio, então o ganho estimado era de 1 a 2%.

**Segunda sessão do usuário** (7 min, clock cheio), sem crash novo:

| | Primeira build | Segunda build |
|---|---|---|
| Cerca de 1560 desenhos por quadro | 28,6 a 29,7 fps | 29,5 a 30 fps |
| Uniforms nessa cena | 7,8 a 9,9 ms | 3,6 a 3,9 ms |
| Folga da thread de OpenGL | 14 a 27% | 30 a 35% |
| 1730 a 1844 desenhos | 27,6 a 29,2 fps | 27,2 fps (1 janela) |
| Maior travada com textura | 901 ms (375 texturas) | 160 ms (77 texturas) |

As sessões não passaram pelas mesmas ruas: a cena de 2591 desenhos (21,8 a 23,3 fps) não se repetiu, então o ganho no pior caso ainda não está medido.

## Controles do PS2

O disco de Xbox ainda traz as tabelas do PS2 (`tune/controller/psx2_controls_automatic_a.map`, em `assets_x.dat`, pacote "Dave" com deflate e nomes em 6 bits). Elas são idênticas às do ISO de PS2. `switch/mc3/tools/ps2_controls.py` lê a tabela e põe cada botão no botão do Switch de mesma posição:

| Ação | PS2 | Switch |
|---|---|---|
| Acelerar / frear | X / quadrado | B / Y |
| Freio de mão / transferir peso | R1 / L1 | R / L |
| Nitro / olhar para trás | R2 / L2 | ZR / ZL |
| Câmera / faróis | triângulo / círculo | X / A |

- **Tabela padrão:** `switch/mc3/src/ps2_controls.c` troca o registro no buffer de leitura (`xbox_file_read_hook`); os dados no cartão não mudam. `MC3_PS2_CONTROLS=0` volta ao do Xbox.
- **Perfil já criado:** guarda uma cópia do mapa (40 pares de inteiros em `0x4` e em `0x144`) e precisa de `ps2_controls.py profile <arquivo>`, que assina o arquivo de novo.
- Nos menus, A confirma e B volta.

**Armadilha:** com os Joy-Cons encaixados, o controle virtual do `nxagent` é o jogador 2. Uma partida começada por ele fica sem comando quando ele sai. Antes de entregar o console, reabra o jogo e use `detach`.
