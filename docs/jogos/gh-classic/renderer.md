# GH Classic: o renderer

A técnica geral (mapeamento Vulkan → deko3d, shaders, sincronização, armadilhas) está em [guia/07-renderer.md](../../guia/07-renderer.md). Aqui fica o que é do renderer do GH.

## Como o upstream desenha

- O GH Classic não emula o GS. Ele intercepta o engine Milo da Harmonix e monta um `Frame` (`src/render/frame.h`) com câmera, draws, luzes e alvos de render.
- O `SceneRenderer` do upstream (`src/host/scene_renderer.cpp`, cerca de 3.800 linhas) desenha esse `Frame` com Vulkan.
- O porte copiou o lado CPU quase linha a linha e reescreveu o lado GPU em `switch/src/host/nx_scene_renderer.cpp`.

## Bindings achatados

| Recurso | Binding no deko3d |
|---|---|
| push constants (`mesh_push.h`) | uniform 0 |
| FrameData | 8 |
| fontes vetoriais | 9 |
| mapas do 360 | 16 a 20 |
| mapa de sombra | 24 |

No `x360.frag`, o set 2 (mapas) e o set 0 (textura) usam os mesmos números de binding. Por isso só tirar o `set` não serve.

## Estado (2026-12-09)

Feito:
- **Sombreamento do PS2 completo** (`mesh.vert`/`mesh.frag`):
  - iluminação, tex gen (environ, projetado, esfera), skin, névoa, fontes vetoriais;
  - as 6 blends e os 5 z modes;
  - o bit de stencil do alpha de destino.
- **Texturas e alvos:**
  - texturas com mipmaps;
  - alvos de render (RndTex) com gerações e mipmaps;
  - cópias de tela;
  - a janela do crowd (`inWindow`).
- **Vídeo:** filme (4:3) e quadros do jogo, centralizados em 1280x720 com barras pretas.
- **Capturas de tela:** só com `shots.on` na pasta de dados, em `shots/NNNN.bmp`, com uma linha `[shot]` no log. Para ver a tela sem atrapalhar o jogo, use o `pixelPeek` do sys-botbase.
- **Tempo de GPU por etapa** (sombras, cena, pós) no `[pace]` e no `[hitch]`: cerca de 6,5 ms por quadro (medidos antes de 2026-12-10 como 4 ms, com os carimbos lidos errado; veja [desempenho.md](desempenho.md)).
- **Visual do 360** (`lighting = next_gen`): escrito e compilado, **ainda não visto no console**.
  - Alvo HDR `RGBA16_Float`.
  - `x360.vert`/`x360.frag` com tangentes geradas na CPU (`buildTangents`, segundo vertex buffer, atributo 4).
  - Mapas normal, specular, glow, ramp e cube (cubemap de 6 camadas).
  - Até 8 mapas de sombra `ZF32` 512x512, desenhados só com `mesh.vert`.
  - Pós-processamento (`runPost`): bloom e profundidade de campo.
  - Rampa de gama final.

A fazer:
- TAA (`temporal_aa`) e a reprojeção do pós-processamento;
- MSAA (`msaa` do settings.ini é ignorado);
- modo dock em 1080p (hoje a tela é sempre 1280x720, e o sistema escala).

## Problemas que apareceram aqui

- **Imagem de cabeça para baixo:** é o eixo Y do deko3d, um problema genérico ([guia/07-renderer.md](../../guia/07-renderer.md)). Um teste sintético simétrico não o pegou.
- **`gl_ClipDistance` descartava todos os menus.** A câmera dos menus tem `zRange` 0..0,02, e a profundidade fica entre 0,98 e 1,0. A causa continua em aberto; o `dksh.cmake` tira o corte.
