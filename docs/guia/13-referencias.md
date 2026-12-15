# 13 - Trabalhos parecidos e o que aproveitar

Projetos que já resolveram partes do que fazemos: recompilação estática, PS2 em ARM, jogos no Switch. Antes de atacar um problema grande, procure aqui e na internet (regra do projeto: não reinventar a roda). Levantado em 2026-12-12 por quatro pesquisas em paralelo. Os links e as afirmações são dos próprios projetos. O que foi medido por nós está marcado.

## Renderer no Switch: Mesa GL contra deko3d

- **sms-switch** (port de Super Mario Sunshine, https://github.com/chasem-dev/sms-switch, MIT).
  - Tem o **dkgl** (`switch/src/dkgl/`, ~5.500 linhas): o subconjunto do GL 4.3 que o renderer do jogo usa, escrito sobre o deko3d. O renderer continua chamando GL. O dkgl escreve só os comandos do estado que mudou.
  - Medido por eles: o nouveau do Mesa gasta ~30 µs de CPU por desenho. Com o dkgl, a thread do GL caiu pela metade, e o jogo foi de 39,5 para ~58-60 fps.
  - Entra pelo SDL com `--wrap` (`dkgl_sdl.cpp`), como os nossos shims.
  - Shaders: o UAM, compilador do deko3d, roda dentro do jogo como biblioteca (`tools/uam/build-uam.sh`, com um patch do escalonador da Maxwell), com cache no SD e um pacote pré-compilado (`tools/dkgl/make-pack.sh`).
  - **Limites:** é de um contexto só, chamado por uma thread de cada vez. O estado fica num `State` global (`dkgl_state.h`), com os objetos (`Names<...>`) dentro dele. Para dois contextos (host e worker do GS), é preciso separar os objetos compartilhados do estado por contexto.
  - **Cobertura para o God of War** (medido): das 107 funções GL que o renderer do GS e os nossos shims usam, ~80 já existem no dkgl. Faltam `glTextureBarrier`, buffer de textura, `glCopyImageSubData`, `glVertexAttribFormat`/`Binding`, alguns `glUniform*` e queries. O compute só serve aos nossos remendos de upload e readback, que viram cópias no deko3d.
- **NFS Most Wanted no Switch** (https://github.com/StevensND/nfsmw-nx/pull/27): deko3d contra NVK na mesma corrida, 27,7 contra 26,2 fps de média e 21,9 contra 15,2 no pior trecho. O NVK gasta ~49 ms criando cada pipeline nova.
- **NetherSX2_nx** (https://github.com/NaGaa95/NetherSX2_nx): backend deko3d do AetherSX2, mas as tabelas virtuais de um núcleo fechado são sobrescritas. A emulação do GS (vértices, cache de texturas) fica no núcleo fechado. O compilador (`compiler/`) é GPL. Serve como consulta, não para copiar.
- **Mesa mais novo para o Horizon** (https://github.com/danfromtico/mesa-switch, 26.3): tem NVK e GL por nvc0 ou Zink. O bug do pushbuffer compartilhado entre contextos do nouveau foi corrigido no upstream do Mesa só por volta de 2022 (MR 10752). Não está confirmado se o port tira a necessidade da nossa trava global do GL.

## VU1 e recompilação de PS2

- **gitaroo-man-native** (https://github.com/erinxocon/gitaroo-man-native): um microprograma só, de entrada 0x1B68, reescrito em C++ nativo levou o trecho pesado de 30 a 60 fps. O caminho pela GPU (`PS2X_VU1_GPU`) é trabalho **a mais**: a CPU continua calculando cada vértice. Para ser exato, o shader precisa de fp64, que a Maxwell do Switch faz muito devagar. A verificação, que vale copiar, recalcula cada vértice na CPU e compara com o pacote, além de comparar quadros inteiros.
- **Ace Combat 5** (https://github.com/sal063/Ace-Combat-5-Static-recompilation): reconhece microprogramas pelas palavras da micro-memória (`rn_vp.c`). Tem um modo de verificação que compara os pacotes kickados quadword a quadword, e um programa de sombra nativo.
- **mangoostaa/god-of-war-recomp** (https://github.com/mangoostaa/god-of-war-recomp/blob/main/docs/RENDIMIENTO.md): o mesmo God of War, com otimizações medidas que mantêm o resultado exato. Flags preguiçosas (333 → 293 ms), juntar blocos com correção de flags (233 → 154 ms) e FMAC com SIMD (de 11,5-12 para 13,2-14,4 fps). Agrupar os pacotes do GS em 64 KB levou de 15,0 para 16,8 fps.
- **gow-native-pc** (https://github.com/Vnnc1/gow-native-pc/releases, o nosso upstream): cada versão traz o ganho medido. FINISH antecipado (+20% em combate), entrega mais barata para a thread do GS (+3,5%), PGO (+5% de média, +13% em combate) e fast VU (−12% de trabalho da VU1).
- **GT4 no Switch** (a partir do GT4Recomp): deko3d, e dois programas de triangle strip da VU1 escritos à mão. 16 a 37 fps numa corrida de seis carros, sem overclock (não verificado por nós).
- **ps22switch** (https://github.com/DevCrashDay/ps22switch): recomp genérico de PS2 para Switch.
  - O EE vira C++.
  - Os programas da VU1 são gravados em testes, compilados para NEON e achados por fingerprint; os desconhecidos vão para um interpretador e são compilados em segundo plano.
  - Usa três threads, uma por núcleo (emulação, VU1 e GS), e o GS é desenhado em compute no NVK.
  - É o modelo mais próximo da ferramenta automática, mas mais lento que o PCSX2.
- **ps2-web-recomp** (https://github.com/snuri00/ps2-web-recomp): fecha o lote do GS só quando uma carga de paleta ou uma transferência se sobrepõe ao que o lote lê ou escreve (`batch_conflict()`). Isso levou de ~650 para ~80 dispatches por quadro.
- **ps2-native-recomp** (https://github.com/exoteric33/ps2-native-recomp): no navio do GoW I, trocar o `vector::insert` por um array próprio e mover o envio para uma thread auxiliar rendeu +14%.

## Renderer de PS2 em geral

- **PCSX2** (https://github.com/PCSX2/pcsx2, `pcsx2/GS/Renderers/HW/`):
  - Envia o vértice cru, de 32 bytes, e o vertex shader aplica XYOFFSET e a escala.
  - Sprites e linhas são expandidos no vertex shader (`vs_expand`).
  - Um registrador só marca "sujo", e mudanças que não afetam o desenho não quebram o lote (`TestDrawChanged`).
  - Todo o estado GL fica em cache (`GLState.h`), e os uniforms só sobem quando mudam.
- **paraLLEl-GS** (https://github.com/Arntzen-Software/parallel-gs): o GS inteiro em compute Vulkan. Precisa de recursos que o GL 4.3 do Switch não tem, e continua limitado pelo trabalho de CPU por primitiva. Não serve para o Switch.

## Lições que valem para qualquer jogo

1. **Meça o teto antes de reescrever** ([09](09-desempenho.md)). A pesquisa apontava o deko3d como o maior ganho, mas o teste de descartar os desenhos mostrou que o limite do God of War estava em outra etapa.
2. **O ganho grande da VU1 vem de código nativo na CPU**, programa por programa, com verificação pacote a pacote. Não vem da GPU.
3. **No Switch, o driver GL do Mesa custa caro por chamada.** Um renderer que faz muitos desenhos pequenos ganha com o deko3d, ou com o dkgl por baixo do GL, sem reescrever o renderer.
4. **A divisão dos 3 núcleos é a primeira coisa a acertar** num runtime com várias threads. O Horizon não reveza threads de mesma prioridade.
