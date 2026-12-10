# Launcher, atualizador, troféus e CI do porte de referência

Fonte: `launcher/main.c`, `launcher/updater.c`, `launcher/trophies.c`, `launcher/build.sh`, `tools/make_launcher_assets.ps1` e `.github/workflows/build-launcher.yml` do gow-nx (commit `f2ddeba`). O que serve para qualquer jogo subiu para o guia ([04-console.md](../../guia/04-console.md), [08-nsp.md](../../guia/08-nsp.md)); aqui fica o desenho completo.

## Visão geral

`gow-nx.nro` é um NRO em C puro, sem SDL e sem GPU. Ele desenha num framebuffer de CPU, toca música, lê opções, saves e troféus do SD e passa a vez para `gow1.nro` ou `gow2.nro` pelo hbloader. Ficar fora do runtime do jogo, que é pesado, deixa ele leve; e serve de tela de opções para o que exige reabrir o jogo (o renderizador, por exemplo).

Ordem no `main`: pasta tirada do `argv[0]` → `romfsInit` → fundo → `plInitialize(PlServiceType_User)` + `psmInitialize` + FreeType → framebuffer → `padConfigureInput` → música, opções, capas → checagem de atualização em thread → laço `appletMainLoop` com quatro telas (principal, opções, troféus, atualizador) → limpeza na ordem inversa.

## Desenho em software

- **Framebuffer:** `framebufferCreate(&fb, nwindowGetDefault(), 1280, 720, PIXEL_FORMAT_RGBA_8888, 2)` + `framebufferMakeLinear`. Por quadro, `framebufferBegin(&fb, &stride)` e `framebufferEnd`.
  - **Armadilha:** o `stride` vem em **bytes**. Divida por 4 antes de usar como pitch.
  - Pixel RGBA8888 little-endian: o `u32` é `R | G<<8 | B<<16 | A<<24`.
- **Quadro em cache:** a tela inteira é desenhada num buffer próprio só quando algo muda (tecla, animação, relógio a cada 60 quadros). Por quadro, só se copia esse buffer linha a linha e se desenha por cima o que anima sempre (a borda pulsante). Blend em CPU de tela cheia a cada quadro seria caro.
- **Primitivas:** retângulos de cantos arredondados com anti-aliasing por cobertura, blend inteiro por canal, linhas com fade nas pontas.
- **Bateria e relógio:** `psmGetBatteryChargePercentage`, `psmGetChargerType`; `localtime` (a libnx já dá hora local).

### Fundo cru

`bg.bgra` tem exatamente 1280x720x4 = 3.686.400 bytes, em ordem B,G,R,A. Sai no PC do `System.Drawing` (`LockBits` com `Format32bppArgb`, que fica BGRA na memória) pelo `make_launcher_assets.ps1`, que também gera o ícone 256x256. Ao carregar, troca R com B. Não há decodificação no boot nem dependência de biblioteca.

### Capas

Procura `capa_<id>` em `.webp`, `.png`, `.jpg`, primeiro em `data/launcher/` no SD (personalização) e depois no romfs. WebP com `WebPDecodeRGBA`; PNG e JPEG com `stb_image`. A redução é "cover" (escala pelo maior fator e corta o centro) com média de caixa, pré-calculada em dois tamanhos.

### Texto com as fontes do sistema

- `plGetSharedFontByType` (`Standard` e `NintendoExt`) → `FT_New_Memory_Face`. A memória é do sistema: chame `plExit` só depois do `FT_Done_Face`.
- **Ícones dos botões** estão na `NintendoExt`, na área de uso privado: A = U+E0E0, B = U+E0E1, X = U+E0E2, Y = U+E0E3, L = U+E0E4, R = U+E0E5, + = U+E0EF. Use a `NintendoExt` quando o código está entre U+E000 e U+F8FF e `FT_Get_Char_Index` acha o glifo.
- **Cache de glifos** (2048 entradas, hash por código e tamanho): sem ele, o FreeType tomava a maior parte do tempo de quadro.
- O `-lharfbuzz` no link existe só porque o `libfreetype.a` do devkitPro depende dele. A ordem que resolve a dependência circular: `-lfreetype -lharfbuzz -lfreetype -lbz2 -lpng16 -lz`.

## Música

- mpg123 numa thread (`threadCreate`, pilha de 256 KB, prioridade 0x2C), lendo `romfs:/music.mp3` direto pelo caminho.
- **O `audout` só toca a 48 kHz.** O MP3 a 44,1 kHz é reamostrado linearmente, guardando a última amostra do bloco anterior para interpolar entre blocos.
- **Buffers do `audout`:** alinhados a 0x1000 e com tamanho múltiplo de 0x1000 (`aligned_alloc`). Quatro buffers de 2048 quadros; `audoutWaitPlayFinish` devolve o buffer tocado, que é reenchido e reenfileirado.
- Fade-in de 1,5 s e fade-out de 0,35 s com curva quadrática. Antes de passar a vez ao jogo, a música para e o `audout` é liberado (`audoutStopAudioOut`, `audoutExit`), para o próximo NRO poder abrir o serviço.
- mpg123 é LGPL-2.1 e entra estático. Eles cumprem a licença indicando a fonte e dizendo que o launcher pode ser religado com outro mpg123 pelo `build.sh`.

## Passar a vez ao jogo (`envSetNextLoad`)

