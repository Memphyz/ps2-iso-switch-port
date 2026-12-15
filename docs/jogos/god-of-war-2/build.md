# Build do God of War II

O mesmo caminho do [God of War I](../god-of-war/build.md), com uma árvore de PC própria (`build/gow2-pc`), porque o runtime leva um patch que trava o GoW 1.

## 1. PC

```sh
git clone upstream/gow-native-pc build/gow2-pc
mkdir -p build/gow2-pc/data && cp -r build/gow-pc/data/_tools build/gow2-pc/data/   # poupa o download
cp switch/gow2/games/gow2/game.toml build/gow2-pc/games/gow2/
cp switch/gow2/games/gow2/pc-patches/*.patch build/gow2-pc/engine/patches/
```

```powershell
cd build\gow2-pc
powershell -ExecutionPolicy Bypass -File tools\pipeline\build.ps1 -Game gow2 -Stages tools,fetch,discs `
  -Discs "C:\Github\guitar-hero-nsp-port\ISOS\God of War II (USA)\God of War II (USA).iso" -BuildRoot C:\gow2-build
py -I ..\..\switch\gow2\tools\gow2_toc.py data\gow2\discs\usa --fix   # só na "Infernal edition"
py -I ..\..\switch\gow2\tools\gow2_hero_fix.py data\gow2\discs\usa   # só na "Infernal edition"
powershell -ExecutionPolicy Bypass -File tools\pipeline\build.ps1 -Game gow2 -Stages configure,recomp,sync,build -BuildRoot C:\gow2-build
```

O perfil (`switch/gow2/games/gow2/game.toml`) aponta o mapa de funções, a config do recompilador e os overrides para `upstream/GoW2-nativo-PS2`. Os nomes dos patches começam com `zzzz` para entrarem depois dos 85 do gow-native-pc.

Com as capturas em `data/gow2/vu1_capture` e `data/gow2/iop_modules`, o estágio `native` gera o código do VU1 e do IOP e recompila:

```powershell
powershell -ExecutionPolicy Bypass -File tools\pipeline\build.ps1 -Game gow2 -Stages native -BuildRoot C:\gow2-build
```

### Rodar sozinho, sem janela

O override do GoW 2 tem o próprio roteiro de controle, `GOW2_PAD_SCRIPT`; o `GOW_PAD_GUION` do pipeline é do GoW 1. Com `GOW_WINDOW_HIDDEN=1` e `GOW_AUDIO=0`, `GOW2_PAD_SCRIPT="15:start,20-280/3:x"` vai do título à primeira luta em cerca de 3 minutos. `GOW_HOST_SHOT=<n>` grava o quadro `n` da janela em `host_shot.png`. `GOW_VU1_CAPTURA=<pasta>` e `PS2X_IOP_DUMP_MODULES=<pasta>` fazem as capturas.

### `use of undeclared label 'L73a2'` no IOP

O `989NOMID.IRX` do GoW 2 tem duas palavras de salto seguidas (dados dentro do `.text`), e o `tools/iop/iopn_gen.py` pulava para um rótulo que não existe. A correção, do GoW2-nativo-PS2, está no `zzzz-gow2-runtime.patch`.

### Divisão por zero que só o PC mostra

O configure do Switch aplica os patches dele na mesma árvore do PC, e o PC passou a fechar no começo. O `gs-mesh-path.patch` divide por `input.nreg`, que é 0 até chegar a primeira etiqueta GIF. No ARM a divisão por zero dá 0 e o código segue certo; no x86 o programa para. Agora a conta só é feita com registradores pendentes. O mesmo trecho existe em `switch/gow`, onde é inofensivo.

### Saltar de fase

`GOW_WARP="CMBT11@4;ISLE20;CMBT11@4;PAL15"` usa o salto do próprio jogo, a partir da primeira luta. Os nomes são os dos WAD sem a extensão; `@<s>` é o tempo naquela fase e `GOW_WARP_STAY` o padrão. O código é `gow2_warp.h`, no `zzzz-gow2-warp.patch`; o log diz `[gow-warp] request|arrived|timeout|done`.

O jogo carrega a fase nova **com a atual ainda na memória**, numa área de 20 MB (heap `Levels`). Na abertura só 3,5 MB estão livres, porque o menu e o Colosso continuam carregados. Quando a área enche, um recurso não é criado, o grupo dele não abre e o jogo cai ao fechá-lo (`0x185978` lê uma pilha vazia). O log mostra `alloc failed` e a ocupação de cada heap.

Caminho que funciona: sair por `RHOD30`, depois passar por `BOG05`, que deixa de 8 a 11 MB livres. As arenas `CMBT` são más pontes: o arquivo tem 2 MB, mas reservam 7,8 MB, e a fase seguinte manda lixo para a VIF1 (acontece igual com o envio antecipado de quadros desligado).

`switch/gow2/tools/capture_zones.py` percorre as 122 áreas em paralelo, sem janela, e captura o microcódigo da VU1 de cada uma. O que já foi visitado fica em `done.txt`, então dá para repetir e continuar:

```sh
py switch/gow2/tools/capture_zones.py C:/gow2-build-clang/ps2xRuntime/ps2EntryRunner.exe build/gow2-test/zones --jobs 3
```

## 2. Switch

O projeto é `switch/gow2`, uma cópia de `switch/gow`. **O GoW 1 está estável e não precisa de build novo**: o que o 2 precisar muda aqui. Só um ganho de desempenho medido no 2, que também sirva ao 1, justifica recompilar e reinstalar o 1. Diferenças: a árvore do runtime, o nome do executável, a pasta de dados (`sdmc:/switch/gow2`, para não tocar no save do 1), e a falta dos arquivos com endereços do GoW 1.

```sh
cmake -G Ninja -S switch/gow2 -B build/gow2-nx -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake
```

O configure aplica `switch/gow2/patches` na árvore do PC. Não o rode durante um build do PC.

### Build de entrega, com PGO

A versão instalada sai de `build/gow2-nx-rel`, com o perfil de `build/gow2-pgo-data`:

1. Build instrumentado: `-DGOW_PGO=generate` em `build/gow2-nx-pgo`.
2. Treino no console: `sh switch/gow2/tools/pgo_train.sh` (o jogo fechado). Ele põe o instrumentado no exefs do título, roda a primeira luta e as fases pesadas pelo salto de fase, com um cartão de teste, e baixa os `.gcda`. Uns 10 minutos.
3. Build de entrega: `-DGOW_PGO=use` em `build/gow2-nx-rel`, depois `elf2nso`. O perfil não precisa ser refeito a cada mudança pequena: `-Wno-coverage-mismatch` aceita o que mudou, só perde a otimização nas funções alteradas. Refaça quando o código da VU1 for gerado de novo.
4. Teste pelo exefs (`/atmosphere/contents/01004757C0D20000/exefs/main`), e só depois o NSP: `sh switch/gow2/tools/make_nsp.sh build/gow2-nx-rel`, **pelo Git Bash** (pelo bash do devkitPro ele para em `cygpath: can't convert empty path`). Leva uns 30 minutos.
5. Para instalar com o sysmodule antigo, `uninstall 01004757C0D20000` antes do `install`, senão a versão anterior fica órfã no SD ([12-agente](../../guia/12-agente.md)). Depois, apague o `exefs/main` de teste.

## Armadilha: zip com senha

O `unzip` do Git Bash não abre zip com AES e lê `[ ]` no nome como curinga. O `tar.exe` do Windows abre: `C:/Windows/System32/tar.exe -xf "<zip>" --passphrase "<senha>"`.
