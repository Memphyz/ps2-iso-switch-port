# 03 - NRO de sondagem

Antes de portar o renderer, meça no console o que o runtime vai exigir. Faça isso uma vez por recompilador, e de novo quando o jogo novo usar algo diferente (outra RAM, outro mecanismo de troca de thread). `switch/probe/main.cpp` vira `ghc_probe.nro` e mede:

| Medida | Por quê |
|---|---|
| Tipo de applet (título ou applet) | título dá cerca de 3,2 GB; o Álbum, cerca de 442 MB |
| Memória total e usada (`svcGetInfo`) | confirma o modo |
| Clocks de CPU, GPU e memória (`clkrst`) | interpretar os números abaixo (e o sys-clk, se houver) |
| Loop de inteiros (cargas, somas, shifts, desvios) | o código recompilado é feito disso |
| `memcpy` de 16 MB | banda de memória |
| Custo de `throw`/`catch` atravessando 8 frames | o scheduler do PS2Recomp troca de thread do PS2 com exceção C++ |
| 3 threads em paralelo contra 1 | o jogo tem acesso a 3 núcleos |
| `PS2Memory::initialize(128 MB)` e varredura | o runtime de verdade, linkado |
| `std::filesystem::temp_directory_path()` | upstreams costumam gravar arquivos temporários (o GH Classic grava o ELF) |
| Gravação e leitura de 64 MB no SD | a imagem do disco vai ser lida do SD |

A saída vai para a tela, para o stdout (pelo nxlink, se for o caso) e para `sdmc:/switch/ghclassic/probe.log`.

## Build e envio

```sh
ninja -C build/nx ghc_probe_nro
curl --ftp-create-dirs -T build/nx/ghc_probe.nro ftp://<ip>:5000/switch/ghc_probe.nro   # fora da pasta do jogo: o hbmenu mostra um NRO por pasta
```

No console: abra o hbmenu **segurando R ao iniciar um jogo** (title takeover) e rode `ghc_probe`. Depois:

```sh
curl ftp://<ip>:5000/switch/ghclassic/probe.log
```

## Notas de build

- `nx_generate_nacp` e `nx_create_nro` vêm de `/opt/devkitpro/cmake/Platform/NintendoSwitch.cmake`.
- Com só a RAM do runtime (`PS2Memory`), o NRO linkou sem pedir nenhum símbolo do raylib, porque só os objetos usados entram do `.a`. Ao linkar o `PS2Runtime` inteiro, as chamadas de raylib (`IsKeyDown`, `LoadWaveFromMemory`, `InitWindow`) vão precisar de implementação.

## Resultados (Switch Mariko, Atmosphère, hbmenu em title takeover, 08/12/2026)

```
applet type: 0 (application, full memory), nxlink off
clocks: cpu 1020 MHz, gpu 307 MHz, mem 1331 MHz
memory: 3189 MB total, 3185 MB used
cpu: 50M ops loop 242.1 ms (217 Mops/s)
memcpy: 2672 MB/s
exceptions: 20000 throws through 8 frames, 14.28 us each
stack: main thread 1024 KB
stack: std::thread default 127 KB
threads: hardware_concurrency 0, 3 x 100M on separate threads 490.4 ms
threads: 1 x 100M on this thread 490.2 ms
PS2Memory::initialize(128 MB): ok in 23.2 ms
rdram sweep 4x32 MB (cache-line stride): 48.1 ms
filesystem: temp_directory_path fails: No such file or directory
sd: write 64 MB 17 MB/s
sd: read 64 MB 76 MB/s (just written, may be cached)
```

### O que isso ensina (vale para qualquer porte)

| Achado | Consequência | O que foi feito |
|---|---|---|
| "Used" quase igual ao total | normal: o libnx reserva toda a memória livre como heap na partida | nada |
| **`std::thread` com 128 KB de pilha** | código recompilado em thread de desktop (macOS 512 KB, Linux 8 MB) estoura a pilha e dá crash aleatório | `-Wl,--wrap=pthread_create` com `switch/src/nx_threads.cpp`: toda thread ganha pelo menos 4 MB |
| **Exceção C++ a 14 µs** (atravessando 8 frames) | recompiladores que trocam de contexto lançando exceção (o PS2Recomp faz isso) pagam isso a cada troca | medir trocas por segundo no jogo real; se pesar, trocar exceção por outro mecanismo no runtime |
| `hardware_concurrency()` devolve **0** | pool de threads dimensionado por ela abre zero threads | procurar no código do jogo (`grep hardware_concurrency`). Ver em cada ficha de jogo |
| 3 threads levam o mesmo tempo que 1 | os 3 núcleos do jogo estão livres | dá para paralelizar (decodificar áudio, carregar texturas) |
| `temp_directory_path()` falha | código que grava arquivo temporário quebra | `setenv("TMPDIR", "sdmc:/...")` no `userAppInit` (`switch/src/nx_startup.cpp`) |
| SD grava a 17 MB/s | caches grandes escritos no SD demoram | evitar regravar caches a cada boot |
