# God of War: executável e NSP

Como o código gerado vira um jogo instalável no Switch. O caminho genérico está em [08-nsp.md](../../guia/08-nsp.md); aqui fica o que é deste jogo.

## O executável (`gow`)

Alvo `gow` / `gow_nro` em `switch/gow/CMakeLists.txt`:

| Parte | De onde vem |
|---|---|
| `main.cpp` | do upstream (`ps2xRuntime/src/main.cpp`), sem mudança |
| `gow_game` | as 6416 fontes geradas + `register_functions.cpp` (em `-O0`) |
| `ps2_runtime` | o runtime do Tobiichi-Port com os patches do gow-native-pc |
| `vu1n_*.cpp` | o VU1 pré-compilado (`GOW_VU1N_DIR`) |
| `gow_nx_startup.cpp` | clocks, romfs, argv, configurações, log, saída |
| `gow_nx_paths.cpp` | cartões de memória no SD |
| `switch/src/nx_threads.cpp` | do GH: pilha de 4 MB por thread, threads de trabalho nos núcleos 1 e 2 |

```sh
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/Github/guitar-hero-nsp-port && \
  cmake build/gow-nx -DGOW_VU1N_DIR=/c/gow-build-clang/ps2xRuntime/vu1n_generado && \
  ninja -C build/gow-nx gow_nro"
```

Sai `build/gow-nx/gow.elf` (1 GB com símbolos) e `gow.nro` (100 MB).

### Armadilhas do link

- **Jogo e runtime se referem um ao outro.** A tabela de endereços (`g_ps2RecompiledFunctionTable*`) está em `register_functions.cpp`, e o runtime a lê. Com as duas bibliotecas estáticas em sequência, sobram referências sem definição. Use `-Wl,--start-group gow_game ps2_runtime -Wl,--end-group`. O `$<LINK_GROUP:RESCAN,...>` do CMake não serve: a toolchain do devkitPro não declara o recurso para C++ ("Feature 'RESCAN' ... is not supported for the 'CXX' link language").
- **Arquivos embutidos.** O CMake do upstream transforma em vetor de bytes a arte de abertura (`gowBrandImage`, `games/gow1/assets/ratone/ratone-original-corrected.png`) e a fonte de ícones (`gowFuenteIconos`, `assets/fuentes/Cinzel.ttf`). A função `gow_embed` faz o mesmo.
- **GLFW fora do renderer.** `gow_iconos.cpp` chama `glfwGetKeyName`, e `gow_integracion.cpp` chama `glfwSetWindowAttrib`. O shim responde vazio, porque não há teclado nem janela de desktop.
- **miniaudio.** `ps2_audio_device.cpp` abre um `ma_device`. Sem backend de som no Switch, `ma_device_init` devolve `MA_NO_BACKEND`, e o som vai pelo caminho do raylib sobre SDL3 (`raylib_nx.cpp`).

## Onde o jogo lê e grava

| O quê | Onde | Por quê |
|---|---|---|
| disco (ELF, `PART1.PAK`, IRX) | `romfs:/usa/` | `PART1.PAK` tem 4,15 GB e o cartão é FAT32 (máximo de 4 GB por arquivo) |
| log, caches, perfis | `sdmc:/switch/gow/` (pasta de trabalho) | o romfs é só leitura |
| configurações | `sdmc:/switch/gow/env.txt` (`CHAVE=valor` por linha, `#` comenta) | lido antes de tudo, sobrescreve os padrões |
| cartão de memória | `sdmc:/switch/gow/mc0/Mcd001.ps2` | ver abaixo |

O `main` do upstream recebe o ELF em `argv[1]`. Um aplicativo não tem argv, então `gow_nx_startup.cpp` monta `romfs:/usa/SCUS_973.99`. Pelo nxlink, um argumento explícito vale.

**Os cartões de memória são dois caminhos diferentes, e os dois vão para o SD.**

