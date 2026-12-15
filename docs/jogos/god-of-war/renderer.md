# God of War: o renderer do GS no Switch

O GS do upstream é um renderer OpenGL 4.3 (`ps2xRuntime/src/lib/gs/gpu/`) que roda em threads próprias, com contextos compartilhados com o da janela (raylib sobre SDL3). No Switch, o OpenGL é o do switch-mesa 20.1 (nouveau, NV120). Este arquivo junta o que foi preciso para ele rodar e o que ainda o deixa lento.

## Estado em 2026-12-11

Tela de título e abertura (cena em tempo real e vídeo) com a imagem correta, a **22-25 quadros do jogo por segundo**. A meta é 30.

| Passo | Quadros do jogo por segundo (tela de título) |
|---|---|
| GS por software (`PS2X_GS_RENDERER=sw`) | < 1 |
| GS na GPU sem a trava GL | a GPU falha em segundos (erro 2520-0000) |
| com a trava GL, escala 2x (padrão do PC) | 0,5; tela magenta |
| escala 1x | 2 |
| `%` inteiro trocado por máscara no shader (`GOW_GL_FS_PATCH=1`) | 16 com o host a 1,8 Hz; magenta (veja a apresentação abaixo) |
| quadros pela RAM (`PS2X_GS_DIRECT_PRESENT=0`) | 20-21; imagem certa |
| VU1 rápido e encadeado (`GOW_VU1_FAST=1`, `GOW_VU1N_CHAIN=1`) | 22-23 |
| envio de texturas e leitura do quadro por compute shader (`gs_upload.cpp`, `gs_readback.cpp`) | 24-25 |

Tetos medidos na mesma tela: shader do GS trocado por um trivial (`GOW_GL_FS_TRIVIAL=1`), 30,7; desenhos descartados (`PS2X_GS_DISCARD_DRAWS=1`), 34,5, com o VU1 a 94%. Na escala 0,5x, 28. **O que falta é o custo do shader de fragmento do GS na GPU**: a thread do GS passa 30% do tempo esperando a GPU acabar o quadro anterior.

### Jogo (o navio, primeira luta)

`sh switch/gow/tools/to_ship.sh <segundos> CHAVE=valor ...` abre o jogo, escolhe New Game e Hero pelo nxagent (o botão de baixo é o B do Switch, porque o SDL3 mapeia por posição) e espera a abertura e o vídeo, cerca de dois minutos. O jogo, a abertura e o vídeo aparecem corretos. A taxa de uma partida varia muito com a cena (o mesmo ajuste deu 17 e 11,8): para comparar ajustes, use `sh switch/gow/tools/ab_ship.sh <rodadas> <segundos> "CHAVE=valor ..." "-"`, que alterna as configurações e dá a média de cada uma. Com `AB_SCENE=title`, o script mede a tela de título, que dá a mesma imagem toda vez (±0,2 fps entre rodadas contra ±3 no navio): é o banco para mudanças no GS e na VU1. As janelas acima de 45 Hz ficam de fora, porque são a tela de morte (o Kratos morre parado no navio, e a tela roda a 60). `sh switch/gow/tools/ab_build.sh <rodadas> <segundos> <main.nso>` compara o executável do NSP instalado com outro, posto como substituição de exefs.

| Configuração | Quadros por segundo |
|---|---|
| a mesma da tela de título (24-25 lá) | 7-7,2; VU1 96% ocupado (45% disso esperando espaço na fila do GS), GS 99% |
| thread do GS livre também no núcleo 0 (`NX_THREAD_CORES=3:0:7`) | 8 |
| idem, escala 0,5x | 9,5 |
| espera do readback sem spin e com a trava GL solta, buffer não coerente, quadro novo só quando o jogo troca de quadro (`present_on_flip.cpp`) | 9 |
| sem o limitador da raylib (`TOBIICHI_VENTANA_FPS=0`, `TOBIICHI_VSYNC=1`: o `WaitTime` dela é spin no Switch) | 9,4-9,8 |
| fila do GS mais funda (`PS2X_GS_QUEUE_CHUNKS=32`) e latch numa thread própria | 11,7-12,2 |
| apresentação posta na fila do GS (`GOW_ASYNC_PRESENT=1`, `switch/gow/patches/async-ram-present.patch`) | 12,5-12,8 de média em 3 rodadas (de 7 a 15 por partida); quadro na tela ~25 ms depois do flip |
| alocador por classes do GH (`switch/src/nx_malloc.cpp`): o EE passava ~9% na trava do `malloc` do newlib, montando o `std::deque` de eventos do `EeScheduler` a cada passada | ~12,7 com o profiler ligado (antes ~10); as esperas do EE caíram de 41% para 18% |

