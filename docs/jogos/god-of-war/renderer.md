# Renderer do porte de referência: GXM → deko3d e GXM → Vulkan (NVK)

Fonte: `gxm_dk.cpp`, `gxm_vk.cpp`, `gxm_backend.cpp`, `gxm_api.inc`, `fragment_effects.h`, `upload_copy.h` e `fsr/*.comp` (em `patches/0001`), mais `tools/pack_shaders_dk.py`, `tools/dk_half.py`, `tools/lsfg_prep/*` e `platform/nx/gxm_window_nx.cpp` do gow-nx (commit `f2ddeba`). As técnicas que servem para qualquer deko3d subiram para o [guia/07](../../guia/07-renderer.md); aqui fica o desenho completo.

## Arquitetura

- O HLE (`hle_gxm.cpp`) transforma cada desenho do jogo numa struct `Draw`: shaders já em SPIR-V, atributos, uniforms, texturas, blend, profundidade e viewport do GXM.
- **Três renderizadores, uma interface.** `gxm_api.inc` declara a interface (draw, present, begin_scene, read_target, set_render_scale_f, set_gfx, set_frame_gen...) e é incluído em três namespaces: `vkb` (Vulkan), `dx11` (PC) e `dk` (deko3d). `gxm_backend.cpp` despacha por uma macro; o renderizador é escolhido pelo `renderer=` do ini. O que um renderizador não tem vira stub explícito (`set_frame_gen` devolve −1 no Vulkan, por exemplo).
- O deko3d nasceu como um "mínimo para comparar desempenho" (desenhos, alvos, texturas, profundidade, apresentação). Pós-processamento, NV12 e geração de quadros vieram depois.

## deko3d: dispositivo, memória e vagas

- **Fila:** `DkQueueFlags_Graphics | MediumPrio | EnableZcull` (+ `Compute` com a geração de quadros, que roda na mesma fila). `commandMemorySize` 1 MB, `flushThreshold` 128 KB, `perWarpScratchMemorySize` 0x4000.
- **Heap de imagens:** blocos de 64 MB (`GpuCached | Image`), lista de livres `std::map<offset, tamanho>` com first-fit, alinhamento mínimo de 256, junção de vizinhos. Imagem maior que o bloco ganha um bloco próprio.
- **Descritores:** um bloco `CpuUncached | GpuCached` com 16384 descritores de imagem e 512 de sampler, ligados uma vez por lista. O índice sai de uma lista de livres; o descritor é escrito na criação da imagem. Imagem criada **no meio da lista** é seguida de `dkCmdBufBarrier(DkBarrier_None, DkInvalidateFlags_Descriptors)`.
- **Samplers deduplicados** por um campo de bits (filtros, wrap U/V, mip, lod bias, anisotropia); nunca saem da tabela. Wrap do GXM: 0/4 → Repeat, 1 → MirroredRepeat, 5 → ClampToBorder, o resto → ClampToEdge. Sem mip: `lodClampMax = 0.25`.
- **2 vagas por quadro.** Cada uma: anel de dados de 48 MB + 1 MB de folga (`CpuCached | GpuCached`), 4 MB de comandos para os desenhos, 1 MB para os envios de textura, um bloco de carimbos e um `DkFence`.
  - **Anel com cache da CPU:** o `memcpy` sai rápido; antes de cada envio, `dkMemBlockFlushCpuCache` só do trecho escrito desde o último.
  - **Duas listas:** os envios de textura (`dkCmdBufCopyBufferToImage`) vão numa lista separada, enviada antes da dos desenhos e fechada com `dkCmdBufBarrier(DkBarrier_Full, Image | L2Cache)`. Sem barreira no meio dos desenhos.
  - Memória extra de comandos pelo callback `cbAddMem`, em blocos de pelo menos 1 MB, destruídos quando a vaga volta.
  - **`dkCmdBufClear` só volta ao começo do pedaço atual**, que pode ser de uma vaga que a GPU ainda lê. Depois do `Clear`, `dkCmdBufAddMemory` com a memória da vaga que acabou de ser liberada.
  - **Começo de cada lista:** `dkCmdBufBarrier(DkBarrier_None, Image | Shader | Descriptors | L2Cache)`, porque a CPU escreveu no anel, nos descritores e no código sem passar pelo L2; cache em ladrilhos (`dkCmdBufSetTileSize(64, 64)`, `dkCmdBufTiledCacheOp(Enable)`); tabelas; rasterizador sem cull (o GXM decide).
  - Toda barreira é precedida de `dkCmdBufTiledCacheOp(Flush)`.
  - Um quadro pode ocupar mais de uma vaga: se o anel não comporta o próximo desenho, a vaga fecha (fence) e a outra abre.
