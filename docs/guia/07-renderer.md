# 07 - Renderer em deko3d

Um upstream de desktop desenha com Vulkan, D3D ou GL. O Switch não tem Vulkan para homebrew. Este capítulo é a técnica genérica de levar um renderer Vulkan para o deko3d; o que é do renderer de cada jogo fica na ficha dele, por exemplo [GH Classic](../jogos/gh-classic/renderer.md).

| Opção | Prós | Contras |
|---|---|---|
| **deko3d** (devkitPro) | API fina, no espírito do Vulkan, feita para o GPU do Switch (Maxwell GM20B); custo de CPU mínimo; shaders GLSL compilados offline pelo `uam` | é preciso reescrever o lado GPU do renderer |
| OpenGL via Mesa (nouveau, `switch-mesa`) | mais fácil para quem vem de GL | driver pesado em CPU, que já é o gargalo; tradução Vulkan→GL dá o mesmo trabalho |
| Camada "Vulkan sobre deko3d" | o renderer do upstream sem mudança | Vulkan é enorme; não vale para um renderer só |

Escolha recomendada: **deko3d**, quando o renderer do upstream separa o lado CPU (o que cada draw recebe, dados do quadro, alvos de render, despejo de cache) do lado GPU (pipelines, render passes, descritores). O lado CPU é copiado quase linha a linha; só o lado GPU é reescrito. Assim, uma atualização do submódulo fica fácil de comparar.

## Arquivos

| Arquivo | O que faz | Reaproveita? |
|---|---|---|
| `switch/src/host/nx_gpu.h/.cpp` | dispositivo e fila deko3d; heaps que sub-alocam blocos grandes de memória; tabela de descritores de imagem (8192) e os 4 samplers | sim |
| `switch/src/host/nx_scene_renderer.h/.cpp` | o renderer do jogo: o `SceneRenderer` do GH Classic reescrito para deko3d | não: cada jogo tem o seu |
| `switch/src/host/nx_frontend.cpp` | swapchain (3 imagens 1280x720), 3 command buffers em voo com fences, filme, capturas de tela, log por segundo | o laço sim; a classe que ele implementa é a do upstream |
| `switch/cmake/dksh.cmake` | converte os shaders GLSL do upstream para o `uam` e embute o binário num header | sim |
| `switch/src/host/nx_loading.cpp` + `switch/shaders/loading.*` | tela de carregamento procedural | sim; mude só o texto e as cores |

## Mapeamento Vulkan → deko3d

| Vulkan (upstream) | deko3d (aqui) |
|---|---|
| push constants (128 B) | uniform buffer 0 nos estágios de vértice e fragmento, atualizado por `dkCmdBufPushConstants` antes de cada draw (o dado vai dentro do command buffer, na ordem dos draws) |
| `layout(set = S, binding = B)` | `binding = S*8 + B`: no deko3d cada tipo de recurso (uniform, storage, textura) tem uma numeração plana por estágio, então os sets são achatados em faixas de 8 (FrameData no 8, fontes vetoriais no 9, mapas do 360 do 16 ao 20, mapa de sombra no 24) |
| descriptor set de textura (combined image sampler) | um índice numa tabela única de descritores de imagem + um dos 4 samplers: `dkMakeTextureHandle(imagem, sampler)`, ligado com `dkCmdBufBindTexture` |
| pipeline (blend × z mode × alpha write × dest alpha test) | estado ligado quando muda: `DkColorState`, `DkBlendState`, `DkDepthStencilState`, `dkCmdBufSetStencil`, `DkRasterizerState` (depth bias) |
| render pass + framebuffer | `dkCmdBufBindRenderTarget` + `dkCmdBufClearColorFloat`/`ClearDepthStencil` |
| barreiras de layout de imagem | não há layouts; `dkCmdBufBarrier(DkBarrier_Full, DkInvalidateFlags_Image)` entre escrever uma imagem e lê-la |
| `vkCmdCopyBufferToImage`, `vkCmdBlitImage`, `vkCmdCopyImage` | `dkCmdBufCopyBufferToImage`, `dkCmdBufBlitImage` (mipmaps, escala para a tela), `dkCmdBufCopyImage` (cópias de tela) |
| VMA, buffers mapeados com flush | `Heap` próprio: blocos de 64 MB (imagens) e 32 MB (dados, `CpuUncached|GpuCached`, sem flush) com first-fit e junção de livres |
| swizzle `a = ONE` na view da cópia de tela | `DkImageView::swizzle[3] = DkImageSwizzle_One` |
| profundidade reversa, `GREATER`, clear 0 | igual; formato `ZF32_X24S8` |

