# ps2-iso-switch-port

Ports de jogos de PS2 recompilados estaticamente para rodar nativos no Nintendo Switch 1 (Atmosphère), como NRO (pelo hbmenu) ou NSP (instalado). Jogos: GH Classic (Guitar Hero II, `upstream/GHClassic`, pronto) e God of War I (`upstream/gow-native-pc` + `upstream/Tobiichi-Port`, começando; ficha em `docs/jogos/god-of-war/`).

## Regras

- **OBRIGATÓRIA, SEM EXCEÇÃO: ler o que já foi feito antes de começar.** Antes de qualquer análise, correção ou build de desempenho (e de defeito), leia **inteiros**:
  - `docs/guia/09-desempenho.md` (técnicas e becos sem saída de todos os portes);
  - o `desempenho.md` (ou equivalente) de **cada** jogo já portado em `docs/jogos/*/`, em especial `god-of-war/desempenho.md` e `god-of-war-2/desempenho.md`;
  - `docs/guia/problemas.md` e `docs/guia/13-referencias.md`.

  Monte a lista do que já foi aplicado, do que foi estudado e ficou de fora (e por quê), e do que foi descartado. Só depois perfile, e use essa lista para decidir. Uma estratégia que outro porte deixou de lado por um motivo que não vale no jogo atual (por exemplo, "não havia núcleo livre") é a primeira candidata. Medir e corrigir do zero o que já está documentado é proibido: no Ghost Rider isso custou um dia inteiro.
- **OBRIGATÓRIA, SEM EXCEÇÃO: instrumentar tudo de uma vez, corrigir tudo de uma vez.** Vale para todo trabalho de desempenho e de defeitos, em qualquer jogo. Nada de microtestes nem de ciclos de uma correção por build.
  1. **Uma volta só coleta tudo.** Antes de rodar no console, ligue tudo o que der para gravar junto: fps, perfil de todas as threads, fotos, som, travamentos e capturas (microcódigo, saltos). A volta cobre o jogo inteiro, não só a fase suspeita. Se um gravador distorce a medida de outro, separe em passagens da mesma volta, nunca deixe um deles de fora.
  2. **Causa vem do perfil da própria cena lenta**, não de suposição a partir de outra. Sem perfil dela, falta instrumentação: complete antes do build.
  3. **Um lote, um build, um teste.** Junte todas as correções conhecidas (deste jogo, dos outros portes e de pesquisa na internet) antes de um build longo.
  4. **Antes de todo build longo, confira:** falta coletar algo? falta aplicar alguma correção conhecida? Se sim, não compile ainda.
- **Documentar enquanto porta.** A cada marco (toolchain, runtime, sondagem no console, SDL3, renderer, empacotamento), atualizar `docs/` na mesma sessão: o que foi feito, comandos exatos, ferramentas e versões, armadilhas e becos sem saída. O repositório é base para portar **vários jogos** e para estudar uma ferramenta de porte automatizada. O que é genérico vai em `docs/guia/`; o que é de um jogo vai em `docs/jogos/<jogo>/` (modelo em `docs/jogos/_modelo.md`), e a matriz em `docs/jogos/README.md` ganha a coluna do jogo. Um achado que se repete em outro jogo sobe para o guia. Ao mexer em `switch/`, manter `docs/guia/10-modulos.md` (genérico ou do jogo) em dia. Docs em português.
- **Não editar `upstream/`.** Os upstreams são submódulos fixos. O que o Switch precisa vai em `switch/`, com estas técnicas, nesta ordem de preferência:
  1. header que sombreia o do upstream em `switch/src/` (vem antes no include path);
  2. header de compatibilidade em `switch/compat/` para o que falta no newlib/libnx;
  3. `switch/compat/prelude.h`, incluído à força em toda a camada de jogo;
  4. só em último caso, patch em `switch/patches/`, aplicado no configure.