- **Cópias do guest em outra thread:** vértices, índices e uniforms que estão na memória do jogo só mudam depois que o GXM termina a cena. O desenho só **reserva** o espaço no anel; uma thread no núcleo 2 copia (fila SPSC de 16384, cópias abaixo de 256 bytes feitas na hora, acordada com 4 ou mais pendentes, espera ativa de 60 µs antes de dormir). Antes do envio, a fila é esvaziada.
- **Cópia NEON:** para 256 bytes ou mais, alinha o destino a 16 e copia blocos de 64 bytes com `vld1q_u8`/`vst1q_u8`. O `memcpy` do newlib é escalar.

## Shaders: pacote DKSH indexado por hash

- Entrada: `shaders.pak` (SPIR-V). Conversão no PC por shader: `spirv-cross s.spv --version 460 --no-es` → transformações de texto → `uam -s vert|frag`. O estágio vem do `OpEntryPoint`. Os `.dksh` ficam numa pasta de cache cujo nome inclui as opções; rodar de novo só converte o que mudou.
- **Chave:** FNV-1a 64 dos bytes do SPIR-V (base `0xCBF29CE484222325`, primo `0x100000001B3`). O renderizador faz a mesma conta sobre o código que o HLE entrega. O HLE não muda e nem sabe o nome do shader; conteúdos repetidos viram uma conversão só.
- **Formato:** `"DKSPAK1\0"`, n, tabela `{u64 chave, u32 off, u32 tam}` ordenada pela chave (busca binária), dados alinhados a 16.
- **Carga:** do DKSH, só a parte de código vai para um bloco `Code` de 48 MB (`buf + control_sz`, `code_sz` bytes); o control fica na CPU (`sm.control = buf`). O offset avança alinhado a `DK_SHADER_CODE_ALIGNMENT`, e a reserva de `DK_SHADER_CODE_UNUSABLE_SIZE` no fim do bloco é conferida.
- **Busca rápida:** a chave é o ponteiro do código (o HLE o mantém vivo), conferida pelo tamanho e pelos primeiros 32 bytes, com um cache de 4 entradas na frente do `unordered_map`.
- **Shader ausente:** o desenho é pulado e o log registra uma vez.

### `DK_UBO`: uniforms como UBO

O spirv-cross gera os uniforms do GXM como SSBO `float[]` (std430). No Maxwell, cada leitura de SSBO é um LDG pela L2, em todo vértice e pixel. Uma regex troca o bloco por `layout(std140) uniform uniforms { vec4 _m0[4096]; }` e cada `_m0[i]` por `[i >> 2][i & 3]`; com índice literal, o script já calcula a posição, e o compilador lê direto do banco de constantes. O renderizador liga uma janela de 64 KB (o máximo de um UBO, 4096 `vec4`) a partir do offset dos uniforms no anel. Daí a folga de 1 MB no anel. Cada bind de buffer regrava a constbuf do driver: só se liga o que os shaders leem.

### `DK_HALF`: sem conversões de meia precisão

Os registradores do Vita viram `float[]`, e um registrador de meia precisão guarda duas metades num float: cada escrita faz `uintBitsToFloat(packHalf2x16(...))` e cada leitura `unpackHalf2x16(floatBitsToUint(...))`. **O uam não elimina essas conversões**, e cada uma vira F2F/PRMT no Maxwell: um fragment shader típico saía com ~3x as instruções. `tools/dk_half.py` troca cada posição que só é lida como par de metades por uma variável `vec2`. Se algum índice não é literal ou a posição é lida como float de 32 bits, o shader fica intocado. O resultado fica igual ou mais preciso (sem o arredondamento a 16 bits entre operações).

### Limitações do uam

- Sem extensão de FP16: o GLSL do spirv-cross que pede FP16 não compila. O cache da geração de quadros sai só em precisão alta.
- Não otimiza pack/unpack de half (acima).
- A revisão do uam e do SPIRV-Cross entra na chave do cache (`version.hpp` do `lsfg_prep`). Quando a biblioteca do uam não compila no host, chamar o `uam.exe` com arquivos temporários resolve (`compile_uam_cli.cpp`).

### Sem fragment shader em passes sem cor (Vulkan)

Num pipeline com `colorWriteMask == 0` (sombra, pré-passe de profundidade), `fragment_color_only` analisa o SPIR-V de forma conservadora: se o shader só afeta a cor (sem discard, sem store fora da saída de cor, sem átomos, sem chamadas), o pipeline sai com `stageCount = 1`.

