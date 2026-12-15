# God of War: travamentos

## Aviso a objeto apagado ao descarregar uma fase (2026-12-13)

**Sintoma.** No navio, na rede com os arqueiros em cima dos caixotes, depois de uns 12 minutos na zona `ATHN01D`: a imagem para, o som continua. Sem crash report. No log:

```
[guest-branch:missing-target] kind=IndirectCall op=JALR source=0x17edc8 target=0x51 ... v1=0x51802c
[gow-trace] main thread dormant
```

**Causa.** `0x186BA8` é o destrutor de uma fase (WAD). Ele chama `0x17ED88`, que percorre a lista de objetos registrados na fase e chama um método de cada um (vtable em `+0xC`, entrada `+0x28`). Um dos objetos (`0x51802C`) já tinha sido apagado sem sair da lista, e a memória dele servia a outra coisa. O "método" lido era `0x51`.

| Função | Papel |
|---|---|
| `0x17ECE0(lista, objeto)` | registra |
| `0x17ED28(lista, objeto)` | retira |
| `0x17ED88(lista, flags)` | avisa todos e desmonta a lista |

**Contenção.** `switch/gow/src/stale_listener_guard.cpp` confere cada registro antes do aviso e tira os que não são mais objetos. Um objeto apagado não precisa do aviso; os outros o recebem como antes. O log mostra `[stale-listener] level unload: N listeners, M dropped` e, para cada retirado, a vtable e o chamador do registro.

**Origem provável.** A sessão em que travou tinha começado pelo atalho de zona (`GOW_WARP`), que o projeto base documenta como capaz de deixar objetos de uma zona descarregada ainda ligados (`Tobiichi-Port/docs/waffle/game-internals.md`, "Zones and the debug level warp"). Uma partida normal, do começo à segunda hidra, passou pelas mesmas trocas sem travar. Não está provado que o jogo normal não possa cair nisso; a próxima ocorrência deixa o nome do objeto no log. A conferência não pega um objeto apagado cuja memória passou a outro objeto válido.

O projeto base tem dois casos da mesma família: o medidor de vida dos inimigos, já contido em `gow_overrides.cpp` (`[gow-heapguard]`), e uma chamada em `0x1D6D44` depois de um vídeo (`docs/research/issue-reports-2026-11-12.md` do gow-native-pc), sem correção.

## Reserva de blocos do menu escondido esgotada (2026-12-13)

O menu dos desenvolvedores continua no disco, e o jogo o monta com cada fase (`/Animation/%s/Navigation`, `Create Instance`). Os itens saem de 12 reservas de blocos de tamanho fixo (tabela em `0x29C750`, `0x17E9B8`), enchidas uma vez de um heap (`0x472DA0`) que fica com 0 KB livres. Com várias fases na memória, a de 128 bytes acabou:

```
[pools] no memory: pool=0x4f06f0 size=0x80 by=0x18c258
```

`0x13DA10` devolve zero e quem chama (`0x18C168`, `0x18C8B0`) não confere: monta o item no endereço 0 e o registra na lista da fase. O descarregamento seguinte percorre essa lista.

**Correção.** `switch/gow/src/pool_reserve.cpp`: a reserva que esvazia ganha um lote de 16 blocos tirado de `0x80000`-`0xA0000`, 128 KB que no PS2 são do kernel e aqui ninguém usa (o ELF começa em `0x100000`; o heap interno do runtime fica em `0xA0000`-`0xFF000`). Nas mesmas 8 trocas de fase: antes, 4 pedidos negados; depois, nenhum, com um lote só (2 KB).

**O que não era.** A reserva de 24 bytes cai de 1444 para cerca de 265 blocos livres na abertura e parecia vazamento. São 728 itens do menu montados uma única vez: o número estabiliza e não muda mais.

**Como medir.** `GOW_POOL_DIAG=1` imprime o que resta em cada reserva e quem segura os blocos, em cada descarregamento e a cada 16384 pedidos. Os atalhos de zona encadeados carregam mais do que o jogo normal, então servem de teste de esforço, não de retrato. Não mande um atalho no meio de um vídeo: o jogo entra em laço, e é só efeito do teste.

## Aceitação da versão de 2026-12-14

| Teste no console | Resultado |
|---|---|
| 25 min no convés da hidra (`ATHN01D`, a cena mais pesada) | 29,9 fps de média, 0 reinícios de áudio, sem queda com o tempo |
| 12 min de mortes e recomeços na primeira luta | 29,6 fps de média, mínimo 28,4 |
| 3 idas ao menu HOME | o clock cai e volta sozinho ([09](../../guia/09-desempenho.md#o-clock-pedido-uma-vez-só-pode-se-perder-2026-12-14)) |
| salvar no altar, fechar, abrir e carregar | funciona, depois da correção do caminho do cartão ([nsp.md](nsp.md)) |
| 8 trocas de fase por atalho | nenhum pedido de memória negado |

Não coberto: as trocas de área andando, depois da segunda hidra, com a versão nova. O recomeço do checkpoint quase não descarrega fases (2 vezes em 12 minutos).

## Riscos conhecidos, sem falha observada

Achados no porte do God of War II (2026-12-14) e relatados como presentes aqui também. Não foram reproduzidos no I, e a build atual não os corrige.

- **Pilhas de interrupção dentro da memória do jogo.** O runtime as põe de `0x1FE8000` para baixo, 16 KB cada, e a memória do jogo vai até `0x1FF7FF8` (função `0x138CB0`). Com a memória cheia, um lado pode sobrescrever o outro. É o primeiro suspeito se aparecer um travamento raro depois de carregar uma área. Correção pronta no II: `switch/gow2/games/gow2/pc-patches/zzzz-gow2-stacks.patch`.
- **Divisão por zero em `gs-mesh-path.patch`** quando `input.nreg` é 0. No ARM o resultado é 0 e o jogo segue; no x86 o programa fecha. Só afeta quem rodar no PC a árvore com os patches do Switch.