Tetos no navio: shader trivial (`GOW_GL_FS_TRIVIAL=1`), 9,8; desenhos descartados (`PS2X_GS_DISCARD_DRAWS=1`), 14,6. Sem custo nenhum de GPU, a CPU (VU1 e a thread do GS) não passa de ~15: um renderer novo sozinho (deko3d) não leva a 30. Os clocks já estão no máximo (CPU 1785 MHz, GPU 921 MHz, memória 1600 MHz).

Orçamento por thread no navio, a 8,3 quadros por segundo (perfil por amostragem, `GOW_NX_PROFILE=1`):

| Thread | Trabalho | Esperando | Teto se as outras fossem instantâneas |
|---|---|---|---|
| EE (código do jogo) | ~50% | ~50% (filas e semáforos) | ~16 quadros por segundo ou mais |
| VU1 | ~55% | ~42% (espaço na fila do GS) | ~15 |
| GS | ~55% | ~45%: fence do quadro anterior 16%, trava GL 8%, mutex da fila 11% | ~15 |
| GPU | atrasada um quadro em relação ao GS | | |

Para 30 quadros por segundo no jogo, o VU1 e o GS precisam ficar cerca de duas vezes mais rápidos, e a GPU também. Os ajustes deste porte (shader, envios, leitura, núcleos) não chegam a isso: falta reduzir o trabalho por vértice e por primitiva do GS (~82 mil primitivas por quadro, montadas uma a uma em `SubmitRun` → `submit` → `addVertex`, com conta em `double`) e o custo dos blocos do VU1 (despacho e temporização entre blocos curtos: ~9 pares por bloco).

No jogo, o limite é a CPU da thread do GS, não o preenchimento de pixels: ela passa ~45% do tempo esperando (um mutex da fila, a fence do quadro anterior, a trava GL) e o resto montando lotes e vértices (`submit`, `addVertex`, `memcpy`).

Bissecção do custo do shader (ganho sobre 24,9 em cada experimento, só para medir; a imagem sai errada):

| Experimento (`GOW_GL_FS_PATCH`) | Quadros por segundo |
|---|---|
| 4: paleta com um só texel em vez de filtro bilinear à mão (8 leituras) | 26,6 |
| 8: sem leitura do destino para blend | 25,1 |
| 16: sem derivadas nem preparo do anisotrópico | 25,3 |
| 32: caminhos raros (reinterpretação, profundidade como textura, alias de Z, teste de alfa do destino, anisotrópico) dobrados em constantes | 26,3 |

O custo está espalhado pelo ubershader, sem um ponto dominante. O próximo passo é uma variante leve do programa, sem os caminhos raros, usada nos desenhos que não precisam deles, e o filtro da paleta mais barato.

## Como o renderer foi posto para rodar

### Contextos EGL (`switch/gow/src/glfw_egl.cpp`)

- **O `eglBindAPI` vale por thread.** Toda thread começa em OpenGL ES. O GS cria seus contextos em threads próprias, e lá um pedido de OpenGL desktop é recusado, em todas as versões de 4.6 a 4.3. O renderer então caía no modo de quadros pela RAM e a tela ficava preta. A correção é chamar `eglBindAPI(EGL_OPENGL_API)` antes de cada `eglCreateContext` e `eglMakeCurrent`.
- **Sem pbuffer.** O switch-mesa não tem config com `EGL_PBUFFER_BIT`: o `eglChooseConfig` devolve 0 configs e `EGL_SUCCESS`. Os contextos do GS ficam sem superfície (`EGL_KHR_surfaceless_context`, presente) e desenham só em FBOs.
- **O contexto do host é o do SDL.** O raylib cria a janela pelo SDL3, sobre EGL. O `glfwGetCurrentContext` do shim, quando nenhum contexto dele está ativo, embrulha o `eglGetCurrentContext()` do SDL como janela do host, e os contextos do GS compartilham com ele. Assim a apresentação usa texturas compartilhadas, sem passar pela RAM.

