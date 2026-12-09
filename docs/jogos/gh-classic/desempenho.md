# GH Classic: desempenho

Regras e ferramentas gerais em [guia/09-desempenho.md](../../guia/09-desempenho.md). Aqui ficam os números do GH e o que resolveu cada travadinha.

## Alvo

30 fps cravados na música (`frame_rate_cap = 30`), sem travadinhas. A CPU fica em 1785 MHz.

## Primeira música jogada

- **Engasgos de 60 a 250 ms a cada 5 s:** eram as capturas BMP de diagnóstico, que agora são opcionais.
- **30 fps:** a thread principal passava 2/3 do tempo esperando quadros do jogo. O gargalo é a thread do jogo, que fica em ~93% de um núcleo para 31 a 60 fps. A principal fica em 12 a 18%.
- **Fixar uma thread por núcleo foi pior:** as duas threads pesadas da abertura caíram juntas no núcleo 1, e a abertura levou o dobro.
- **Picos de até 150 ms no `record`:** suspeita de uma thread de mesma prioridade no núcleo 0. As threads novas agora usam a máscara `0x6`.

## Perfil da thread do jogo (148 mil amostras, uma música)

- **35% esperando o próximo vblank** a 30 fps. Na média sobra tempo; as travadinhas são picos.
- **Chamadas de serviço:** quase todas (3,5% do tempo) vinham de `settings::rereadGraphics` ([boot.md](boot.md)).
- **O resto é espalhado:** `DrawShowing` dos grupos e da plateia, `malloc`/`free`, `hash map` e acessos de memória do runtime. Nenhum ponto domina.

## Rodada instrumentada (uma música de ~5 min)

A tela mostrou o mesmo quadro duas vezes 59 vezes. A GPU nunca foi o gargalo: 4 ms por quadro, sendo 0,9 de sombras e 3 da cena. Quase todo `[hitch] host` era o laço esperando um quadro atrasado do jogo. As causas, por ordem de peso:

1. **Leitura do disco setor por setor.**
   - O `readFrame` do upstream (`ps2_disc_image.cpp`) faz `seekg` + `read` de 2 KB por setor. Isso dava 32 pedidos ao SD por quadro enquanto o áudio da música era lido, de 6 a 24 ms de um quadro de 33 ms.
   - Foi a causa de 133 dos 174 quadros lentos.
   - **Correção:** cache de disco.
2. **malloc do newlib.**
   - 12% da thread do jogo, a maior parte vinda de `EeScheduler::processPendingEvents`.
   - Essa função monta um `std::deque<EeEvent>` vazio a cada chamada. No libstdc++, um deque vazio já aloca o mapa e um nó de 512 bytes.
   - **Correção:** `nx_malloc.cpp`. Isso vale para todo jogo do PS2Recomp.
3. **`ownsControllers`:** até 35 ms num `stat` no SD ([boot.md](boot.md)).
4. **O próprio profiler:** os dumps rodavam na prioridade de amostragem, no núcleo do áudio. As 5 reinicializações de áudio da rodada vieram logo depois de dumps.

A espera da thread do jogo (`svcWaitProcessWideKeyAtomic`, 37%) é o `EeScheduler` ocioso até o próximo vblank: é folga.

**Os três jogos:** o GH1 e o 80s rodam na mesma sessão do GH2, então as correções valem para os três. Os discos opcionais em `.bin` também passam pelo cache: são lidos em quadros de 2352 bytes, também setor por setor.

## A confirmar no próximo teste

- se as travadinhas sumiram com o cache de disco, o alocador e os wraps;
- `[diag]`: acertos do cache, tamanho da arena, temperatura;
- leitura do disco pelo romfs, no NSP completo.