Convenções: o dispositivo é criado com `DkDeviceFlags_DepthZeroToOne | DkDeviceFlags_OriginUpperLeft`, que são as do Vulkan. Assim as matrizes do jogo (`render/camera.cpp`) servem sem mudança.

## Shaders

`uam` (em `C:\devkitPro\tools\bin`) compila GLSL 4.60 para o formato `.dksh`. Ele aceita o GLSL do Vulkan, mas não aceita descriptor sets nem push constants. `switch/cmake/dksh.cmake` faz estas trocas no texto do shader do upstream, sem editar o submódulo:

```
layout(push_constant) uniform  ->  layout(std140, binding = 0) uniform
set = S, binding = B           ->  binding = S*8+B
gl_VertexIndex                 ->  gl_VertexID
gl_InstanceIndex               ->  gl_InstanceID
```

Só remover `set =` não serve: no `x360.frag` o set 2 (mapas) e o set 0 (textura) usam os mesmos números de binding e colidem. O `uam` não declara `gl_VertexIndex` (o triângulo de tela cheia do `post.vert` usa).

O std140 dá os mesmos offsets que as push constants do Vulkan para o bloco do `mesh_push.h`: matriz, vec4, vec4, vec2, ints, sem arrays. Num outro jogo, confira os offsets se o bloco tiver arrays ou `vec3`. O script falha se sobrar `push_constant` ou `set =`. O binário vira `static const uint8_t kMeshVertDksh[]` (alinhado a 256), carregado num bloco `DkMemBlockFlags_Code` na inicialização. Não precisa de romfs.

Teste manual de um shader:

```
sed -E 's/layout\(push_constant\) uniform/layout(std140, binding = 0) uniform/; s/gl_VertexIndex/gl_VertexID/' mesh.vert > /tmp/mesh.vert  # set/binding: achatar à mão
uam -s vert -o /tmp/mesh_vert.dksh /tmp/mesh.vert
```

## Sincronização e memória

- Três slots de quadro, cada um com command buffer, 8 MB de memória de comandos (cresce se faltar, com log `[gpu] command buffer grew`) e um `DkFence`. Antes de gravar o quadro N, o frontend espera o fence de N-3.
- O renderer libera um recurso só quando `lastUsed + 3 < serial`, ou seja, 4 quadros depois do último uso. Nenhum quadro em voo o lê. Os dados por quadro (ossos, luzes, malhas transitórias) ficam em 4 slots pelo mesmo motivo.
- Descritores de imagem são escritos pela CPU durante a gravação. O primeiro comando de cada lista é invalidar o cache de descritores (`Gpu::bindTables`).
- Texturas novas: cópia do staging para a imagem e depois os mipmaps gerados, nível por nível com uma barreira entre eles, todos juntos no começo do quadro (`fillPendingMips`).

## Armadilhas