### A trava GL (`switch/gow/src/gl_lock.cpp`, `gl_lock_thunks.S`)

- **Sintoma:** com o GS na GPU, o sistema fechava o jogo em poucos segundos com "O software foi fechado porque ocorreu um erro", sem crash report. O relatório em `atmosphere/erpt_reports` trazia `ErrorCode 2520-0000` e os campos `GpuErrorChannelId`, `GpuErrorAruId` e `GpuErrorType` (valor 4).
- **Causa:** no nouveau do Mesa 20.1, os contextos de uma tela compartilham o mesmo pushbuffer, e não há trava para isso (o bloqueio por tela entrou no Mesa 22.3). Duas threads enviando comandos ao mesmo tempo corrompem o fluxo de comandos.
- **Correção:**
  - **Trampolins:** cada função GL que o runtime (pelo `glfwGetProcAddress`) ou o raylib (pelo `SDL_GL_GetProcAddress`, com `-Wl,--wrap`) obtém é trocada por um trampolim em assembly. Ele toma uma trava única, chama a função real e solta a trava. O trampolim salva x0-x7 e d0-d7 e copia 64 bytes de argumentos de pilha, o que cobre funções de até 15 argumentos, como `glCopyImageSubData`.
  - **Funções EGL:** `eglMakeCurrent`, `eglSwapBuffers`, `eglCreateContext` e `eglDestroyContext` também tomam a trava, com `-Wl,--wrap`.
  - **Trava "pegajosa":** quem a segura fica com ela por uma fatia de tempo (`GOW_GL_SLICE_US`, 2000 por padrão). A cada troca, o nouveau reenvia o estado inteiro do contexto que entra.
- **Esperas pela GPU:** a espera por um buffer de tela livre (`nwindowDequeueBuffer`, chamada pelo winsys EGL) solta a trava (`GOW_GL_UNLOCKED_WAITS=1`, o padrão). Soltar também a espera de fences do `libdrm_nouveau` (`nvFenceWait`, valor 2) trouxe de volta o erro 2520.

### Apresentação pela RAM

O renderer do PC entrega o quadro ao host por uma textura compartilhada entre contextos, com fences para saber quando ela está pronta. No switch-mesa, os contextos são criados como compartilhados (`eglCreateContext` com o do host aceita), mas um `GLsync` criado no contexto do GS dá `GL_WAIT_FAILED` no do host: o host nunca pega um quadro e a tela fica magenta (`[gow-present] ... fresh=0 unavailable=N`). O diagnóstico `GOW_GL_SYNC_DIAG=1` conta os resultados de `glClientWaitSync` e mostrou isso. Por isso, no Switch, o padrão é `PS2X_GS_DIRECT_PRESENT=0`: o GS lê o quadro para a RAM e o host o envia de novo à GPU.

Becos sem saída para evitar essa ida e volta pela RAM:
- **Fence tratado como sinalizado** (`GOW_GL_SYNC_ASSUME=1` no shim, `glfw_egl.cpp`): o host passa a pegar os quadros, mas a textura compartilhada sai preta. Os contextos não compartilham objetos, embora o `eglCreateContext` aceite o contexto de compartilhamento.
- **EGLImage** (exportar a textura do GS e importá-la no contexto do host): o EGL do switch-mesa só anuncia `EGL_KHR_config_attribs EGL_KHR_create_context EGL_KHR_get_all_proc_addresses EGL_KHR_surfaceless_context`. O `eglCreateImageKHR` devolve `EGL_NO_IMAGE_KHR` com `EGL_SUCCESS`. O GL também não tem `GL_EXT_memory_object` nem nada que importe memória de outro contexto.

