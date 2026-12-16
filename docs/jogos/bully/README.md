# Bully: Anniversary Edition (Android, arm64)

Não é recompilação nem emulação: o processador do Switch executa direto a biblioteca ARM64 original do jogo de Android. O porte é um carregador (*so-loader*), o [bully-NX](https://github.com/FelipheStival/bully-NX) 0.0.3 (MIT), que faz o papel do Android: JNI, EGL, OpenAL, arquivos e controle. As mudanças deste repositório ficam em `switch/bully/`.

**Uso pessoal.** O APK, os OBBs, os pacotes de dados e o NSP ficam em `ISOS/` e `build/`, fora do git.

## Ficha

| Campo | Valor |
|---|---|
| Versão | 1.4.311, `libGame.so` arm64 (no console, `libBully.so`) |
| Carregador | bully-NX 0.0.3, commit `7e64039`, com `switch/bully/bully-nx.patch` |
| API gráfica | OpenGL ES, no Mesa 26.2.4 (`nvc0`); o Mesa 20.1 do devkitPro não abre o jogo |
| Dados | `data_0..4.zip` sem compressão, cada um com um `.idx` |
| Title ID | `01004255C0D10000` |

## Estado (2026-12-16)

| Etapa | Estado |
|---|---|
| Boot, cenas, pátio, prédio principal | testados no console |
| Desempenho | 29,9 fps no pátio (trava do jogo em 30), 960x540, CPU 1963, GPU 921, memória 1600 MHz |
| Botões de toque | removidos |
| NSP | 2,9 GB, abre pelo ícone com a memória cheia; HOME e voltar, menu de pausa testados |
| Salvar e carregar | testados: gravar no livro, reabrir o jogo e continuar |
| Sombras | ligadas, nível 1 com borda suave: ver [Sombras](#sombras) |
| **Falta testar** | aulas e minigames, cidade, sessão de 30 min, modo sono, dock |
| Vídeos | logo da Rockstar e abertura (viagem de carro, 1min47) tocam; som conferido pelo usuário; A, B ou + pulam |

## Os dados

O pacote do APKMirror trouxe só `data_0` e `data_1`. Os outros três vieram dos OBBs da versão de 2022 (`main.11` e `patch.11`):

- `switch/bully/tools/cmp.py` compara por CRC: dos 956 arquivos de `data_0/1`, 948 são idênticos e 8 diferem (ficam os da 1.4.311);
- `switch/bully/tools/make_packs.py` monta `data_2..4` com o que falta. O mesmo código refaz os `.idx` originais de `data_0/1` byte a byte.

**Risco:** um arquivo que só exista nos `data_2..4` da 1.4.311 faltaria aqui. Nenhum apareceu até agora.

## Build

O Mesa 26 vem pronto nas camadas da imagem `ghcr.io/autorunhq/switch-dev`. Sem Docker: baixe as camadas, confira o SHA-256 e extraia só `portlibs` e `libnx` num prefixo à parte (`switch/bully/tools/layers.py`), para não mexer no `C:\devkitPro`. `devkitA64` e `tools` são junções para ele.

```
git clone https://github.com/FelipheStival/bully-NX build/bully/bully_nx   # commit 7e64039
cd build/bully/bully_nx && git apply ../../../switch/bully/bully-nx.patch && cp ../../../switch/bully/src/* source/
C:/devkitPro/msys2/usr/bin/bash.exe -lc "sh /c/Github/guitar-hero-nsp-port/build/bully/build.sh"
sh build/bully/make_nsp.sh
py nxagent/nxagent.py --usb install build/nsp/Bully.nsp      # 6m28s, 7,2 MB/s
```

`build.sh` e `make_nsp.sh` (cópias em `switch/bully/tools/`) rodam de dentro de `build/bully/`, com `bully.json` (`switch/bully/nsp/`) e `icon-bully.jpg` ao lado.

Nos menus, **B confirma e A volta**: o jogo usa a posição dos botões do Android, não a letra. `+` abre a pausa.

No console, `sdmc:/switch/bully/` guarda `config.txt`, `savegames/` e `shader_cache/`, os mesmos para o NRO e o NSP.

Para testar sem reinstalar 2,9 GB: `elf2nso` e envie para `/atmosphere/contents/01004255C0D10000/exefs/main`. Apague a pasta depois, senão ela vale no lugar do NSP.

## O que foi preciso

| Sintoma | Causa | Correção |
|---|---|---|
| queda no boot, endereço 0, em `ZIPFile::Find` | `data_2..4.zip` ausentes | `make_packs.py` |
| NSP: "Own process handle is unavailable" | é o hbloader que entrega esse handle a um NRO; num título instalado ninguém entrega. Pedir por uma sessão, como ele faz, não funcionou aqui (causa não investigada) | `svcGetInfo` 65001 do Atmosphère (`nsp.c`) |
| NSP: dados no romfs, saves no cartão | o carregador usa caminhos relativos | `chdir` para o cartão e `--wrap` de `fopen`, `opendir` e `stat`, que procuram primeiro no romfs (`nsp.c`) |
| seta de toque nas cenas | o jogo começa em modo toque e volta a ele a cada evento de toque (byte 233 do objeto `GUI`) | o byte fica sempre em "controle" (`patch_no_touch`, `game.c`) |
| as aulas não diriam que botão apertar | o carregador anulava `ShowGamepadInstructions` | voltou ao original (falta ver numa aula) |
| a história começa no portão, sem a viagem de carro | a cena é o vídeo `attractmode.mp4`, e o bully-NX 0.0.3 responde "acabou" a todo vídeo | `movie_patch.c` do [bully-nx2](https://github.com/irolup/bully-nx2) (MIT, FFmpeg), com o decodificador no núcleo 2 |
| o vídeo toca do cartão, mas não do romfs ("cannot open romfs:/...") | o FFmpeg toma `romfs:` por um protocolo, como `http:` | endereço `file:romfs:/...` |
| nenhum botão pula o vídeo | o jogo pergunta pelo botão, mas não atualiza o controle durante o vídeo | leitura direta pelo libnx (`skip_pressed`) |
| o som do vídeo morre no meio e não volta | a fila de som esvaziou e a fonte OpenAL parou; um buffer posto numa fonte `AL_STOPPED` já conta como tocado, então a fila nunca chegava aos 3 exigidos | `alSourceRewind` antes de pôr o próximo, pular o áudio atrasado e reserva de 0,17 para 0,7 s. Provado com um atraso forçado de 3 s (`MOVIE_TEST_STALL`) |
| imagem adiantada em relação ao som depois do HOME | o som pausa, o relógio do vídeo não | descontar a pausa do relógio |
| **o jogo fecha ao abrir a tela de salvar** (`OS_FileFlush` com arquivo nulo) | o bloco de controle do *emutls* tem 32 bytes, com `size` e `align` de 64 bits; o carregador lia 32 bits, e o `align` virava o índice. Todas as variáveis por thread de mesmo alinhamento dividiam um só buffer, do tamanho da primeira (1 byte): a cópia de um texto apagava o nome vizinho no heap, `bully/menusave.xml` | `size_t` nos dois campos e `_Static_assert` dos 32 bytes (`imports.c`). O estrago caía em qualquer vizinho, então outros crashes sem explicação podem ter a mesma origem |
| nenhuma sombra, nem com `shadows 3` | duas causas: `WorldSceneView::Update` só desenha sombra com `effects_level` 2 ou mais, e `clarity 0` dava 1; e a máscara vai para a segunda textura por `glDrawBuffers(1, {COLOR_ATTACHMENT1})`, proibido no OpenGL ES, que o Mesa recusa com erro `0x502` | efeitos separados da resolução (`effects`) e o desvio que o jogo já tem para Adreno forçado só nesse ponto (`patch_shadow_mask_target`, `game.c`) |
| um quadro de 150 a 200 ms a cada 5 s | os diagnósticos gravando no cartão. O suspeito principal é o `debug_log`: com ele ligado o engasgo volta, mesmo com o registro de fps gravando só uma vez por minuto | `debug_log 0` e `fps_log 0` no uso normal |

## Desempenho

| | 1ª build (NRO) | versão final (exefs sobre o NSP) |
|---|---|---|
| abertura até a 1ª imagem do jogo | ~50 s | ~35 s |
| cena de abertura | 24 a 25 fps | 27 a 30 fps |
| pátio | 27 a 29,5, um engasgo a cada 5 s | 29,9, com 0 a 2 quadros acima de 45 ms a cada 5 s |

As mudanças entraram juntas, sem medir uma a uma: registro de fps, `debug_log` desligado (3 MB escritos em 9 min), CPU de 1785 para 1963 MHz, memória em 1600 MHz e cache de shaders já preenchido pela sessão anterior. Os percursos também não foram os mesmos.

A memória usada ficou estável em ~712 MB nos últimos 2 min de uma sessão de 9 min, de 3,2 GB disponíveis.

Ajustes em `config.txt`, se sobrar folga: `clarity` (resolução: 0 = 960x540, 2 = nativa), `shadows`, `anisotropy`. Não mexer em `gl_thread` sem um teste longo: o motor troca o contexto GL de thread.

## Sombras

São do próprio jogo: não há o que trazer do ISO de PS2. Por quadro: o cenário é desenhado do ponto de vista do sol (mapa de 2048x2048), a máscara é calculada na tela pela profundidade, e a cena lê a máscara.

| `shadows` | Passadas | fps na saída do dormitório (a vista mais pesada achada) |
|---|---|---|
| 0 | nenhuma | 29,9 |
| 1 | uma | 29,7 a 29,9 |
| 2 | duas | ~28,3 |
| 3 | duas, mais um efeito de tela | 27,5 a 28,9 |

Medido parado no mesmo lugar, trocando o nível a cada 15 ou 20 s. O custo é a segunda passada, não o filtro: por isso o nível 1 usa aqui o filtro suave dos níveis altos (`patch_shadow_soft_filter`). Não foi medido na cidade.

`shadow_strength` é a escuridão, em % da original (170 por padrão, com teto de 0,85 no shader); não custa fps. `effects` 0 segue a resolução, com mínimo 2 se houver sombra. O nível 2 também liga o relevo das paredes.
