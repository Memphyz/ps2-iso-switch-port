# Ghost Rider: build

## Versão de PC

A árvore de trabalho é `build/gr-pc`, cópia de `upstream/gow-native-pc`. O que é nosso fica em `switch/ghostrider/games/ghostrider/` e é copiado para lá pelo script.

```sh
# tudo, depois de mudar o mapa de funções ou o recomp.template.toml
sh switch/ghostrider/tools/pc_build.sh recomp,sync,build
# só overrides e patches
sh switch/ghostrider/tools/pc_build.sh
# roda escondido e sem som; log em build/gr-test/<pasta>/run.log
sh switch/ghostrider/tools/pc_run.sh boot 80 GOW_HOST_SHOT=300 GOW_HOST_SHOT_EVERY=300
# junta as fotos numa imagem só
build/mc3-venv/Scripts/python.exe switch/ghostrider/tools/sheet.py build/gr-test/boot build/gr-test/sheet.png
```

O executável sai em `C:\gr-build-clang\ps2xRuntime\ps2EntryRunner.exe`.

| Medida | Valor |
|---|---|
| Arquivos gerados | 11.313 antes de corrigir o mapa |
| Geração do código | 58 s na primeira vez |

**Mudar um header do runtime recompila os 11 mil arquivos** (mais de 10 minutos). Junte as mudanças de header antes de compilar.

### Código nativo da VU1 e do IOP

```sh
# grava os módulos do IOP e as imagens da VU1 vistas no jogo
sh switch/ghostrider/tools/pc_run.sh prof 60 PS2X_IOP_DUMP_MODULES=<...>/build/gr-pc/data/ghostrider/iop_modules GOW_VU1_CAPTURA=<pasta>
sh switch/ghostrider/tools/pc_build.sh native
```

As 29 imagens gravadas até a primeira fase já estavam entre as 90 montadas do executável por `vu1_from_elf.py`.

| Por janela de 5 s, primeira fase no PC | IOP | VU1 |
|---|---|---|
| interpretado | ~450 ms | ~2.800 ms |
| nativo | ~130 ms | ~3.000 ms |

A VU1 não melhora no PC: 99,5% das execuções são nativas, mas o gerador do PC deixa `OPMULA`/`OPMSUB` (produto vetorial) para o interpretador, 2 milhões de vezes por segundo. `GOW_VU1_STATS=1` mostra isso na linha `vu1-generic-upper`. No Switch o `vu1_regions.py` já traduz as duas.

## Switch

```sh
PY=build/mc3-venv/Scripts/python.exe; G=build/gr-pc/engine/runtime/tools/vu1/vu1n_gen.py
C=build/gr-pc/data/ghostrider/vu1_capture; H=switch/ghostrider/games/ghostrider/vu1n_heads.txt
$PY -I switch/ghostrider/tools/vu1_regions.py --blocks $G build/gr-vu1n $C --heads $H --parts 16  # 14.963 blocos
$PY -I switch/ghostrider/tools/vu1_regions.py $G build/gr-vu1-regions $C --heads $H \
  --dyn switch/ghostrider/games/ghostrider/vu1_dyn.txt --parts 24                             # 479 regiões
# no bash do devkitPro, na raiz do repositório
cmake -G Ninja -S switch/ghostrider -B build/gr-nx -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
  -DGOW_VU1N_DIR=$PWD/build/gr-vu1n -DGOW_VU1N_REGION_DIR=$PWD/build/gr-vu1-regions
ninja -C build/gr-nx gow
```

`vu1_dyn.txt` são os destinos de `JR`/`JALR` vistos no jogo: do log `[vu1-dyn]` do build de PC (`tools/pc_vu1n_gen.py`) e, melhor, do console. Para gravar no console, no `env.txt`:

```
GOW_VU1N_INLINE_CHAIN=0
GOW_VU1_EDGES=sdmc:/switch/ghostrider/vu1_edges.txt
GOW_VU1_CAPTURA=sdmc:/switch/ghostrider/vu1cap
GOW_VU1_CAPTURE_MISSES=1
```