### Leitura do quadro e envio de texturas sem esperar a GPU

No nouveau do switch-mesa, `glReadPixels` e `glTexSubImage2D` passam pela CPU: o driver aloca um buffer temporário (dois ioctls) e espera a GPU acabar de usar a memória. Usar um PBO não muda nada, porque esse nouveau não tem cópia por blit, e o Mesa mapeia a textura do mesmo jeito. Assim, a CPU e a GPU se revezavam, em vez de trabalhar juntas.

- **`switch/gow/src/gs_upload.cpp`:** intercepta o `glTexSubImage2D` do GS. Os pixels vão para um anel de 32 MB mapeado de forma persistente, e um compute shader os grava na textura (buffer texture sobre o anel, `imageStore` no destino). O anel tem 8 pedaços com uma fence cada. Formatos cobertos: RGBA8, R8 (índices de paleta) e RG16UI; o resto vai pelo driver. `GOW_GL_GPU_UPLOAD=0` desliga.
- **`switch/gow/src/gs_readback.cpp`:** intercepta só o `glReadPixels` de `GSHwBackend::Present`, reconhecido pelo endereço de retorno. Um compute shader copia o quadro para um buffer mapeado, e o hook devolve a cópia do quadro anterior: o quadro na tela fica um quadro atrasado, e a CPU prepara o próximo enquanto a GPU desenha. `GOW_GL_ASYNC_READBACK=0` desliga.

A espera pela fence do quadro anterior era um spin do Mesa (`nvc0_screen_fence_update`, 17% da thread do GS no navio) feito com a trava GL presa. Agora o hook consulta a fence com timeout zero e dorme 100 µs entre consultas, com a trava solta (`gow_gl_release_all`/`gow_gl_retake` de `gl_lock.cpp`). O buffer mapeado sem `MAP_COHERENT` sai da cópia para a RAM mais rápido (~1,5 ms por quadro de 640x512); `GOW_GL_READBACK_COHERENT=1` volta ao coerente, e `GOW_GL_READBACK_DIAG=1` mostra espera e cópia a cada 5 s.

- **`switch/gow/src/present_on_flip.cpp`:** o host pegava um quadro do GS a cada VBlank (~45 por segundo), e cada um custava composição, leitura e cópia no GS, mais duas cópias e um envio no host, mesmo com o jogo trocando de quadro 9 vezes por segundo. O arquivo liga o modo do upstream em que o token do latch é a contagem de flips (`gow_logic_present.h`), e uma thread própria (`side_thread.h`) faz os latches: um por flip, e um a cada ~16 ms quando o jogo passa 300 ms sem flip (vídeos e carregamentos não passam pela função de flip). O latch do host (`GS::latchHostPresentationFrame`, por `--wrap`) volta na hora. `GOW_PRESENT_ON_FLIP=0` desliga tudo; `GOW_PRESENT_ASYNC=0` deixa os latches na thread do host; `GOW_PRESENT_FOLLOWUP=1` volta o latch extra 20 ms depois do flip, que só serve com o readback atrasado (`GOW_GL_READBACK_SYNC=0`).
- **`switch/gow/patches/async-ram-present.patch`:** mesmo numa thread própria, o latch do upstream faz `Flush`, `Sync` e `Present` pelo `RunOnWorker`, que espera a fila do GS esvaziar. Com a fila mais funda, esperava 220 ms (fila 128) e travava a tela em 4 quadros por segundo. O patch põe a apresentação pela RAM na fila (`GSThreadedBackend::PresentAsync`, registro `Op::CallOnce`): o worker apresenta na ordem dos comandos e guarda o quadro sob a trava de apresentação, e `gow_switch_present_ready` (em `present_on_flip.cpp`) avisa o host. Atraso medido do pedido ao quadro (`GOW_PRESENT_DIAG=1`): fila 16, ~21 ms; 32, ~26 ms; 128, ~37 ms. A fila 128 não deu mais quadros que a 32, e o padrão ficou 32. `GOW_ASYNC_PRESENT=0` volta ao latch do upstream. É o único patch do porte no runtime: as técnicas de `--wrap` não alcançam o meio de `GS::latchHostPresentationFrame`.
- **Cópia do quadro no host** (`GOW_GL_HOST_COPY=1`, padrão desde 2026-12-12). O perfil no navio mostrou que nenhuma thread fica a 100%:
  - a VU1 fica 22% bloqueada esperando a fila do estágio GS;
  - o estágio GS fica 55% esperando a fila do worker GL;
  - o worker GL, que é o gargalo, gastava ~20% do tempo no `copyOut` da leitura do quadro: 9% esperando a GPU e ~11% em `memcpy` do buffer mapeado (memória sem cache).

  Agora o hook do `glReadPixels` só põe na fila a cópia por compute e um segundo dispatch de uma invocação, que grava o número do quadro numa palavra depois dos pixels. Depois devolve um bilhete de 16 bytes no lugar dos pixels.
  - O bilhete atravessa intacto o caminho da RAM do runtime, porque só os primeiros bytes da linha 0 importam.
  - O hook do `glTexSubImage2D` do host (`gow_gs_readback_host_hook`, encadeado no `gl_lock.cpp`) reconhece o bilhete, espera o marcador e envia os pixels direto do buffer do GS.
  - São 4 buffers. O GS nunca escreve no último publicado nem no que o host está lendo, e um bilhete de buffer já reescrito é descartado.
  - Um pedido repetido do mesmo quadro para a mesma textura não envia de novo; no navio, era metade dos envios.

  Resultado na tela de título: 31,0 → 32,5 fps, 3 rodadas de cada lado, com ±0,2 entre rodadas. No navio: 14,6 → 16,3, 4 rodadas, com o ruído de sempre. `GOW_GL_READBACK_DIAG=1` mostra `host frames/repeated/dropped/wait_ms/upload_ms`.