- **Uso pessoal.** O código do jogo é gerado do ISO do usuário. Nunca commitar ISOs, código gerado, `.nro`/`.nsp` ou chaves (`.gitignore` cobre). Nada de distribuir builds.
- Identificadores, arquivos e commits em inglês; texto para o usuário e docs em português.

## Layout

| Caminho | O que é |
|---|---|
| `upstream/GHClassic` | submódulo, versão fixa (v0.9.2) |
| `upstream/gow-native-pc` | submódulo (`3ee49ad`): pipeline do PC do God of War, patches do runtime. Roda numa cópia em `build/gow-pc`, nunca no submódulo |
| `upstream/Tobiichi-Port` | submódulo (`471c831`, o commit do `engine/runtime.toml` do gow-native-pc): runtime PS2Recomp estendido e config do God of War |
| `upstream/GoW2-nativo-PS2` | submódulo (`5145dad`): mapa de funções, config e overrides do God of War II |
| `upstream/mcdub3-nx` | submódulo (`60d033e`): Midnight Club 3 de Xbox pelo xboxrecomp, já com camada de Switch |
| `upstream/ZarathosRecomp`, `upstream/ghost-rider-pc` | submódulos (`f427e91`, `d908af8`): mapa de funções e config do Ghost Rider; o segundo é consulta |
| `switch/mc3/` | scripts do Midnight Club 3: traduzir o disco, compilar o NRO e gerar o NSP |
| `switch/gow/`, `switch/gow2/` | os projetos do God of War I e II, separados; o I está estável e só ganha build novo por desempenho medido |
| `switch/ghostrider/` | o projeto do Ghost Rider (em andamento, só no PC por enquanto); ficha em `docs/jogos/ghost-rider/` |
| `switch/cmake/deps.cmake` | bibliotecas do jogo nas versões do upstream; SDL3 da branch `switch-sdl-3.4` do devkitPro |
| `switch/cmake/upstream.cmake` | lê do `CMakeLists.txt` do upstream a lista de fontes e os dados embutidos |
| `switch/src/` | código do Switch e headers que sombreiam os do upstream |
| `switch/compat/` | o que falta no newlib (`execinfo.h`) e o prelúdio |
| `switch/probe/` | NRO de sondagem da fase 0 |
| `switch/rpgmv/` | carregador de jogos RPG Maker MV sobre o nx.js; a parte de cada jogo fica em `build/<jogo>/` |
| `nxagent/` | sysmodule + cliente Python para controlar o console pela rede (`docs/guia/12-agente.md`) |
| `ISOS/` | discos do usuário (ignorado pelo git) |
| `docs/guia/` | roteiro genérico do porte, catálogo dos módulos, base para automação |
| `docs/jogos/` | uma ficha por jogo, modelo e matriz comparativa |

## Build

Veja `docs/guia/01-ambiente.md`. Resumo: devkitPro em `C:\devkitPro`; configure e compile **pelo bash do devkitPro** (`C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/Github/guitar-hero-nsp-port && cmake ..."`), com `-G Ninja` (o `make` do MSYS quebra com o `C:` nos `.d`) e toolchain `/opt/devkitpro/cmake/Switch.cmake`. O CMake do Git Bash e o nativo do Windows não servem.

## Achar respostas

Antes de investigar um problema, procure o sintoma em `docs/guia/problemas.md` (índice de erros, códigos e comportamentos, com a correção e o link para o detalhe). Para uma tarefa, veja o caminho rápido em `docs/guia/receitas.md`. Um `grep -rn "<código ou mensagem>" docs/` costuma achar o resto.

## Console de teste

Switch Mariko com Atmosphère e DBI. FTP do DBI em `192.168.15.8:5000`, usado para enviar NROs para `sdmc:/switch/ghclassic/` e ler logs. NROs rodam pelo hbmenu aberto em *title takeover* (segurar R ao abrir um jogo) para ter a memória cheia. Com o `nxagent` instalado (porta 6200), teste sem ninguém no console: `py nxagent/nxagent.py run -s <nro>`, `shot`, `press`, `get`, `close` (com `MSYS_NO_PATHCONV=1` no Git Bash).