Depois da volta, junte as linhas sem repetir em `vu1_dyn.txt`, as imagens `miss_*.bin` em `vu1_capture` e as entradas de `vu1n_heads_seen.txt` em `vu1n_heads.txt`.

Ao editar `ghostrider_overrides.cpp`, rode `pc_build.sh sync` antes do `ninja`: o Switch compila a cópia que está no runtime.

Patch novo no **recompilador** pede `pc_build.sh recomp,sync`: sem a etapa `recomp` o código gerado continua o antigo.

O configure aplica `switch/ghostrider/patches` na árvore do PC. Não o rode durante um build do PC, e espere o próximo build do PC recompilar tudo.

### Build final com PGO

```sh
# 1. instrumentado (build/gr-nx-pgo: mesmo configure, mais -DGOW_PGO=generate) e treino, ~7 min por fase
ninja -j6 -C build/gr-nx-pgo gow
sh switch/ghostrider/tools/pgo_train.sh 200 1_1 1B_1 2_4 1_Boss 4_5 5B_2_A 5_Boss 2_9 1_7 4_Boss 5_2
# 2. final (build/gr-nx-rel: -DGOW_PGO=use -DGOW_FRAME_POINTER=OFF), ~47 min
ninja -j6 -C build/gr-nx-rel gow
```

Depois de mexer no runtime, refaça os patches antes do `ninja`, ou o configure recusa a árvore.

## Mapa de funções

O `funcmap.csv` veio do ZarathosRecomp e precisou de conserto ([boot.md](boot.md#6-thread-encerrada-sem-aviso-switch-cortado-no-mapa)):

```sh
build/mc3-venv/Scripts/python.exe -I switch/ghostrider/tools/fix_funcmap.py <SLUS_213.06> switch/ghostrider/games/ghostrider/funcmap.csv          # lista
build/mc3-venv/Scripts/python.exe -I switch/ghostrider/tools/fix_funcmap.py <SLUS_213.06> switch/ghostrider/games/ghostrider/funcmap.csv --write  # grava
```

## Mexer no runtime

1. Copie os arquivos que vai editar para `build/gr-pc/data/<pasta>`, com o caminho de dentro do runtime.
2. Edite em `build/gr-pc/engine/runtime` e teste.
3. Grave o patch: `sh switch/ghostrider/tools/pc_patch.sh <nome do patch> <pasta>`.

Os patches precisam ficar em LF: com CRLF o `git apply` recusa. O `grep` do MSYS esconde o CR; confira pelos bytes.

## Ferramentas

| Arquivo (`switch/ghostrider/tools/`) | Para quê |
|---|---|
| `eedis.py` | desmonta o executável do EE; `--callers <endereço>` acha quem chama |
| `irx_dis.py` | desmonta um IRX com os imports pelo nome; `--imports lib#n`, `--callers`, `--word` |
| `irx_match.py` | acha funções iguais entre dois IRX de versões diferentes |
| `irx_imports.py`, `irx_exports.py` | listam imports e exports |
| `fix_funcmap.py` | conserta o mapa de funções |
| `vu1_from_elf.py` | monta as 90 imagens de microcódigo da VU1 a partir do executável, sem jogar para capturar |
| `vu1_programs.py` | extrai do executável todos os programas da VU0 e da VU1; `--check <capturas>` confere com os vistos no console |
| `vudis.py` | desmonta um programa da VU |
| `zone_tour.sh <saída> <segundos> <fases...>` | abre cada fase no console e guarda fps, fotos e log; `TOUR_PROFILE="2 3"` copia essas janelas (20 s cada) do perfil de todas as threads, `TOUR_ENV=<arquivo>` acrescenta variáveis |
| `pgo_train.sh <segundos> <fases...>` | instala o build instrumentado e treina o perfil em todas as fases |
| `pc_build.sh`, `pc_run.sh`, `pc_patch.sh`, `sheet.py` | compilar, rodar, gravar patch e juntar fotos |

Os que usam `capstone` ou `Pillow` rodam com `build/mc3-venv/Scripts/python.exe`. O `python` do Git Bash é o atalho da loja e não serve.