- `envHasNextLoad()` diz se há um hbloader que aceita o próximo NRO. `envSetNextLoad(caminho, "\"caminho\"")` registra o próximo; a string de argumentos vira o `argv` do filho, e o caminho entre aspas é o `argv[0]`. Depois o launcher **sai do `main` normalmente** e o hbloader carrega o jogo.
- Fora do hbmenu (nxlink, outro loader) e **sempre num NSP**, `envHasNextLoad()` é falso. O launcher só avisa. Um launcher dentro de NSP precisaria abrir outro título instalado (`appletRequestLaunchApplication`) ou levar os jogos no mesmo executável.
- Ao sair do jogo, volta-se ao hbmenu, não ao launcher.
- **Pasta pelo `argv[0]`:** o launcher deduz a própria pasta e o próprio caminho dele (`argv[0]` sem `sdmc:` ganha o prefixo). O usuário pode renomear ou mover a pasta.

## Opções compartilhadas

`data/vitart_options.ini`, `chave=valor`. A mesma tabela de opções alimenta o launcher e o mod menu do jogo.
- **Ao gravar, as linhas desconhecidas são mantidas** (mods, chaves de outras versões).
- **Gravação atômica:** escreve `.novo`, apaga o antigo e renomeia (no FAT o `rename` não sobrescreve; veja [guia/06](../../guia/06-runtime.md), problema 3).
- Presets com L/R mexem em duas opções; se a combinação atual não bate com nenhum, aparece "Personalizado".
- Idioma: `language=pt|en` no `.ini`, macro `T(pt, en)`. **Não** há detecção do idioma do sistema. Para isso a libnx tem `setInitialize`, `setGetSystemLanguage` e `setMakeLanguage` (não testado aqui).

## Atualizador (GitHub Releases)

Não se aplica a nós (não distribuímos builds), mas a técnica de rede e de troca do próprio executável serve para outras ferramentas.

- **Rede:** `socketInitializeDefault()` e `curl_global_init` dentro da thread, no começo de cada operação, e o inverso no fim. Sem `nifm`: sem internet, o `curl_easy_perform` falha e vira "sem conexão".
- **curl:** User-Agent obrigatório (a API do GitHub exige), só HTTPS (`CURLOPT_PROTOCOLS_STR "https"`), `SSL_VERIFYPEER 1`, `SSL_VERIFYHOST 2`, redirecionamentos limitados, `LOW_SPEED_LIMIT 1024` por 30 s. Nenhuma configuração de CA: funciona com o padrão do `switch-curl` + `switch-mbedtls`. Flags de link pelo `aarch64-none-elf-pkg-config --libs --static libcurl`.
- **Consulta:** `releases/latest` (que ignora pré-releases), parser de JSON mínimo escrito à mão, resposta limitada a 256 KB, lista fixa de hosts aceitos para o download (`github.com` e os CDNs de assets). Sem token, a API dá 60 consultas por hora por IP.
- **ZIP só com zlib:** acha o EOCD, lê o diretório central, extrai `stored` e `deflate` (`inflateInit2(&zs, -MAX_WBITS)`), confere o CRC32, sem ZIP64. Duas passadas: a primeira valida todas as entradas e aborta se alguma for insegura (`..`, `:`, segmentos vazios); a segunda extrai. Nunca escreve em `data/`, `game/` ou `logs/`. Cada arquivo é gravado em `.upd_tmp` e renomeado.
- **Trocar o próprio NRO em uso:** o romfs mantém o `.nro` aberto. Antes de substituí-lo, pare a música e chame `romfsExit()`. O resto do NRO já está na memória, então `remove` + `rename` funcionam. Um NRO válido tem `NRO0` no offset 0x10. Depois, `envSetNextLoad(próprio caminho)` reabre o launcher novo.

## Troféus

- O `TROPHY.TRP` do Vita **não é cifrado**: cabeçalho de 0x40 bytes com a marca `DC A2 4D 00`, big-endian, número de entradas e tamanho de cada uma; cada entrada tem nome de 32 bytes, offset e tamanho de 64 bits.
- Dentro: `TROP.SFM` (XML em inglês), `TROP_xx.SFM` por idioma (`17` = português do Brasil, `07` = português de Portugal) e `TROPnnn.PNG` (o ícone de cada troféu).
- Os troféus ganhos não vêm do Vita: o runtime do porte grava os IDs em `data/trophy/<NPWR>/unlocked.txt`.
- Pontos no estilo PlayStation: platina 180, ouro 90, prata 30, bronze 15. Os ícones são decodificados com libpng (leitor em memória, `setjmp` para erros) e reduzidos para 52x52.

## Entrada

`padConfigureInput(1, HidNpadStyleSet_NpadStandard)` + `padInitializeDefault`. Repetição automática feita à mão nos direcionais: 22 quadros de atraso e depois um evento a cada 5.

## Build e CI

- **Sem Makefile:** `launcher/build.sh` chama o `aarch64-none-elf-gcc` direto, com `-specs=$DEVKITPRO/libnx/switch.specs` no link. O build do jogo (`scripts/build.sh`) compila em paralelo com `&` e um limite de jobs, e é incremental por `-nt` (objeto mais novo que a fonte e que os headers forçados).
- **CI:** GitHub Actions com `container: devkitpro/devkita64:latest`. O servidor do `dkp-pacman` falha às vezes; eles tentam até 3 vezes com 5 s de intervalo (`dkp-pacman -Syy --noconfirm --needed ...`).
- **Releases:** uma tag `v*` gera o release; um push na `main` atualiza uma pré-release fixa (`launcher-latest`), que o atualizador ignora porque `releases/latest` pula pré-releases.
- Só o launcher é publicado, porque não tem nada do jogo. Os NROs dos jogos nunca são publicados.