## O desenho

- **Filtro de estado:** a struct `Bound` guarda alvo, shaders, blend, máscara de cor, profundidade e stencil, viewport, swizzle, 16 texturas, atributos e buffers. Só se grava o que mudou ("cada estado de vértice são dezenas de registradores"). Zera no começo da lista e depois de cada passe especial.
- **Atributos:** `fmt` 0..9 do GXM → `DkVtxAttribType` (Uscaled, Sscaled, Unorm, Snorm, Float) e tamanho. Locations sem atributo recebem `isFixed = 1` (`4x32 Float`) para o shader não ler lixo.
- **Enums:** o GXM segue a ordem do Vulkan, e os enums do deko3d começam em 1: `DkCompareOp = func + 1`, `DkStencilOp = op + 1`.
- **Stencil ocioso** (Always e tudo Keep nas duas faces) desliga o teste.
- **Viewport e eixo Y:**
  - O deko3d grava largura e altura do viewport também como retângulo de recorte, sem sinal: **altura negativa vira recorte vazio** e nada é desenhado. O viewport fica sempre positivo, e a inversão vai para `dkCmdBufSetViewportSwizzles(DkSwizzle_NegativeY, ...)`.
  - O Y do deko3d é o oposto do Vulkan: com altura positiva no GXM, nega-se o Y; com negativa, deixa-se como está.
  - **Meio pixel:** o jogo considera o centro do pixel em coordenada inteira (como o D3D9). Soma-se 0,5 em pixel do guest e depois multiplica-se pela escala. Sem isso, toda passada de tela cheia lê entre texels: o quadro borra e a máscara de névoa vaza 1 px.
  - **Borda sem desenho com escala > 1:** como o meio pixel é somado antes da escala, as primeiras `ceil(0,5·s − 0,5)` colunas e linhas de todo alvo nunca são cobertas, nem pelo clear do jogo. A apresentação começa a ler depois delas (até 4 px; +1 com FSR).

## Alvos de render

- Cor `RGBA8_Unorm` com `UsageRender | Usage2DEngine | HwCompression`; profundidade `Z24S8` com `UsageRender | HwCompression` (`dk_depth=32` troca para `ZF32_X24S8`). A compressão de hardware reduz a banda e a GPU descomprime sozinha nas leituras e nas cópias.
- **Troca de alvo:** `barrier(DkBarrier_Fragments, DkInvalidateFlags_Image)` antes; o alvo anterior pode ser lido como textura a partir daí.
- **Ler outro alvo:** direto pela imagem dele, sem cópia. **Profundidade:** um mapa de superfície de profundidade → alvo dono; lê a `Z24S8` com sampler nearest. **O próprio alvo:** uma cópia tirada no começo da cena.
- **Cópia de alvo:** o motor 2D (`dkCmdBufCopyImage`) faz ~2 pixels por ciclo, **0,9 ms por cópia de 1271x720 a 307 MHz**, e escreve pelo L2 (depois dele basta invalidar `Image`). Um triângulo de tela cheia com `texelFetch`, sem buffers de vértice, escreve pelos ROPs com compressão e sai mais barato.
- **Profundidade a cada cena:** a semântica do GXM é que toda cena começa com profundidade 1,0, a não ser com "force load". Sem o clear em `begin_scene`, a profundidade vaza de uma cena para a seguinte.
- **Troca de escala:** deko3d destrói os alvos (refeitos limpos no próximo desenho); Vulkan recria e copia o conteúdo com `vkCmdBlitImage` linear, para a tela de pausa não piscar.

## Texturas

- Envio pelo anel, nível a nível, na lista de envio. Os mipmaps são gerados **na CPU** (caixa 2x2), sem barreiras entre níveis.
- **Despejo a cada 30 quadros:** uma textura de um quadro só sai depois de 60 quadros sem uso ("o vídeo Bink cria 3 texturas novas por quadro e a memória acaba em poucos minutos"); com 512 ou mais, sai o que está sem uso há 1800 quadros.
- Anisotropia na chave do sampler. No Vulkan do Switch, o padrão caiu de 16x para 4x: 16x pesava na banda a 307 MHz.

## Pós-processamento na apresentação

1. **FXAA** na resolução interna.
2. **EASU** (FSR 1.0) só se a tela for **mais de 5% maior** que a imagem útil em algum eixo. Em 720p no portátil (1269 → 1280), o EASU custa um passe de 12 amostras na tela toda para um ganho invisível. Também não serve para reduzir.
3. **Passe final** no retângulo da swapchain: RCAS, brilho, saturação, vibrance e dither.