- **Sem SDL video.** O SDL do Switch pega a janela nativa (`nwindowGetDefault`) se o subsistema de vídeo for iniciado. O deko3d precisa dela, então o frontend inicia só `SDL_INIT_EVENTS`. O áudio e o gamepad iniciam os seus subsistemas.
- **`uam` não aceita `push_constant`.** É preciso reescrever o bloco (veja acima). O `uam` aceita `gl_ClipDistance`, mas no console ele descarta desenhos (veja abaixo).
- **Bindings colidem ao tirar o `set`.** O deko3d não tem descriptor sets. Achate `set = S, binding = B` em `S*8 + B`, e ligue os recursos nesses números no C++ (`kFrameDataBinding` etc. em `nx_scene_renderer.cpp`).
- **Sem `gl_VertexIndex` no `uam`.** Troque por `gl_VertexID`.
- **Eixo Y invertido.** No Vulkan o Y do espaço de recorte aponta para baixo na tela; no deko3d, com o `uam`, aponta para cima. Todo quadro saía de cabeça para baixo (não espelhado). O `dksh.cmake` embrulha o `main` de todo shader de vértice e nega `gl_Position.y` no fim, e o resto (alvos de render, cópias de tela, pós-processamento) fica igual ao do Vulkan. Os testes sintéticos não pegaram porque o quadrado era simétrico: um teste de orientação precisa de algo assimétrico.
- **`gl_ClipDistance` não serve.** O deko3d liga as 8 distâncias de corte do hardware (`ClipDistanceEnable = 0xFF`) e o shader do upstream escreve só a primeira (`w - z`, o corte do plano próximo). No console isso descartou **todos** os desenhos dos menus, cuja profundidade fica entre 0,98 e 1,0 (câmera com `zRange` 0..0,02), mesmo com a distância positiva. Sintoma: imagem 100% preta, nenhum erro no `libdeko3dd`. Passar a mesma distância como varying e descartar no shader de pixel também falhou, e comparar com `gl_FragCoord.z` também. Gravando o vértice 0 de cada desenho de dentro do shader num storage buffer, a GPU dá a mesma conta que a CPU (distância positiva, ~12 com w 768): o defeito não está na conta. Causa em aberto; por ora o `dksh.cmake` tira o corte (nada mais perto que o plano próximo é descartado). Achado por bisseção automática: o quadro real redesenhado com uma coisa tirada de cada vez, e o resultado lido de volta da GPU.
- **Uniform buffer com tamanho múltiplo de 256.** `dkCmdBufPushConstants` e `dkCmdBufBindUniformBuffer` querem o tamanho do buffer múltiplo de `DK_UNIFORM_BUF_ALIGNMENT`. Só o `libdeko3dd` avisa; o release segue e o shader lê lixo.
- **Gravar no SD em pedaços pequenos trava tudo.** Um BMP de 2,7 MB gravado linha a linha (720 `fwrite`) segurou o sistema de arquivos por 5 a 20 s, e o log e as leituras do jogo ficaram parados atrás dele. Monte o arquivo inteiro na memória e grave com um único `fwrite`.
- **Depure com `libdeko3dd`.** A versão checada do deko3d valida cada chamada e reporta pelo `cbDebug` do device. Ligue com `-DGHC_DEKO3D_DEBUG=ON` (padrão OFF: ela é lenta).
- **Bloco de código.** Shaders precisam de um `DkMemBlock` com `DkMemBlockFlags_Code`. Não podem ficar no heap de dados.
- **`DkVtxAttribState` tem campos de bits anônimos.** Na inicialização agregada a ordem é `bufferId, isFixed, offset, size, type, isBgra`.

### Do porte do God of War (deko3d)

Achados no renderer do gow-nx ([jogos/god-of-war/renderer.md](../jogos/god-of-war/renderer.md)), que traduz a API gráfica do Vita para o deko3d.

- **Inverter o Y sem tocar no shader.** O deko3d grava largura e altura do viewport também como recorte, sem sinal: **altura negativa vira recorte vazio** e nada é desenhado. Viewport sempre positivo, inversão por `dkCmdBufSetViewportSwizzles(DkSwizzle_NegativeY, ...)`. É a alternativa ao que fazemos no `dksh.cmake` (negar `gl_Position.y`), útil quando os shaders são gerados e não queremos reescrevê-los.
- **`dkCmdBufClear` só volta ao começo do pedaço atual de memória,** que pode ser de uma vaga que a GPU ainda lê. Depois do `Clear`, devolva a memória da vaga liberada com `dkCmdBufAddMemory`.
- **Escrita da CPU não passa pelo L2 da GPU.** No começo de cada lista: `dkCmdBufBarrier(DkBarrier_None, Image | Shader | Descriptors | L2Cache)`. Um descritor escrito **no meio** da lista pede `DkInvalidateFlags_Descriptors` logo depois.
- **Anel de dados com cache da CPU** (`CpuCached | GpuCached`): o `memcpy` sai rápido, mas antes de cada envio é preciso `dkMemBlockFlushCpuCache` do trecho escrito. As alternativas `CpuUncached` não pedem descarga, mas cada escrita custa mais.
- **Envios de textura numa lista à parte**, enviada antes da lista de desenhos e fechada com uma barreira `Full` + `Image | L2Cache`: sem barreira no meio dos desenhos.
- **Cache em ladrilhos:** `dkCmdBufSetTileSize(64, 64)` + `dkCmdBufTiledCacheOp(Enable)`; antes de cada barreira, `dkCmdBufTiledCacheOp(Flush)`.
- **Compressão e ZCULL.** `DkImageFlags_HwCompression` nos alvos de cor e profundidade reduz a banda (a GPU descomprime sozinha nas leituras e cópias). A ZCULL precisa de `DkQueueFlags_EnableZcull` na criação da fila.
- **Copiar um alvo pelo 3D, não pelo motor 2D.** `dkCmdBufCopyImage` faz ~2 pixels por ciclo: 0,9 ms por cópia de 1271x720 a 307 MHz. Um triângulo de tela cheia com `texelFetch`, sem buffers de vértice, escreve pelos ROPs com compressão e sai mais barato. O motor 2D escreve pelo L2: depois dele basta invalidar `Image`.
- **Imagens de 8 linhas ou menos** numa arena compartilhada: o deko3d monta com ladrilhos de um GOB e descreve com mais, invadindo a imagem seguinte. Use `DkImageFlags_CustomTileSize` com `DkTileSize_OneGob`.
- **Erros da GPU aparecem um quadro depois,** na fence. Guarde um anel dos últimos passos gravados e despeje no `cbDebug` (com o log esvaziado dentro do callback).
- **Enums que começam em 1.** APIs que seguem a ordem do Vulkan (GXM e o próprio Vulkan) precisam de `+1` para `DkCompareOp` e `DkStencilOp`.
- **Locations sem atributo:** `isFixed = 1` com tipo `4x32 Float`, para o shader não ler lixo.
- **Meio pixel do D3D9 com escala.** Um jogo que considera o centro do pixel em coordenada inteira precisa de +0,5 em pixel do console **antes** da escala. Com escala acima de 1, as primeiras `ceil(0,5·s − 0,5)` colunas e linhas de todo alvo nunca são desenhadas e mostram lixo: corte na apresentação.
- **Filtro de estado redundante:** guarde o que já está gravado (alvo, shaders, blend, profundidade, viewport, texturas, atributos) e só grave o que mudou. Cada estado de vértice são dezenas de registradores.