- **Linha roxa de 1 px em volta da imagem** (corrigida em 2026-12-13). Duas causas, as duas no hook de envio do host (`gs_readback.cpp`):
  - o escalonador da apresentação (bicúbico com nitidez, `gs_host_present.cpp`) lê os texels em volta, e a textura do host estava em *repeat*: a borda misturava a borda oposta. Agora fica em `GL_CLAMP_TO_EDGE`;
  - a última coluna e a última linha do quadro do GS vêm com cores soltas, e a textura do host (640×512) é maior que o quadro (512×447). A coluna e a linha anteriores são enviadas por cima delas e uma posição além. O buffer é mapeado só para leitura, então isso vai em envios extras pequenos.
- **Fatia da trava GL** (`GOW_GL_SLICE_US=16000`, padrão do jogo): com o host copy, o worker GL passava 17% do tempo esperando a trava presa pelo host. Com fatia de até 16 ms em vez de 2 ms, o host espera mais pela vez dele e apresenta ~55 vezes por segundo em vez de 60, o que não importa com o jogo abaixo de 35. Título: 32,5 → 33,2 fps. As fatias de 8, 16 e 32 ms empatam (33,1-33,3), a de 0,5 ms perde, e `GOW_GL_IDLE_US=50` não muda nada.
- **Readback do quadro atual** (`GOW_GL_READBACK_SYNC=1`, padrão): com um latch por flip, o hook do `glReadPixels` espera a cópia do próprio quadro (com a trava GL solta) em vez de devolver a do quadro anterior. Mesma taxa, metade das leituras e o quadro certo na tela. Mandar a cópia e a fence para a GPU logo (`glFlush`, `GOW_GL_READBACK_FLUSH`) não mudou nada.

Armadilha: no anel, guarde o pedaço atual numa variável própria. Calculado a partir da cabeça (`head / tamanho`), um envio que termina no fim exato do anel deixava a cabeça em 32 MB, e o seguinte escrevia fora do buffer. O heap corrompia e o jogo caía em `_malloc_r`.

### Shader do GS

