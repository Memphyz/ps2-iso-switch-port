# ps2-iso-switch-port

Port do [GH Classic](https://github.com/noahbaxter/GHClassic) (recompilação estática do Guitar Hero II de PS2) para rodar nativo no Nintendo Switch 1 com Atmosphère, como NRO (pelo hbmenu) ou NSP (instalado).

O GH Classic fica intacto, como submódulo numa versão fixa (`4432149`, v0.9.2). Este repo guarda só o que é do Switch:

- backend gráfico em deko3d no lugar do Vulkan (`src/host/scene_renderer.cpp` e `vulkan_frontend.cpp` no upstream);
- ajustes de plataforma: SDL3 do devkitPro, raylib reduzido, caminhos no SD, `#ifdef`s;
- empacotamento: NRO e NSP (hacBrewPack), à escolha.

## Uso pessoal

O código do jogo é gerado a partir do **seu** ISO. O NRO ou NSP resultante contém esse código e não pode ser distribuído. ISOs, builds, pacotes e chaves estão no `.gitignore`. Coloque os discos em `ISOS/`.

## Fases

| Fase | Objetivo | Estado |
|---|---|---|
| 0 | Toolchain (devkitPro, Python, recompilador), gerar o C++ do jogo a partir do ISO, compilar o runtime para aarch64/libnx e rodar sem gráfico, medindo o tempo de frame | feito |
| 1 | Entrada e áudio: SDL3 (branch `switch-sdl-3.4`) ou libnx direto; Joy-Con e Pro Controller | feito |
| 2 | Renderer em deko3d a partir do `Frame` de `src/render/` | feito; otimizando travadinhas |
| 3 | NSP: elf2nso, npdmtool, nacptool e hacBrewPack | feito |

## Montar o ambiente (passo a passo)

Tudo no Windows 10 ou 11. Do zero até o primeiro NRO leva cerca de 1 a 2 horas, a maior parte em downloads e compilação. Os detalhes e o porquê de cada passo estão em [`docs/guia/01-ambiente.md`](docs/guia/01-ambiente.md).

### O que você precisa

| Item | Para quê |
|---|---|
| Windows 10/11, x64 | todo o build roda nele |
| ~20 GB livres (mais ~18 GB para os três NSPs completos) | código gerado, build, pacotes |
| Internet na primeira vez | o build baixa as dependências (SDL3, sse2neon, libs de áudio) e o recompilador |
| Git for Windows | clonar com os submódulos |
| Python 3.11 ou mais novo | gerar o código do jogo a partir do disco |
| devkitPro (Switch Development) | compilador, libnx, deko3d e ferramentas do Switch |
| ISO do Guitar Hero II de PS2 | USA (SLUS-21447) ou Europa (SLES-54442); GH1 e Rocks the 80s são opcionais |
| Switch com Atmosphère e DBI | para rodar; o NSP também pede sigpatches e o `prod.keys` do console |

### 1. Git e o repositório

```powershell
winget install --id Git.Git
git clone --recursive https://github.com/Memphyz/ps2-iso-switch-port.git
cd ps2-iso-switch-port
```

O `--recursive` traz o GH Classic e os submódulos dele (PS2Recomp, libchdr). Se já clonou sem ele: `git submodule update --init --recursive`.

### 2. Python

```powershell
winget install --id Python.Python.3.12 --scope user
```

O build procura o Python sozinho, em `C:\Users\<você>\AppData\Local\Programs\Python\` ou em `C:\Program Files\`. Se estiver em outro lugar, passe `-DPython3_EXECUTABLE=C:/caminho/python.exe` no passo 6.

### 3. devkitPro

1. Baixe o `devkitProUpdater-<versão>.exe` em https://github.com/devkitPro/installer/releases.
2. Rode com a interface (não use `/S`, porque o modo silencioso não instala nada) e marque **Switch Development**. Mantenha a pasta `C:\devkitPro`.
3. Abra o shell do devkitPro: **`C:\devkitPro\msys2\msys2.exe`** ou, de qualquer terminal, `C:\devkitPro\msys2\usr\bin\bash.exe -l`. Todos os comandos `ninja`, `cmake` e `sh` abaixo rodam nele. O `cmake` do Git Bash não serve.
4. Instale o que falta, dentro desse shell:

```sh
pacman -S --needed ninja switch-mesa switch-libdrm_nouveau switch-glad
```

### 4. Os discos

Ponha as ISOs em `ISOS/`, cada uma numa pasta com o nome dela (nomes do Redump):

```
ISOS/Guitar Hero II (USA)/Guitar Hero II (USA).iso
ISOS/Guitar Hero (USA)/Guitar Hero (USA).iso                                              (opcional)
ISOS/Guitar Hero Encore - Rocks the 80s (USA)/Guitar Hero Encore - Rocks the 80s (USA).iso  (opcional)
```

Nada dentro de `ISOS/` vai para o git.

### 5. Gerar o código do jogo

Num terminal comum do Windows (PowerShell ou cmd), **fora** do shell do devkitPro:

```powershell
python switch/tools/generate.py "ISOS/Guitar Hero II (USA)/Guitar Hero II (USA).iso"
```

Na primeira vez, o script baixa o compilador do recompilador (llvm-mingw) e monta um ambiente Python em `upstream/GHClassic/build/`. Depois recompila o executável do disco em cerca de 12 mil arquivos C++. Isso só se repete se você trocar de disco ou de versão do upstream.

### 6. Configurar e compilar o NRO

No shell do devkitPro, na pasta do repositório (`cd /c/caminho/ps2-iso-switch-port`):

```sh
cmake -S . -B build/nx -G Ninja -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release
ninja -C build/nx ghclassic_nro
```

A primeira compilação leva uns 30 a 60 minutos. O resultado é `build/nx/ghclassic.nro`.

### 7. Rodar no console (NRO)

1. Copie `ghclassic.nro` para `sd:/switch/ghclassic/` e as ISOs para `sd:/switch/ghclassic/PUT_DISC_HERE/`. Pode ser pelo cartão ou pelo FTP do DBI.
2. Abra um jogo qualquer **segurando R**: abre o hbmenu com a memória toda (*title takeover*).
3. Escolha GH Classic.

### 8. NSP (opcional)

1. **Chaves:** rode o Lockpick_RCM no console. Ele grava `sd:/switch/prod.keys`; copie para `C:\Users\<você>\.switch\prod.keys`. Esse arquivo é seu, nunca vai para o git e nunca deve ser compartilhado.
2. **Ferramentas e pacotes**, no shell do devkitPro:

```sh
sh switch/tools/get_hacbrewpack.sh            # uma vez: compila o hacBrewPack em tools/
sh switch/tools/get_icons.sh                  # opcional, uma vez: capas dos jogos como ícones
ninja -C build/nx ghclassic_nsp               # NSP leve: discos no SD
ninja -j1 -C build/nx ghclassic_nsp_complete  # um NSP por jogo, com o disco dentro
# os NSPs ficam em build/nsp/
```

3. **No console:** instale pelo DBI. Arquivos acima de 4 GB precisam do MTP do DBI ou de um cartão em exFAT. O console precisa de sigpatches atualizados para o firmware; o aviso de "fake signature" é normal.

Algo deu errado? As armadilhas conhecidas estão em [`docs/guia/01-ambiente.md`](docs/guia/01-ambiente.md) e [`docs/guia/08-nsp.md`](docs/guia/08-nsp.md).

## Escolha o formato

O mesmo build sai de três jeitos. Escolha um ou gere todos:

| | NRO (ferramenta) | NSP leve | NSP completo (um por jogo) |
|---|---|---|---|
| Alvo | `ghclassic_nro` | `ghclassic_nsp` | `ghclassic_nsp_complete` (ou `_gh2`, `_gh1`, `_gh80s`) |
| Arquivo | `build/nx/ghclassic.nro` | `build/nsp/GHClassic.nsp` | `build/nsp/GHClassic-GH2.nsp`, `-GH1`, `-GH80s` |
| Tamanho | ~100 MB | ~45 MB | 4,4 a 6,6 GB |
| Como abre | pelo hbmenu em *title takeover* (segure R ao abrir um jogo) | ícone próprio na tela inicial | ícone próprio, já no tema do jogo |
| Discos | `sd:/switch/ghclassic/PUT_DISC_HERE/` | `sd:/switch/ghclassic/PUT_DISC_HERE/` | dentro do NSP |
| Saves e `settings.ini` | `sd:/switch/ghclassic/` | `sd:/switch/ghclassic/` | `sd:/switch/ghclassic-<jogo>/` |
| Precisa de | nada além do build | `prod.keys`, hacBrewPack, sigpatches | o mesmo, mais as ISOs em `ISOS/` |
| Bom para | testar builds novos rápido | jogar, com os discos no SD | jogar, sem nada solto no SD |

Os comandos de cada um estão nos passos 6 a 8 acima. Os NSPs saem todos em **`build/nsp/`**.

## Base para outros jogos

Este repositório também é uma base para portar outros projetos de recompilação estática para o Switch. A documentação separa o método genérico do que foi de cada jogo:

- [`docs/guia/`](docs/guia): o roteiro genérico. Cobre ambiente, build sem editar o upstream, runtime, renderer em deko3d, desempenho e NSP, mais o catálogo dos módulos reaproveitáveis e a base de estudo para uma ferramenta automatizada.
- [`docs/jogos/`](docs/jogos): uma ficha por jogo portado, o modelo para o próximo e uma matriz comparativa.

Comece por [`docs/README.md`](docs/README.md).

## Licença e contribuição

[GPL-3.0](LICENSE), a mesma licença do [GH Classic](https://github.com/noahbaxter/GHClassic) e do PS2Recomp, dos quais este port deriva. Você pode estudar, modificar e redistribuir o código. Quem publicar uma versão modificada tem que publicar também o código-fonte, sob a GPL-3.0.

Melhorias são bem-vindas aqui, por pull request. Prefira contribuir com este repositório a manter um fork separado. Veja o [CONTRIBUTING.md](CONTRIBUTING.md) para as regras do projeto e o que nunca entra no repositório.

A licença vale para o código deste repositório. O jogo, os discos e a arte pertencem aos seus donos e não fazem parte do projeto.