## Shaders traduzidos do console

Quando os shaders não estão no upstream, e sim são traduzidos dos programas do console (GXP do Vita; microcódigo de VU do PS2, se um dia for o caso), o modelo do God of War é o certo:

1. **Coletar jogando.** Os programas só existem na memória quando o jogo os carrega. O porte grava no SD cada programa que falta (`shaders/miss/<hash>.gxp`); o PC traduz e reempacota; repete até o log ficar limpo. GoW I: ~4.700 programas; os dois jogos: ~9.700; duas ou três rodadas por jogo. Sem o pacote completo, o GoW II para na primeira tela de carregamento com a GPU em 0%.
2. **Um pacote, não arquivos soltos.** Abrir arquivo no SD custa ~20 ms. Índice na memória, `fseek` + `fread` num arquivo aberto uma vez. Com o pacote, falta não procura arquivo solto.
3. **Chave pelo conteúdo:** FNV-1a 64 dos bytes do SPIR-V. O renderer refaz a conta sobre o código que o tradutor entrega em tempo de execução, então o tradutor não muda e conteúdos repetidos viram uma conversão só. Formato `"DKSPAK1\0"`, tabela `{u64 chave, u32 off, u32 tam}` ordenada (busca binária).
4. **Conversão no PC:** `spirv-cross --version 460 --no-es` → transformações de texto → `uam`. Nada compila no console. Cache por arquivo numa pasta cujo nome inclui as opções.
5. **Carga:** só a parte de código do DKSH (`buf + control_sz`) vai para o bloco `Code`; o control fica na CPU (`DkShaderMaker::control`). Confira a reserva `DK_SHADER_CODE_UNUSABLE_SIZE` no fim do bloco.
6. **Shader ausente:** pule o desenho e registre uma vez.

Duas transformações de texto que pesam muito no Maxwell:
- **Uniforms como UBO, nunca SSBO de `float[]`.** O spirv-cross gera SSBO std430, e cada leitura vira um LDG pela L2 em todo vértice e pixel. Troque por `layout(std140) uniform { vec4 _m0[4096]; }` com `[i >> 2][i & 3]` (com índice literal, a posição calculada no script vira leitura direta do banco de constantes). Ligue uma janela de 64 KB, o máximo de um UBO. Cada bind de buffer regrava a constbuf do driver: só ligue o que os shaders leem.
- **Sem pack/unpack de meia precisão.** Um tradutor que guarda duas metades de 16 bits num float gera `packHalf2x16`/`unpackHalf2x16` em toda escrita e leitura. **O `uam` não elimina essas conversões** (cada uma vira F2F/PRMT), e os fragment shaders do God of War saíam com ~3x as instruções. Troque cada posição que só é lida como par por uma variável `vec2`, e deixe o shader intocado se algum índice não for literal.

Limitações do `uam` vistas lá: sem extensão de FP16; não otimiza pack/unpack de half. Ponha a revisão do `uam` e do spirv-cross na chave do cache.

**Passes sem cor:** num pipeline com máscara de cor zero (sombra, pré-passe de profundidade), um fragment shader sem discard, sem store fora da cor, sem átomos e sem chamadas pode ser descartado. A análise conservadora do SPIR-V é barata.

## Pós-processamento e escala