- O que o jogo usa para salvar é uma imagem única, `Mcd001.ps2` (8,6 MB, formato do PCSX2), aberta pelo driver do cartão (`ps2xIOP/src/emulator/core/memory_card.cpp`). O caminho vem de `GOW_MC0` ou, sem ela, da pasta do ELF. No NSP essa pasta é o romfs, somente leitura: **até 2026-12-14 o port não salvava**. `gow_nx_startup.cpp` agora define `GOW_MC0=sdmc:/switch/gow/mc0/Mcd001.ps2`.
- `IoPaths::mcRoot` (`<pasta do ELF>/mc0`) é de outra camada do runtime, que o God of War não usa para salvar. `gow_nx_paths.cpp` troca esse caminho com `-Wl,--wrap` em `PS2Runtime::loadELF` (o `main.cpp` chama a função de outro objeto), e é ele que cria a pasta `mc0`.

No primeiro save, o jogo avisa que o cartão não está formatado e pergunta se deve formatar, **com "No" já marcado**, como num PS2 com cartão novo: escolha "Yes". O arquivo abre no PCSX2, e um `.ps2` do PCSX2 com saves da versão USA pode ir para o mesmo lugar (não testado).

Depois de cada save, o runtime tenta guardar uma cópia para o lançador do PC e mostrava "Launcher backup failed" na tela. `switch/gow/patches/save-backup-notice.patch` pula essa cópia quando não há `GOW_SAVES_DIR`.

Teste feito no console: salvar no altar do convés (`ATHN01D`), fechar o jogo, abrir, Load, e voltar ao altar. O `nxagent` mostra o tamanho do arquivo como -1 enquanto o jogo o mantém aberto.

**As configurações.** No PC, o lançador passa as opções por variáveis de ambiente (o `gow-native.boot`). `gow_nx_startup.cpp` define os padrões do Switch com `setenv(..., 0)`, sem sobrescrever o que já veio. Entre eles: GS em thread própria, VU1 sem JIT x86-64 e tela 1280x720 16:9. Antes deles vem o `sdmc:/switch/gow/env.txt`, que sobrescreve: é por ele que se testa uma opção sem recompilar (`sh switch/gow/tools/try_env.sh <segundos> CHAVE=valor ...`).

**O log.** Enquanto o jogo roda, o arquivo de log no SD fica aberto por ele, e nem o FTP nem o nxagent o leem. Com `GOW_LOG_HOST=<ip do PC>` no `env.txt`, o stdout e o stderr vão por TCP (`nxlinkStdio`, porta 28771) para `py switch/gow/tools/log_listen.py build/gow-live.log`; o `try_env.sh` põe o IP sozinho. Sem a chave, o log vai para `sdmc:/switch/gow/gow.log`.

## O NSP

```sh
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/Github/guitar-hero-nsp-port && sh switch/gow/tools/make_nsp.sh"
```

