# The Coffin of Andy and Leyley (Windows, RPG Maker MV)

Não é recompilação: o jogo é JavaScript. O porte é um carregador (`switch/rpgmv/`) que faz o papel do NW.js sobre o [nx.js](https://github.com/TooTallNate/nx.js) (V8 com JIT, WebGL2, Web Audio). Os arquivos do jogo entram sem alteração.

**Uso pessoal.** A Kit9 Studio autorizou este porte ao dono da cópia, só para uso pessoal, e proibiu a distribuição. O NSP, os arquivos do jogo e a parte específica dele ficam em `build/`, fora do git.

## Ficha

| Campo | Valor |
|---|---|
| Versão | 3.0.13 (Steam) |
| Motor | RPG Maker MV 1.6.1, PixiJS 4.5.4, 1280x720 |
| Runtime | nx.js 1.0.0-beta.8 |
| Dependências do sistema | `fs`, `path`, `zlib`, `crypto` (SHA-256), módulo da Steam |
| Arquivos | próprios do jogo, abertos pelo carregador dele |
| Idioma | português da Equipe Locstart, que vem com o jogo (`www/languages/portugues`) |
| Title ID | `0100C0FF1A4D0000` |

## Estado

| Etapa | Estado |
|---|---|
| Menus, mapa, diálogo, português | testados no console |
| Salvar, carregar, recuperar save interrompido | testados |
| Música e efeitos | o jogo decodifica e toca (conferido pelo log, não de ouvido) |
| Desempenho | 59 a 60 fps no mapa e nos menus; 210 a 320 ms de parada em trocas de cena |
| NSP | 542 MB, instalado; 7 min de jogo automático sem queda, memória entre 0,8 e 1,3 GB de 3,2 GB |
| HOME e voltar | testado: som e clocks voltam (os clocks em até ~10 s) |
| **Falta testar** | sessão longa (30 min), modo sono, dock, capítulos 2 em diante |

## Build

```
cd switch/rpgmv && npm install
node tools/build.mjs coffin --embed
cd ../../build/coffin/app
node ../../../switch/rpgmv/node_modules/@nx.js/nsp/dist/main.js --fat
py nxagent/nxagent.py --usb install build/coffin/app/coffin.nsp   # da raiz
```

`build/coffin/` precisa de `game.json`, `game.js` e `icon.jpg` (formato no topo de `tools/build.mjs`). Sem `--embed`, o jogo é lido de `sdmc:/switch/coffin/game`, para testar com NRO. As chaves vêm de `~/.switch/prod.keys`.

No console, `sdmc:/switch/coffin/` guarda os saves (`CoffinAndyLeyley/`) e o `log.txt`. O arquivo `diag.on` grava no log, a cada 5 s, fps, memória e som. Com `probe.on` junto, grava também o custo de cada quadro lento, o que pesa bastante. Apague os dois para jogar.

Controles: A confirma, B cancela, X ou + abre o menu, Y corre.

## O que foi preciso

| Sintoma | Causa | Correção |
|---|---|---|
| 30 fps depois de algumas trocas de cena, GPU de 2 para 16 ms | o shader do Pixi escolhe entre 16 texturas numa cadeia de `if`, e as texturas sobem na cadeia a cada cena | `SPRITE_MAX_TEXTURES = 1` (`tune.js`): 3 ms |
| quadros perdidos com tempo sobrando | a espera do vsync cai na 1ª chamada GL; o MV acha que desenhou devagar e pula o seguinte | `Graphics._maxSkip = 0` |
| 320 ms ao abrir um menu | `Bitmap.blur` soma 18 cópias da tela | meia resolução e volta, 2 cópias |
| nenhum som, nenhum erro | três causas: leitura de `Response.body` não terminava; o decodificador WASM carrega depois e grava `decodeStream` por cima do nosso; os dados chegam como `ArrayBuffer` | `localResponse`, objeto congelado e `new Uint8Array(data)` (`browser.js`) |
| `young object promotion failed` | área jovem do V8 em 64 MB; a arena varia de 512 a 1024 MB entre aberturas | 16 MB (`nxjs.ini`) |
| queda ao abrir | `--trace-gc` escreve no `stdout` e cai | não usar; medir por `Switch.memoryUsage()` |
