# Receitas: o caminho rápido para cada tarefa

Os comandos prontos, com o link para o porquê. Rode `cmake` e `ninja` pelo bash do devkitPro:

```sh
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/Github/guitar-hero-nsp-port && <comando>"
```

`python`/`py` e o cliente do agente rodam fora dele. No Git Bash, use `MSYS_NO_PATHCONV=1`.

Para um erro ou comportamento estranho, veja [problemas.md](problemas.md).

| Quero... | Vá para |
|---|---|
| montar o ambiente do zero | [Ambiente](#ambiente) |
| gerar o código do jogo, compilar o NRO | [Build](#build) |
| montar o NSP | [NSP](#nsp) |
| rodar, testar, ver a tela, ler o log no console | [Console](#console) |
| entender um crash ou um travamento | [Diagnóstico](#diagnóstico) |
| medir ou perfilar | [Desempenho](#desempenho) |
| interceptar uma função sem editar o upstream | [Mexer no upstream sem editá-lo](#mexer-no-upstream-sem-editá-lo) |
| testar um shader | [Shaders](#shaders) |
| começar um jogo novo | [Jogo novo](#jogo-novo) |

## Ambiente

```sh
winget install --id Git.Git
winget install --id Python.Python.3.12 --scope user
git clone --recursive https://github.com/Memphyz/ps2-iso-switch-port.git   # sem --recursive: git submodule update --init --recursive
# devkitProUpdater (github.com/devkitPro/installer/releases), COM interface, marcando Switch Development, em C:\devkitPro
# no bash do devkitPro:
pacman -S --needed ninja switch-mesa switch-libdrm_nouveau switch-glad
```

O passo a passo e as armadilhas estão em [01-ambiente.md](01-ambiente.md) e no [README](../../README.md#montar-o-ambiente-passo-a-passo).

## Build

```sh
# fora do MSYS: código do jogo a partir do disco (GH Classic)
python switch/tools/generate.py "ISOS/Guitar Hero II (USA)/Guitar Hero II (USA).iso"

# no bash do devkitPro
cmake -S . -B build/nx -G Ninja -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release
ninja -C build/nx ghclassic_nro          # -k 0 mostra todos os erros de uma vez
```

| Opção do configure | Para quê | Onde |
|---|---|---|
| `-DPython3_EXECUTABLE=C:/.../python.exe` | Python fora do lugar padrão | [01](01-ambiente.md#armadilhas-de-cmake-e-geradores) |
| `-DGHC_DEKO3D_DEBUG=ON` | deko3d checado, que valida cada chamada (lento) | [07](07-renderer.md#armadilhas) |
| `-DGHC_EE_BATCH_CYCLES=1` | desliga a contabilidade de ciclos em lotes, para isolar um bug | [09](09-desempenho.md#contabilidade-do-ee-em-lotes) |
| `-DGHC_PROD_KEYS=<arquivo>` | chaves fora de `%USERPROFILE%\.switch\prod.keys` | [08](08-nsp.md#chaves-e-assinatura) |

Os alvos são `ghc_probe_nro`, `ghclassic_nro`, `ghclassic_nsp`, `ghclassic_nsp_gh2`/`_gh1`/`_gh80s` e `ghclassic_nsp_complete`. O que cada um gera está em [gh-classic/build.md](../jogos/gh-classic/build.md#alvos). As etapas internas da geração estão em [05-codigo-gerado.md](05-codigo-gerado.md) e em [gh-classic/build.md](../jogos/gh-classic/build.md#gerar-o-c-do-jogo).

## NSP

```sh
# 1a vez: Lockpick_RCM no console -> sd:/switch/prod.keys -> %USERPROFILE%\.switch\prod.keys
sh switch/tools/get_hacbrewpack.sh
sh switch/tools/get_icons.sh
ninja -C build/nx ghclassic_nsp               # leve: disco no SD
ninja -j1 -C build/nx ghclassic_nsp_complete  # um NSP por jogo, com o disco dentro (-j1: temporários grandes)
py nxagent/nxagent.py install build/nsp/<arquivo>.nsp   # ou DBI por MTP
```

As partes (`elf2nso`, `npdmtool`, `nacptool`) e o NPDM estão em [08-nsp.md](08-nsp.md#partes-switchtoolsmake_nspsh). Os IDs e as edições do GH estão em [gh-classic/nsp.md](../jogos/gh-classic/nsp.md#pacotes).

## Console

Com o agente instalado ([12-agente.md](12-agente.md)), ninguém precisa mexer no console:

```sh
py nxagent/nxagent.py info                                     # está no ar?
py nxagent/nxagent.py run -s --seconds 60 build/nx/ghclassic.nro  # title takeover + NRO + stdout
py nxagent/nxagent.py shot tela.jpg                            # tela
py nxagent/nxagent.py press A                                  # botões: press R+A, hold R, stick L x y
py nxagent/nxagent.py get /switch/ghclassic/ghclassic.log -    # log; tail para acompanhar
py nxagent/nxagent.py put arquivo /switch/ghclassic/           # mandar arquivo
py nxagent/nxagent.py close                                    # fechar o jogo
py nxagent/nxagent.py install x.nsp; py nxagent/nxagent.py launch; py nxagent/nxagent.py uninstall <id>
```

Todos os comandos estão em [12-agente.md](12-agente.md#comandos). Sem o agente, alguém precisa estar no console:

```sh
# DBI -> Run FTP server
curl --ftp-create-dirs -T build/nx/ghclassic.nro ftp://<ip>:5000/switch/ghclassic/ghclassic.nro
curl ftp://<ip>:5000/switch/ghclassic/ghclassic.log
# NRO pela rede: hbmenu aberto por title takeover (segurar R num jogo), Y, e no PC:
nxlink -s build/nx/ghclassic.nro
```

O FTP, o nxlink e a instalação pelo DBI estão em [04-console.md](04-console.md).

## Diagnóstico

```sh
py nxagent/nxagent.py ls /atmosphere/crash_reports            # <tick>_<programid>.log: PC, LR, pilha
py nxagent/nxagent.py get /atmosphere/crash_reports/<arq>.log -
py nxagent/nxagent.py get /atmosphere/erpt_reports/<uuid> e.bin && strings -n 4 e.bin   # código de erro sem crash
date -d @<tick>                                                # quando foi
aarch64-none-elf-addr2line -f -C -e build/nx/ghclassic.elf 0x<offset>   # PC -> função (offset relativo ao início do NRO)
aarch64-none-elf-objdump -d <objeto>.o | less                  # conferir código gerado (ex.: sxtw antes de str q31)
```

- Tabela de onde o console registra cada tipo de erro: [04-console.md](04-console.md#onde-o-console-registra-erros).
- Ferramentas do runtime: o handler de `terminate`, o retrato do agendador e os contadores. Estão em [06-runtime.md](06-runtime.md#ferramentas-de-diagnóstico-que-valem-para-qualquer-porte).
- Capturas de tela pelo próprio jogo: crie `shots.on` na pasta de dados ([gh-classic/renderer.md](../jogos/gh-classic/renderer.md#estado-2026-12-09)).

## Desempenho

```sh
touch profile.on && py nxagent/nxagent.py put profile.on /switch/ghclassic/   # liga; grava profile/<thread>NNN.txt
py nxagent/nxagent.py ls /switch/ghclassic/profile
py nxagent/nxagent.py get /switch/ghclassic/profile/<arquivo>.txt prof/<arquivo>.txt
sh switch/tools/profile_report.sh build/nx/ghclassic.elf prof/*.txt   # com devkitA64/bin no PATH
py nxagent/nxagent.py rm /switch/ghclassic/profile.on              # desligue depois
```

- O que as linhas `[pace]`, `[hitch]`, `[diag]` e `[nx] render scale` querem dizer: [09-desempenho.md](09-desempenho.md#instrumentação-uma-rodada-só).
- Profiler: [09-desempenho.md](09-desempenho.md#profiler-por-amostragem).

Comparar duas builds com números (uma música em autoplay, [09](09-desempenho.md#banco-de-testes-com-cenário)):

```sh
cmake -S . -B build/nx -DGHC_BENCH=ON && ninja -C build/nx ghclassic_nro   # pelo bash do devkitPro
cp build/nx/ghclassic.elf build/bench/a.elf
py switch/bench/bench.py a --elf build/bench/a.elf             # boot, carregamento, fps, travadas, pontuação
py switch/bench/bench.py a --elf build/bench/a.elf --profile   # o mesmo, com o profiler
py switch/bench/bench.py --cleanup                             # tira a substituição; o título volta ao normal
cmake -S . -B build/nx -DGHC_BENCH=OFF                         # antes de gerar NSP para jogar
```
- Clocks: [09-desempenho.md](09-desempenho.md#clocks-reaplicados).

## Mexer no upstream sem editá-lo

Na ordem de preferência:
1. header sombra em `switch/src/`;
2. header de compatibilidade em `switch/compat/`;
3. `switch/compat/prelude.h`;
4. `-Wl,--wrap=<símbolo>` com `__wrap_<símbolo>` em `switch/src/`;
5. patch.

```sh
aarch64-none-elf-nm build/nx/<objeto>.o | grep <nome>      # nome mangled para o --wrap; precisa ser U no chamador
aarch64-none-elf-nm -u libruntime.a | awk '{print $2}' | sort -u   # funções de biblioteca que faltam
```

Os detalhes estão em [02-build.md](02-build.md) e no catálogo de wraps e módulos em [10-modulos.md](10-modulos.md#os---wrap-do-link).

## Shaders

```sh
sed -E 's/layout\(push_constant\) uniform/layout(std140, binding = 0) uniform/; s/gl_VertexIndex/gl_VertexID/' mesh.vert > /tmp/mesh.vert
uam -s vert -o /tmp/mesh_vert.dksh /tmp/mesh.vert
```

O que o `dksh.cmake` faz automaticamente está em [07-renderer.md](07-renderer.md#shaders).

## Jogo novo

1. Avalie se dá para portar: [00-avaliacao.md](00-avaliacao.md#como-medir-rápido) traz os `grep` que medem SDL, Vulkan, `#ifdef`s e threads.
2. Copie [../jogos/\_modelo.md](../jogos/_modelo.md) para `docs/jogos/<id>/README.md`.
3. Rode a sonda no console ([03-sondagem.md](03-sondagem.md)) e siga o guia de 01 a 09.
4. Confira o que já existe em `switch/` para reaproveitar: [10-modulos.md](10-modulos.md).
5. Veja o que dá para automatizar: [11-automacao.md](11-automacao.md).