- ID `01004757C0D10000` ("GW" = `4757`; faixa de aplicativo, para o *title takeover* valer). O NPDM fica em `switch/gow/nsp/gow.json`, uma cópia do NPDM do GH com o ID trocado.
- O romfs recebe o disco extraído pelo pipeline do PC (`build/gow-pc/data/gow1/discs/usa`, ou `GOW_DISC_DIR`) por hardlinks. Ficam de fora `mc0/`, `mc1/` e `.gow-save-slots/`, que o runtime grava.
- O ícone é `tools/art/icon-gow.jpg` (ignorado pelo git, como os do GH). É a capa original americana do PS2, a "God of War (USA)" do [libretro-thumbnails](https://github.com/libretro-thumbnails/Sony_-_PlayStation_2), recortada em quadrado sem a faixa do PlayStation 2 e reduzida a 256x256: `ffmpeg -i gow.png -vf "crop=496:496:8:84,scale=256:256:flags=lanczos" -q:v 2 icon-gow.jpg`. A capa inteira fica em `tools/art/gow.png`.
- O resultado é `build/nsp/GodOfWar.nsp`: 8,0 GiB com o disco original (redump, 7,9 GiB de romfs), em **cerca de 30 minutos**, ou 4,0 GB com o disco antigo, em 15. O hacBrewPack copia e cifra tudo. Durante o trabalho ele ocupa mais 16 GB no disco.
- No bash do devkitPro `LOCALAPPDATA` e `USERPROFILE` chegam **vazios**: passe os dois no comando, e o `GOW_DISC_DIR` e a pasta do build com caminho absoluto. Não exporte `MSYS_NO_PATHCONV` aqui, e não leia o resultado por um `tail`, que esconde o código de saída:

```sh
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/Github/guitar-hero-nsp-port && LOCALAPPDATA='C:\\Users\\<você>\\AppData\\Local' USERPROFILE='C:\\Users\\<você>' GOW_DISC_DIR=$PWD/build/gow-redump/gow1/discs/usa sh switch/gow/tools/make_nsp.sh $PWD/build/gow-nx-rel"
```

- **Desinstale antes** (`py nxagent/nxagent.py uninstall 01004757C0D10000`): por cima da mesma versão, o instalador não apaga o conteúdo antigo, e 4 a 8 GB ficam esquecidos no cartão (`remove_older` em `nxagent/sysmodule/source/install.c` só age quando a versão muda). O save fica em `sdmc:/switch/gow/mc0` e não é tocado.
- A instalação é em fluxo e nada fica de passagem no cartão. Prefira o cabo: `py nxagent/nxagent.py --usb install build/nsp/GodOfWar.nsp` levou 23 min (6,0 MB/s); pela rede são 45 a 60 min. Uma instalação cortada recomeça do zero, e o pedaço parcial é apagado sozinho ([12-agente.md](../../guia/12-agente.md)).

**Para iterar sem reempacotar:** com o NSP instalado, troque só o executável pela substituição de exefs do Atmosphère. Primeiro rode `elf2nso gow.elf main.nso`, depois envie o arquivo para `sdmc:/atmosphere/contents/01004757C0D10000/exefs/main` e abra o título de novo. O disco continua o do NSP ([09-desempenho.md](../../guia/09-desempenho.md#banco-de-testes-com-cenário)).

## Maiúsculas no romfs

O jogo pede seus módulos do IOP em minúsculas (`IOP_MOD/sio2man.irx`), e o disco os tem em maiúsculas (`SIO2MAN.IRX`). No Windows não faz diferença; no romfs faz. Sem os arquivos, três módulos (`mc2_d`, `ds2u_d`, `smpd_iop`) não carregam, os outros caem em HLE, e o boot para antes do primeiro quadro, com o EE esperando o IOP. O `make_nsp.sh` dá a cada arquivo pequeno do disco (até 16 MB) também o nome em minúsculas. O `PART1.PAK` fica de fora, para não somar outros 4 GB.

No Windows, os dois nomes só cabem numa pasta que diferencia maiúsculas: o `make_nsp.sh` liga isso no romfs com `fsutil.exe file setCaseSensitiveInfo` (as subpastas herdam). Em `C:\Github` o `fsutil` foi recusado ("Access is denied", e ainda assim saiu com 0): o `cp` parava em `are the same file` e, com `set -e`, o script saía sem gerar o NSP, deixando o antigo em `build/nsp`. Agora o script confere com `queryCaseSensitiveInfo` e, se preciso, monta o NSP em `%LOCALAPPDATA%\ps2-iso-switch-port\gow-nsp` (mesmo volume, para os hard links). Confira a data do `GodOfWar.nsp` antes de instalar.

Para testar uma correção dessas sem reempacotar, use o LayeredFS do Atmosphère: um arquivo em `sdmc:/atmosphere/contents/01004757C0D10000/romfs/usa/...` aparece no romfs do jogo instalado. Foi assim que os IRX em minúsculas foram testados.