- Todos usam o triângulo de tela cheia do blit e um fragment shader embutido; o uniform vai no anel, alinhado a 256.
- **Com tudo no padrão**, a apresentação é o blit do motor 2D de sempre: custo zero.
- **FSR com nitidez 0 usa a nitidez padrão da AMD** (0,2 stop); senão, em 720p, o FSR não mudava nada. Nível 1..10 → `k = exp2(−2·(1 − s/10))`.
- **FSR por compute (Vulkan):** EASU escalar com 12 `imageLoad` em vez de gathers; RCAS em cruz de 5 amostras, com remoção de ruído. Grupos de 8x8.
- **Tela preta no FSR:** ao ligar, duas apresentações depois o renderizador lê de volta a fonte, a saída do EASU e a tela, loga a média de cada uma e roda o EASU em dois modos de teste ligados por um uniform (só a amostra; só a coordenada). Isola amostragem, coordenadas e descritores sem rebuild.

## Vídeo NV12/P010

O quadro do NVDEC vai inteiro para o anel (~12 MB em 4K; a apresentação reserva 24 MB quando há vídeo) e um fragment shader de tela cheia lê o anel como storage buffer, extrai as amostras de 8 ou 16 bits de palavras de 32 bits, converte a faixa limitada (`y = (y − 16/255)·255/219`, `uv·255/224`) e aplica BT.601 ou BT.709. No Vulkan é um compute shader. A CPU só copia.

## Medição

- **Carimbos:** `dkCmdBufReportCounter(DkCounter_Timestamp)` grava 16 bytes; o valor é a **segunda** palavra de 64 bits, em ticks da GPU, convertida com `dkTimestampToNs` (`ts * 625 / 384`).
- Layout por vaga: início, fim, fim dos desenhos, uma marca a cada troca de alvo, cópia ou geração (até 240) e dois pares em volta da espera da swapchain.
- **O vsync sai da conta:** a espera da imagem da swapchain fica na fila (`dkQueueWaitFence`) entre dois carimbos, e o intervalo é subtraído. Contar o vsync como GPU fazia a geração de quadros pausar à toa.
- **GPU por alvo** a cada 120 quadros: as 8 maiores chaves (início, cópias, geração, `WxH` de cada alvo).
- **Diagnóstico por desenho:** uma a cada 4 vagas ganha carimbos em volta de cada desenho (até 8192). Os tempos são agregados por (alvo, hash do VS, hash do FS), e a cada 30 vagas o log traz os 25 mais caros. Gargalo: GPU ocupada > 85% do tempo entre apresentações → "GPU"; CPU esperando a fence > 25% → "GPU (CPU parada)"; senão "CPU / ritmo do jogo".
- **Erro de GPU um quadro depois:** o deko3d só acusa na fence. Um anel de 512 passos na memória é despejado no log pelo `cbDebug` (com `log_flush` dentro do callback).
- **Vulkan:** queries por render pass, segmentos fora dos passes com nome (cópias, limpezas), GPU parada entre envios; fence com timeout de 2 s em laço, para um travamento da GPU aparecer no log.
- **Relógio da CPU sem estouro:** `armGetSystemTick` (19,2 MHz) → ns com `(t/12)*625 + (t%12)*625/12`.

## Swapchain e apresentação

- `create()`: `nwindowSetDimensions(nwindowGetDefault(), 1280x720 ou 1920x1080)` pelo `appletGetOperationMode()`. A cada quadro, se o modo mudou, refaz as dimensões e a swapchain. O jogo segue em 720x408; só a imagem final muda.
- deko3d: 3 imagens `RGBA8` (`UsageRender | UsagePresent | Usage2DEngine`) num bloco só; `dkSwapchainSetSwapInterval(vsync ? 1 : 0)`.
- **Present sem a trava global:** `reserve` → geração de quadros → carimbo → **`submit()` antes da espera** (os desenhos já vão para a GPU) → `unlock; dkSwapchainAcquireImage; lock; dkQueueWaitFence`. A espera segue o vsync, até um quadro inteiro, e não mexe na fila: a thread `Render` continua gravando o próximo quadro. Na volta, a vaga pode ter mudado: `reserve` de novo. Junto com as threads por núcleo, levou a cena pesada do GoW II de 23–25 para 27–35 fps.
- Imagem com a proporção do jogo; se a diferença para a tela é menor que 1,5% (1271 contra 1280), estica.
- **Overlays da CPU** (FPS, troféu, menu): BGRA trocado para RGBA ao copiar para o anel e `dkCmdBufCopyBufferToImage` direto na imagem da swapchain, depois de um `barrier(Full)`.
- **Vulkan no Switch:** sem loader, `volkInitializeCustom(vk_icdGetInstanceProcAddr)` com o NVK estático; superfície `vkCreateViSurfaceNN(nwindowGetDefault())`. O WSI do Switch não informa o tamanho (`currentExtent` inútil): vale o da `NWindow`. `minImageCount + 2`.

