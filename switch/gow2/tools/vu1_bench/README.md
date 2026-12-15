# Bancada da VU1 no PC

Mede o código nativo da VU1 do God of War II (blocos de `build/gow2-vu1n` e regiões) com as tarefas gravadas no jogo, sem o jogo, e confere se cada tarefa dá o mesmo resultado. Foi usada na última rodada da VU1 ([desempenho](../../../../docs/jogos/god-of-war-2/desempenho.md#última-rodada-na-vu1-o-enxugamento-das-regiões-não-ganha-2026-12-14)).

1. Pasta de trabalho `build/gow2-test/vb/` com estes arquivos e `rt/`, uma cópia do runtime **já com os patches do Switch** (o configure do `switch/gow2` os aplica em `build/gow2-pc`; o `patch-check` do build é só para conferência, e ficou velho):
   ```sh
   P=build/gow2-pc/engine/runtime/PS2Recomp/ps2xRuntime
   mkdir -p rt/include rt/src/lib && cp -r $P/include/* rt/include/ && cp -r $P/src/lib/vu rt/src/lib/
   (cd rt && patch -p1 < ../digest.diff)   # imprime o digest de cada tarefa
   ```
2. `REG=<pasta das regiões> sh build.sh base` compila (bibliotecas do PC de `C:/gow2-build-clang`). Esqueça o `REG` e o link usa as regiões velhas que estiverem em `obj-base`, sem avisar.
3. `sh run.sh base 9` dá o tempo quente de cada corpus (`build/vu1cap2/*.bin`, 1.024 tarefas cada); `RG=0` desliga as regiões. O ruído entre corridas é de ±6%: compare o mínimo de 3 corridas.
4. `sh dig.sh base` grava o digest de cada tarefa em `base.dig`. Uma mudança só vale se o `.dig` dela for idêntico.
5. `REG=<outra pasta> sh var.sh <nome>` compila uma variante reaproveitando os objetos dos blocos.

`match=0` em algumas tarefas já na base é normal: elas foram gravadas no meio de uma sequência e dependem da anterior. O que conta é o digest igual ao da base.
