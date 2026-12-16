# Midnight Club 3: build

## 1. Ambiente (uma vez)

```sh
# bash do devkitPro
pacman -S --needed switch-sdl2 switch-ffmpeg switch-mesa
# Windows, na raiz do repositório
git submodule update --init upstream/mcdub3-nx
py -m venv build/mc3-venv
build/mc3-venv/Scripts/python -m pip install capstone pillow
```

Testado com capstone 5.0.7, Python 3.12, GCC 16.1.0, SDL2 2.28.5 e FFmpeg 7.1. O upstream usa Docker ou o CLANG64 do MSYS2; aqui nenhum dos dois é preciso.

## 2. Gerar o código do jogo

```sh
py switch/mc3/tools/lift.py "ISOS/<Remix de Xbox>.iso"   # ou a pasta já extraída
```

Extrai o disco em `build/mc3/game`, confere a edição e gera o C em `build/mc3/gen`. O autor estima 10 a 20 minutos. Um disco de PS2 é recusado com a explicação.

O upstream traduz o disco europeu. O americano difere em **um salto** (`0x001525FC`, `ja` contra `jae`), e o tradutor para se encontra o outro. O `lift.py` troca esse byte na cópia que traduz; o jogo escolhe a condição certa no boot, pelo hash do disco.

## 3. NRO

```sh
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/Github/guitar-hero-nsp-port && bash switch/mc3/tools/build.sh"
```

Saída: `build/mc3-nx/mcdub3remix.nro`. `JOBS` limita os jobs (padrão 6). Ícone opcional em `build/mc3/icon.jpg` (JPEG 256x256).

No console: o NRO em `sdmc:/switch/mcdub3remix-nx/` e o conteúdo de `build/mc3/game` em `sdmc:/switch/mcdub3remix-nx/game/`. Configurações em `mcdub3remix_env.txt` e log em `mcdub3remix_log.txt`, na mesma pasta.

## 4. NSP

```sh
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/Github/guitar-hero-nsp-port && sh switch/mc3/tools/make_nsp.sh"
MSYS_NO_PATHCONV=1 py nxagent/nxagent.py install build/nsp/MidnightClub3.nsp
```

- **O que vai dentro:** só o programa (35 MB). O disco, o save e as configurações ficam em `sdmc:/switch/mcdub3remix-nx`, os mesmos do NRO. Apagar essa pasta quebra o NSP.
- **Ícone:** `build/mc3/icon.jpg`, recorte da capa do Remix de Xbox no `libretro-thumbnails`.
- **Process handle:** o runtime tenta espelhar a RAM do Xbox com `svcMapProcessMemory`, que usa o handle que só o hbloader entrega. `src/nx_nsp.c` o pede ao Atmosphère (`svcGetInfo` 65001). No NRO esse espelho já é recusado (`0xD401`) e o jogo roda sem ele, então o arquivo pode ser dispensável; não foi testado sem.
- **Save:** `game-usa/UDATA/54540079/<pasta>/<perfil>.mc3Remix`, e não a pasta `save/`, que guarda as outras partições. Trocar uma opção não grava na hora.
- **Crash:** o tratador do upstream chama `svcExitProcess`, então não há relatório em `/atmosphere/crash_reports`. Procure `[CRASH]` no `mcdub3remix_log.txt`.

## O que foi validado sem o disco (2026-12-16)

- `lift.py` de ponta a ponta com um XBE sintético, incluindo a troca do salto.
- O NRO completo do runtime, com as funções do jogo vazias: 77 etapas, sem erro.
- Testes do tradutor, sem `tools/fusion` (pede numpy): 602 passam e 11 falham, as mesmas 11 de `ci/known-test-failures.txt`.

**Armadilha dos testes:** eles chamam um compilador de PC. Com o GCC do MSYS2 fora do shell dele, 59 falham por `cannot open '/home/.../Temp/...s'`. Ponha um clang nativo (llvm-mingw) antes no `PATH`.

## Com o disco (2026-12-16)

Disco USA: tradução em menos de 6 min e compilação em 4 min com `JOBS=10`. O `build.sh` soma as fontes de `switch/mc3/src/` ao alvo do upstream por `CMAKE_PROJECT_mcdub3_INCLUDE` (`switch/mc3/cmake/extra.cmake`), sem editar o submódulo.

```sh
py nxagent/nxagent.py run -p /switch/mcdub3remix-nx/mcdub3remix-dev.nro build/mc3-nx/mcdub3remix.nro
```
