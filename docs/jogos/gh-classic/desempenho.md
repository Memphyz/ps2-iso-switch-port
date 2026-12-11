# GH Classic: desempenho

Regras e ferramentas gerais em [guia/09-desempenho.md](../../guia/09-desempenho.md). Aqui ficam os números do GH e o que resolveu cada travadinha.

**Os tempos de GPU abaixo foram medidos antes de 2026-12-10 e estão ~1,63x menores que os reais.** O frontend lia os carimbos do deko3d como nanossegundos, mas eles vêm em ticks da GPU (`dkTimestampToNs`: `ts * 625 / 384`). Por exemplo, os "4 ms por quadro" eram ~6,5 ms, e os "17 a 22 ms" da passada principal eram ~28 a 36 ms. As conclusões sobre a CPU não mudam. A resolução dinâmica também decidia com os números baixos.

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

## Edição gh80s a 60 fps (2026-12-09)

O `gh80s.log` do NSP completo mostrou numa música pesada:
- `[nx] game frame rate 60`: a pasta da edição não tinha `settings.ini`, e o padrão do upstream é 60;
- 28 presents por segundo, com 33 quadros do jogo pulados por segundo;
- passada principal de GPU entre 17 e 22 ms, com 30 a 46 draws e iluminação do PS2. A GPU era o gargalo, não a CPU.

O GH2 com as arenas do 360 tem outro custo: o filtro de sombra dos personagens faz 288 leituras por pixel.

## Edição gh80s a 30 fps (2026-12-09, segunda sessão)

O log de uma sessão longa (21 músicas, 47 min) mostrou três coisas:
- **Clocks perdidos:** depois de uma ida ao menu HOME, o `[diag]` passou de `cpu 1785 gpu 921` para `cpu 1020 gpu 768` e nunca voltou. Foram 1.453 dos 1.962 segundos de música a 1020 MHz. Correção no [guia](../../guia/09-desempenho.md#clocks-reaplicados).
- **Início de cada música:** o `[song] start` sai antes de o cenário carregar. Nos ~9 s seguintes, a tela de loading (7 draws) anda a 5 a 14 fps, com a thread do jogo ocupada. A GPU fica em 3,5 ms e a leitura do disco é baixa (de 1 a 3 MB/s, quase tudo pelo cache). É CPU.
- **Durante a música, a 1785 MHz:** 6% dos segundos abaixo de 27 fps, nenhum abaixo de 23. A GPU fica entre 3 e 8 ms, e os `[hitch] host` são `game frame wait 66.7`: a thread do jogo é o gargalo.

## Rodada de otimização (2026-12-09)

Feita sem medir no console, depois de uma música pesada que travou muito com o build anterior. Partiu-se do pior caso: CPU e GPU no limite ao mesmo tempo. Detalhes e motivos no [guia](../../guia/09-desempenho.md).

| Mudança | Onde pesa |
|---|---|
| `settings.ini` inicial com 30 fps, inclusive na pasta compartilhada | tudo, em instalações novas |
| acesso à RAM do guest com uma comparação | thread do jogo, em toda instrução de memória |
| timers do EE e IOP em lotes de 1024 ciclos | thread do jogo, em toda chamada e laço |
| chamada entre funções do guest inline | thread do jogo, em toda `jal` |
| filtro de sombra do x360 com 72 leituras em vez de 288 | GPU, personagens com a luz do 360 |
| resolução dinâmica (100 a 60%) | GPU, quando passa do período do quadro |
| clocks reaplicados ao voltar ao foco e a cada 5 s | todo jogo depois de uma ida ao HOME, espera ou troca de dock |

## Banco de testes: cache, log e alvos (2026-12-11)

Medido com o [banco de testes](../../guia/09-desempenho.md#banco-de-testes-com-cenário): "Shout at the Devil" no expert em autoplay, sobre o NSP completo do GH II, `settings.ini` do usuário (30 fps, `render_scale` 50, iluminação `last_gen`), CPU 1785 e GPU 921 MHz. A pontuação (158678) e a maior sequência (518) conferem em todas as rodadas.

| Rodada | Boot até o menu | Carregar a música | Segundos < 27 fps | Pior segundo | Travadas na música |
|---|---|---|---|---|---|
| base | 33 s | 8 s | 2 | 24 fps | 12 |
| clocks reaplicados a cada 1 s | 30 s | 7 s | 1 | 18 fps | 12 |
| + chave do cache (`nx_build_id.cpp`), 1ª vez | 31 s | 7 s | 1–3 | 22 fps | 12–21 |
| + chave do cache, cache pronto | **10 s** | **5 s** | 1 | 24 fps | 15 |
| + log fora da trava, alvos adiados (1ª vez, refaz o cache) | 32 s | 8 s | **0** | **30 fps** | **3** |
| + log fora da trava, alvos adiados, cache pronto | **9 s** | **5 s** | **0** | **30 fps** | **2** |

- **Boot:** 75–82% do boot era `vector_fonts::inside`/`bakeFont`, refeito sempre porque o `made_cache` não achava `/proc/self/exe`. Uma build nova refaz o cache uma vez (~30 s); daí em diante, ~10 s.
- **Travadas de ~200 ms com 5 quadros pulados** (as que fazem errar nota): a thread principal parada em `log::write`, esperando a trava do `stderr` que a thread do log segurava durante a gravação no SD.
- **Rajada de 4–5 quadros de 50 ms ~10 s após o início:** um alvo de renderização mudando de tamanho quadro a quadro, cada troca com `dkQueueWaitIdle` (19 ms).
- **As 2 que sobram** são `game frame wait` (a thread do jogo atrasou um quadro) e caem fora do jogo: o primeiro quadro da música, antes da primeira nota, e a passagem para a tela de resultado (`UpdateHelpText`, `script::parse`). Com as notas descendo, nenhuma.
- **Fica em 30 fps:** a thread do jogo precisa de ~21 ms por quadro nas cenas pesadas; a 60 oscilaria entre 40 e 50 fps, pior que 30 cravados num jogo de ritmo.

## A confirmar no próximo teste

- a mesma música pesada: `[pace]` (repetidos e pulados), `[nx] render scale` e `[hitch]`;
- se o jogo se comporta igual com os lotes de ciclos: áudio, carregamentos, menus. Se algo mudar, recompilar com `-DGHC_EE_BATCH_CYCLES=1` para isolar;
- `[diag]`: acertos do cache, tamanho da arena, temperatura, `clocks raised again`;
- leitura do disco pelo romfs, no NSP completo.