`switch/gow/src/glfw_egl.cpp` intercepta o `glShaderSource`, reconhece o shader de fragmento do GS (o que declara `oBlend`) e aplica as reescritas de `GOW_GL_FS_PATCH` (bits). O bit 1 é o padrão no Switch: o `%` inteiro do wrap de textura vira máscara (TW e TH são potências de dois no GS). O NV120 não divide inteiros em hardware, então cada `%` era uma rotina de divisão, quatro por leitura e quatro leituras por pixel filtrado. Só isso levou a tela de título de 2 para 16 quadros por segundo. `GOW_GL_DUMP_SHADERS=1` grava todos os shaders em `sdmc:/switch/gow/shaders/`.

### Versões enxutas do shader do GS (2026-12-14)

O renderer desenha tudo com um único programa, que sabe fazer tudo o que o GS faz. Por pixel, ele pergunta que tipo de textura é, qual função usar, se testa alfa, se lê o destino. Num jato de água, com dezenas de camadas transparentes sobre a mesma área, a GPU paga essas perguntas em cada camada. Além disso, um programa que contém `discard` impede a GPU de descartar cedo os pixels escondidos.

- **`switch/gow/src/gs_shader_variants.cpp`:** recompila o **mesmo texto** com as respostas comuns escritas como constantes. São 20 versões: 5 tipos de textura × com ou sem teste de alfa × só modulação ou qualquer função. Elas são montadas no primeiro desenho, em ~0,7 s, para nada compilar durante o jogo.
- **`switch/gow/src/gl_state_cache.cpp`:** os uniforms do programa principal só são anotados. Em cada desenho, ele escolhe a versão e envia o que mudou desde o último uso dela. Um desenho com algo raro (leitura do destino, reinterpretação de alvo, profundidade como textura) fica com o programa completo: na luta das hidras, ~13% dos desenhos.
- **`GOW_GL_FS_PATCH` bit 64** (padrão agora 65): os 4 índices da amostra bilinear com paleta vêm de um `textureGather`, e não de 4 `texelFetch` com conta de repetição.
- Chaves: `GOW_GL_VARIANTS=0` volta ao programa único; `GOW_GL_VARIANT_DIAG=1` mostra quantos desenhos usaram cada versão.

### Imagem: 1x, FXAA e FSR 1 (2026-12-14)

Padrão: GS em 1x, `TOBIICHI_FXAA=1` e `GOW_FSR=1` (`switch/gow/src/fsr1_scaler.cpp`, o EASU no lugar do bicúbico), saída sempre em 720p. Medido parado no convés, **antes** das versões enxutas:

| Escala e filtros | fps do jogo | quadros mostrados |
|---|---|---|
| 1x | 29,9 | 30,1 |
| **1x + FXAA + FSR** | 30,0 | 30,1 |
| 1,25x + FXAA | 29,8 | 24,1 |
| 1,25x + FXAA + FSR | 29,9 | 21,5 |
| 1,4x + os dois | 25 | - |
| 1,6x + os dois | 19,8 | - |

**Olhe os quadros mostrados, não só o fps do jogo.** `guest_flip_hz` é o ritmo do jogo. O que chega à tela é `host frames=` (a cada 5 s) na linha `[gs-readback]`, com `GOW_GL_READBACK_DIAG=1`. Com a GPU cheia, o jogo segue a 30 e a tela mostra 21.

- **Fila da GPU sem limite:** acima de 1x, a tela caía para 1-2 Hz com o jogo a 20 ou mais. Agora `limitBacklog` segura o GS a no máximo 2 quadros de atraso (`GOW_GL_MAX_BACKLOG`), e o host usa o quadro mais novo **já pronto**, esperando até 8 ms pelo último (`GOW_GL_HOST_WAIT_US`).
- **Uma apresentação por quadro novo:** o host redesenhava a tela 60 vezes por segundo, com FXAA e FSR, para 30 quadros novos. Agora espera um quadro pronto (`gow_gs_frame_ready`) e desenha uma vez; sem quadro por 50 ms, desenha assim mesmo. `GOW_PRESENT_ONCE=0` desliga.
- **Ponto roxo na borda de baixo:** a textura do host é maior que o quadro, e o FXAA, que olha alguns pixels ao redor, lia o magenta de fora. Toda amostra agora fica dentro do quadro. O "sem quadro" do runtime também virou preto, com aviso no log.

