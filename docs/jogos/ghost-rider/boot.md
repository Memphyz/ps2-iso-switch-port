# Ghost Rider: primeiro boot

O que impediu o jogo de ligar na versão de PC, na ordem em que apareceu, e a correção. As correções do runtime ficam em `switch/ghostrider/games/ghostrider/pc-patches/` e valem também para o Switch. O que serve para outros jogos está em [guia/problemas](../../guia/problemas.md).

## 1. O jogo se fecha sozinho: `exit(1)`

O `operator new` do jogo pede a memória inteira e chama `exit` quando não consegue. `EndOfHeap` devolvia o limite da área privada do runtime em vez do fim da memória do jogo. Override em `0x399FC0` devolve `0x1FC0000`.

## 2. Comandos SIF sem resposta

O RenderWare Audio não usa RPC: o EE manda pacotes de 48 bytes com `sceSifSendCmd` (cid 0) e espera a resposta no cid 1. Nosso runtime descartava o que ia do EE para o IOP. `zzzz-gr-sifcmd.patch` entrega o comando ao tratador registrado no IOP.

O driver de som roda de verdade no emulador do IOP, sem reescrita.

## 3. Driver de som parado: o relógio é o SPU2

O laço principal do `RWA.IRX` espera um semáforo sinalizado pela **interrupção de memória do SPU2** (`IRQA`). O endereço alterna entre `0x800` e `0xA00`, dentro dos anéis onde o SPU2 grava a própria saída (`0x0000`–`0x27FF`). Como o chip escreve ali sem parar, a interrupção chega a cada 256 amostras (5,3 ms). É o relógio do driver.

`zzzz-gr-spu2irq.patch` modela a interrupção, o anel de captura e as funções 27 e 29 da `LIBSD`.

## 4. Carregamento 100 vezes mais lento

A thread de leitura do `RTFSSIOP.IRX` consulta a fila de pedidos em um laço sem espera, com prioridade `0x7E`. No PS2 isso só usa tempo livre. Aqui causava dois problemas:

- ocupava um núcleo do PC interpretando o laço (26 milhões de instruções por segundo);
- cada RPC deixa o IOP assentar enquanto houver thread pronta. Como essa sempre está, toda chamada gastava o limite de 4 milhões de ciclos (0,1 s do console).

A consulta (`0x34F0`) virou nativa e dorme 0,1 ms quando a fila está vazia. A CPU do IOP caiu de 4.800 para 330 ms a cada 5 s.

## 5. Imagem parada na caveira: PATH3 mascarado

O RenderWare manda todas as texturas do quadro em uma DMA só, com o PATH3 mascarado. A lista da VIF1 abre uma janela curta (`MSKPATH3 0`, 96 NOPs, `MSKPATH3 1`, `FLUSHA`) antes da geometria que usa cada textura. O GIF só olha a máscara entre pacotes, então cada janela deixa passar **um pacote** (até a etiqueta com EOP).

Faltavam duas coisas, as duas em `zzzz-gr-path3.patch`:

- `GIF_STAT` informar a fila do GIF (campo FQC): o jogo espera o primeiro dado chegar, dentro de uma interrupção;
- soltar um pacote por janela. Soltar tudo na primeira faria uma textura escrever por cima da outra.

## 6. Thread encerrada sem aviso: `switch` cortado no mapa

A tela "Checking memory card" não saía porque a thread da `libmc2` tinha morrido. O mapa de funções tratava o primeiro `case` de cada tabela de saltos como função nova. O recompilador só resolve uma tabela quando os destinos estão na mesma função, então os outros casos caíam em endereço sem função e a thread terminava.

Eram **288 cortes**. Outras 9 funções começavam uma instrução tarde (o compilador põe uma instrução antes do `addiu $sp`), o que só aparece em chamada por ponteiro. `switch/ghostrider/tools/fix_funcmap.py` corrige os dois casos e serve para qualquer mapa de PS2.

**Como reconhecer:** `GR_THREAD_WATCH` mostra a thread com `status=5` e o `pc` no meio de uma função, sem erro no log.

## 7. Lista de desenho interrompida: etiqueta GIF de formato 3

A tela do cartão continuava, agora com `[VU1 reserved lower] instruction=0xfffffff8` no log. Não é instrução do jogo: `0xFFFFFFFn` são códigos internos do interpretador, e o `…F8` quer dizer "etiqueta GIF recusada". O RenderWare termina os pacotes com uma etiqueta de `NLOOP 0` e EOP sobre restos de vértice, e o formato lido dali pode ser 3. O GIF trata 3 como IMAGE e, com `NLOOP 0`, ignora o resto. Nosso `XGKICK` abortava e perdia o resto da lista. Corrigido em `zzzz-gr-xgkick.patch`.

## 8. Créditos que não passam: relógio de milissegundos parado

O relógio do jogo (`0x246FC8`) junta a contagem do timer 0 do EE com um contador somado a cada estouro (`0x246EF8`). Ele parou em 13 s e toda tela com tempo ficou esperando.

O runtime guarda quantos ciclos faltam para o próximo evento do timer. `flushEeTimers`, chamado a cada leitura da contagem, gastava ciclos sem descontar dessa conta. Com muitas leituras, o estouro caía dentro de um flush, e a interrupção se perdia para sempre. `zzzz-gr-timer-overflow.patch` desconta os ciclos e segura a contagem em `0xFFFF` até o tratador rodar, para o relógio não voltar atrás.

O God of War não sofre disso porque usa o timer só como contador, sem interrupção.

## 9. START trava o jogo: driver de som sem relógio

Ao sair da tela de título, o EE esperava o comando `0x32` do RWA, que fica numa fila atendida pelo relógio do item 3. O driver suspende esse relógio e o retoma depois: lê o bit de habilitação da interrupção com `sceSdGetCoreAttr`, desliga e restaura o valor lido.

`sceSdGetCoreAttr` era a única da família sem versão nativa. A original lê o registrador do SPU2, que o motor de som não tem, e devolvia 0. O relógio "voltava" desligado. Três correções em `zzzz-gr-spu2irq.patch`:

- funções 12 e 28 da `LIBSD` nativas;
- a 26 devolve o tratador anterior, que o RWA restaura;
- o bit de habilitação cai quando o tratador vai rodar, e não quando o endereço é alcançado.

**Regra para outros jogos:** se uma parte da `LIBSD` é nativa, toda função que o driver importa e que lê registrador também precisa ser. `irx_dis.py ... --imports libsd#n` mostra quem usa cada uma.

## Em aberto

- Cartão não formatado: testado no console, o jogo formata e grava ([switch.md](switch.md#save)).
- Som: a gravação tem quase nada no título e no menu. Falta saber se é assim no original.