- **FSR 1.0** (AMD, MIT): EASU para ampliar e RCAS para nitidez.
  - **Pule o EASU quando a tela não passa de 1,05x a imagem** (720p no portátil: 1269 → 1280). É um passe de 12 amostras na tela toda por um ganho invisível. Ele também não serve para reduzir.
  - **Com a nitidez em 0, use a padrão da AMD** (0,2 stop); senão, perto de 1x o FSR não muda nada. Nível 1..10 → `k = exp2(−2·(1 − s/10))`.
  - Em compute: EASU escalar com 12 `imageLoad` (sem gathers) e RCAS em cruz de 5 amostras, com remoção de ruído; grupos de 8x8.
- Cadeia do God of War: FXAA na resolução interna → EASU (se ampliar) → passe final no retângulo da tela (RCAS, cor, dither), todos com o mesmo triângulo de tela cheia. **Com tudo desligado, o blit de sempre**, custo zero.
- **Proporção:** se a imagem difere da tela em menos de 1,5% (1271 contra 1280), estique em vez de faixas pretas.
- **Portátil e TV:** a cada quadro, compare `appletGetOperationMode()`; se mudou, `nwindowSetDimensions` (1280x720 ou 1920x1080) e refaça a swapchain. A resolução interna pode ter um valor por modo.
- **Diagnóstico de tela preta num passe:** ponha nos shaders um modo de teste ligado por uniform (só a amostra; só a coordenada) e leia de volta a média de cada estágio (`dkCmdBufCopyImageToBuffer`). Isola amostragem, coordenadas e descritores sem rebuild.

## Vídeo (FMV) pelo NVDEC

- FFmpeg do devkitPro com `AV_HWDEVICE_TYPE_NVTEGRA`; aceite só `AV_PIX_FMT_NVTEGRA` no `get_format`. Pela CPU, 1080p60 não aguenta.
- **Cópia pelo VIC** (`av_hwframe_transfer_data`): endereço e pitch alinhados a 256 e páginas inteiras, ou o FFmpeg cai numa cópia pela CPU. Pool próprio (`av_buffer_pool_init` com `aligned_alloc(0x1000, ...)`), pitch `(w·bps + 255) & ~255`, plano UV num offset alinhado a 4 KB.
- **YUV → RGB na GPU:** o quadro NV12 vai cru para o anel, e um shader de tela cheia o lê como storage buffer e converte (faixa limitada, BT.601 ou BT.709). A CPU só copia ~3 MB por quadro em 1080p.
- Caminho do arquivo com `file:` na frente ([06-runtime.md](06-runtime.md), problema 11).
- **Texturas de um quadro só** (vídeo do jogo decodificado na CPU): descarte rápido, senão a memória acaba em minutos.

## Tela de carregamento

O jogo leva uns 35 s até o primeiro quadro (fontes, arquivos do disco) e mais uns 10 s até animar. Antes, isso era tela preta. Agora `switch/src/host/nx_loading.cpp` desenha uma tela inteira num único passe de shader (`switch/shaders/loading.frag`, sem texturas): chão de grade em perspectiva, anel de barras de espectro com arcos girando, "CARREGANDO" em pontos de LED e barra de progresso com porcentagem.

- **Shaders próprios do porte:** ficam em `switch/shaders/` e passam pelo mesmo `dksh.cmake` dos do upstream. O `CMakeLists.txt` percorre uma lista de caminhos (`GHC_SHADER_SOURCES`), e cada shader vira `k<Nome><Estágio>Dksh` em `build/nx/shaders`.
- **Progresso:** não há medida real do boot, então ele é estimado pelo tempo do boot anterior, gravado em `boot-seconds.txt` na pasta de dados (45 s na primeira vez). A barra vai linear até 80% nesse tempo e depois se aproxima de 95% sem parar.
- **Fim:** quando chegam 20 quadros do jogo seguidos, com no máximo 100 ms entre eles (ou quando começa um vídeo), a barra se completa em 0,45 s e a tela some em 0,7 s sobre o jogo, com blend `SrcAlpha/InvSrcAlpha`.
- **Ritmo:** enquanto a tela de carregamento está ativa, o laço principal espera só 1 ms por quadro do jogo, então ela anima a 30 fps em vez dos 15 do laço ocioso.
- **Prévia no PC:** o mesmo fragment shader roda em WebGL2 trocando o cabeçalho (`#version 300 es`, uniforms soltos) e invertendo `gl_FragCoord.y`, porque o deko3d usa origem no canto superior esquerdo. Isso permite ajustar o visual sem gastar uma rodada de build no console.