## Diagnósticos úteis

Todos se ligam pelo `sdmc:/switch/gow/env.txt` (uma linha `CHAVE=valor` por opção), sem recompilar. Use `sh switch/gow/tools/try_env.sh <segundos> CHAVE=valor ...`.

| Chave | O que faz |
|---|---|
| `GOW_LOG_HOST=<ip do PC>` | log por TCP para o PC (`py switch/gow/tools/log_listen.py build/gow-live.log`). O arquivo no SD fica travado enquanto o jogo roda |
| `GOW_PERF_DIAG=1` | linha `[gow-perf]` a cada 5 s: tempo de EE, VU1, GS e IOP, quadros do jogo e do host. O `gs_ms` é o tempo dentro de `GS::processGIFPacket`, **inclusive esperando a fila do worker GL**: 98% de `gs_ms` não quer dizer estágio GS ocupado (no perfil, ele passava 55% bloqueado). Para saber quem é o gargalo, use o perfil e `build/prof/waits.py` |
| `GOW_NX_PROFILE=1` | perfil por amostragem de todas as threads, em `sdmc:/switch/gow/profile/` (`py switch/gow/tools/profile_report.py build/gow-nx/gow.elf <arquivo>`) |
| `GOW_GS_HW_STATS=1` | contagem de primitivas, lotes e texturas do GS |
| `GOW_GS_COST=1` | não use no Switch: lê o contador de ciclos (`__rdtsc` do sse2neon, `cntvct_el0`) na publicação da fila e derruba o jogo na partida (Data Abort, 2168-0002) |
| `GOW_GS_GPU_PROFILE=1` | tempo de GPU por quadro por timestamps; no nouveau do Switch, os valores não batem com o tempo real |
| `PS2X_GS_RENDERER=sw` | GS por software, sem a GPU |
| `PS2X_GS_HW_SCALE=<x>` | escala interna do GS (padrão 2) |
| `PS2X_GS_DISCARD_DRAWS=1` | descarta os desenhos do GS e mede o resto |
| `GOW_GL_FS_TRIVIAL=1` | troca o shader de fragmento do GS por um de cor única (teto sem o custo do shader) |
| `GOW_GL_FS_PATCH=<bits>` | reescritas do shader do GS (1, padrão: wrap por máscara; 4, 8, 16, 32: experimentos de medida) |
| `GOW_GL_DUMP_SHADERS=1` | grava os shaders compilados em `shaders/` |
| `GOW_GL_SYNC_DIAG=1` | conta os resultados de `glClientWaitSync` |
| `GOW_PRESENT_DIAG=1` | linhas `[present]` a cada 5 s: duração do latch e atraso do pedido até o quadro voltar do GS |
| `GOW_GL_READBACK_DIAG=1` | espera e cópia do readback a cada 5 s |
| `GOW_GL_HOST_COPY=0` | volta a leitura do quadro inteira no worker GL (espera e cópia), sem o bilhete para o host |
| `GOW_GL_SLICE_US=<µs>` | fatia máxima da trava GL de uma thread enquanto outra espera (padrão do jogo 16000; o do `gl_lock.cpp`, 2000) |
| `PS2X_GS_QUEUE_CHUNKS=<n>` | pedaços de 64 KB da fila do GS (8 no upstream, 32 aqui, até 256) |
| `GOW_HOST_SWAP_INTERVAL=<n>` | intervalo de swap do host quando ele pede vsync (2: 30 Hz) |
| `GOW_ICONOS=1` | volta os ícones de botão trocados do upstream (no Switch mostravam os nomes do Xbox); o padrão é `0`, os do PS2 |
| `GOW_GL_SLICE_US`, `GOW_GL_IDLE_US` | fatia e ociosidade da trava GL (não mudaram a taxa) |

Não use `GOW_GS_COST=1`: o diagnóstico roda durante a construção do GS e derruba o jogo com um acesso nulo (`GSThreadedBackend::PublishLocked`).
