# Ghost Rider (Motoqueiro Fantasma, PS2)

Porte do Ghost Rider de PS2 (NTSC-U, SLUS-21306 v1.01, 2007) para o Switch, com o mesmo método do [God of War II](../god-of-war-2/README.md): recompilação estática, primeiro no PC, depois `switch/ghostrider`. Começado em 2026-12-16. Comandos em [build.md](build.md), defeitos encontrados no primeiro boot em [boot.md](boot.md), no console em [switch.md](switch.md).

## Ficha

| Campo | Valor |
|---|---|
| Upstream do runtime | `upstream/gow-native-pc` + `upstream/Tobiichi-Port`, os mesmos do God of War, numa cópia em `build/gr-pc` |
| Upstream do jogo | `upstream/ZarathosRecomp` (`f427e91`, GPL-3.0): mapa de funções, stubs e `[mmio]` deste executável |
| Consulta | `upstream/ghost-rider-pc` (`d908af8`, MIT): porte de PC jogável na primeira fase, com motor fechado. Aproveitáveis: a lista de entradas extras e a receita dos microprogramas da VU1 |
| Console original | PS2 |
| Recompilador | PS2Recomp |
| Motor do jogo | RenderWare 3.7; RenderWare Audio (`RWA.IRX`) e o sistema de arquivos dele (`RTFSSIOP.IRX`); vídeos em Bink, decodificados no EE |
| Como desenha | emulação do GS (OpenGL) e da VU1 |
| Executável | `SLUS_213.06`, SHA-1 `727134733512c3c03c7a3f87a7094082330a90c5`, entrada `0x25B718`, `gp` `0x5B7E70`, `.text` `0x100000`–`0x3A27E4`, fim dos dados `0x604F64` |
| Disco | `ISOS/Ghost Rider (USA).chd`, uma camada |
| Código do jogo | gerado do disco do usuário, nunca versionado |

## Estado

| Etapa | Estado |
|---|---|
| Build de PC sem editar o upstream | feito (2026-12-16) |
| Boot no PC | feito: checagem do cartão, créditos, título e menu; ver [boot.md](boot.md) |
| Jogo no PC | primeira fase ("Arrival in Hell") com combate, cenas e tutorial; ~55 quadros/s com a VU1 interpretada |
| Controle | funciona |
| Som | sem estalos na gravação, depois das rampas de volume do SPU2; ver [switch.md](switch.md#o-som-estourado) |
| Save | feito: formata, grava e carrega depois de fechar ([switch.md](switch.md#save)) |
| Vídeos | feitos: abertura, cenas, menu e demonstração ([switch.md](switch.md#os-filmes-não-tocavam)) |
| Fases de moto e chefes | abrem e rodam; ver os números em [switch.md](switch.md#três-limites-diferentes-2026-12-17) |
| Projeto do Switch | compilado e rodando: 30 quadros/s parado na primeira fase, ~24 em luta; ver [switch.md](switch.md) |
| NSP | instalado com a primeira versão; a atual roda por `exefs`. PGO e NSP novo faltam |

## Equivalências com o God of War II

| O quê | GoW II | Ghost Rider |
|---|---|---|
| `MC2_D.IRX` (cartão) | texto `0x3400` | texto `0x3420`: as mesmas funções, `0x20` adiante |
| `LIBSD.IRX` | texto `0x4BB0` | igual, com as funções 27 e 29 a mais em uso (interrupção do SPU2) |
| Função do quadro | `0x186D38` | `0x244788`, chamada pelo laço principal `0x246408` |
| Fim da memória (`EndOfHeap`) | pilhas de interrupção movidas | override em `0x399FC0` devolve `0x1FC0000` |

## Diagnóstico próprio do jogo

Variáveis de ambiente da versão de PC, em `switch/ghostrider/games/ghostrider/ghostrider_overrides.cpp` e nos patches:

| Variável | O que faz |
|---|---|
| `GR_THREAD_WATCH=<s>` | estado de cada thread do EE a cada `<s>` segundos. `status=5` é thread encerrada: quase sempre função ausente no mapa |
| `GR_PEEK=<hex>,<hex>` | palavras da memória do EE junto com o estado das threads |
| `GR_CALL_PROFILE=<s>` | funções mais chamadas |
| `GR_PAD_SCRIPT` | controle roteirizado, `T:botão` ou `T1-T2/P:botão` |
| `GR_RAM_DUMP=<s>,<s>` | os 32 MB do EE em `gr_ram_<s>.bin`; comparar dois instantes mostra que relógio parou |
| `GR_IOP_DUMP=<s>` | threads e semáforos do IOP no log e a RAM dele em `gr_iop.bin` |
| `PS2X_TRACE_SIFCMD=1` | comandos SIF nos dois sentidos |
| `PS2X_TRACE_PATH3=<n>` | as `<n>` primeiras trocas de máscara do PATH3 |
| `PS2X_IOP_TRACE=<n>` | as `<n>` primeiras chamadas de import do IOP (é uma contagem, não liga/desliga) |