## Vulkan pelo NVK: o que custou caro

| Problema | Correção | Ganho |
|---|---|---|
| Sem compressão de hardware | `VkMemoryDedicatedAllocateInfo` em toda imagem de anexo ou storage (condição do NVK) | junto com a ZCULL: ~22 → 25–28 fps |
| Sem ZCULL | profundidade **sem `TRANSFER_DST`**; toda limpeza é um render pass vazio com `loadOp = CLEAR` | (acima) |
| ~6 ms de CPU por quadro com 800 desenhos (cada `vkCmd*`) | thread de gravação (fila SPSC de `RecOp`, núcleo 2, acordada com ≥ 8 pendentes), filtro de estado, cache de 1 entrada de pipeline, descritores fixos com offsets dinâmicos, índices sempre no anel com `firstIndex` | v1.0: GoW II a 30 fps |
| `vkCmdCopyImage` de D32S8: ~2 ms a 1152x720 | cópia por compute para R32F (o desenho só lê `.r`; storage não aceita D32S8) | 2,1 → 0,3 ms |
| Cópia da própria cena | por compute | 1,2 → 0,65 ms |
| Ler outro alvo | layout `SHADER_READ_ONLY` em vez de cópia | com as duas acima e anisotrópico 4x: 25–28 → 45–60 fps |

- **Resolução dinâmica (só Vulkan):** janelas de 20 quadros; desce um degrau se a média passa de 80% do orçamento ou 3 quadros passam de 95%; sobe se a média **projetada pela área** no degrau de cima cabe em 65% por 3 janelas; 1 s mínimo para descer, 3 s para subir. Degraus 1; 0,87; 0,76; 0,66; 0,57.
- Escala padrão 1x (720x408): na resolução da tela (1,76x no portátil, 2,65x na base) a GPU não segurava o fps com o Vulkan.

## Geração de quadros (lsfg-deko3d)

- Código do `lsfg-deko3d` (Cemu-nx, GPL-3.0). Os shaders saem do `Lossless.dll` do usuário: o `lsfg_prep` gera no PC uma pasta por {Desempenho, Qualidade} × fluxo 1/1, 1/2, 1/3, 1/4, com `manifest.bin`, e relê e confere o cache gravado.
- **Carga:** o código de todas as passadas num bloco `Code` só; `backend::accept` devolve um plano ou o motivo da recusa (orçamento de 128 MB; recusa se o scratch por warp passa do da fila).
- **Imagens de 8 linhas ou menos:** o deko3d monta com ladrilhos de um GOB e descreve com mais, invadindo a imagem seguinte na arena. Use `DkImageFlags_CustomTileSize` com `DkTileSize_OneGob`.
- **Por quadro real:** copia o alvo para o histórico (2 imagens), liga as tabelas do LSFG, grava as passadas com barreira `DkBarrier_Primitives` só quando uma lê o que outra escreveu, volta às tabelas do renderizador.
- **Ordem:** o quadro gerado (o do meio) é apresentado **antes** do real, as duas apresentações na mesma vaga.
- **Fluxo óptico em 1/2 da resolução** por padrão: as passadas de fluxo são a maior parte do custo. Se o plano é recusado (1/4 em 720x408 some na cadeia), o divisor desce em vez de desligar.
- **Ritmo:** liga depois de 8 quadros seguidos com intervalo de 26 ms ou mais; desliga se a média móvel cai abaixo de 24 ms; intervalo acima de 250 ms zera o histórico (o quadro do meio sairia de duas cenas).
- **Orçamento:** médias móveis da GPU do quadro real inteiro (sem o vsync) e só da geração. Acima de 32 ms, pausa 5 s; 6 em 60 quadros acima de 38 ms também pausam. Só volta com jogo + geração ≤ 27 ms. Sem isso, o VSync caía de 30 para 20.
- Desligada com vídeo, menu aberto ou sem alvo válido. Com ela ligada, intervalo de swap 1.
- Medido: 30 reais → 60 na tela; cena ~9–10 ms, geração ~9,5–10 ms, ~23 ms de GPU por quadro real, a 460,8 MHz.
