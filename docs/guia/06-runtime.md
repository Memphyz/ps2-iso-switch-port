# 06 - Runtime: o que quebra no primeiro boot

Do NRO linkado até o jogo rodar o código do console original. Cada problema aparece com o sintoma, como foi achado e a correção. Foram achados no GH Classic, mas nenhum é dele: são do newlib, da libnx, do SDL e do compilador, e vão se repetir em qualquer recompilação estática portada para o Switch. O que foi específico do jogo está em [jogos/gh-classic/boot.md](../jogos/gh-classic/boot.md).

## Ferramentas de diagnóstico que valem para qualquer porte

| O quê | Onde | Para quê |
|---|---|---|
| Relatório de crash do Atmosphère | `sdmc:/atmosphere/crash_reports/<tick>_<programid>.log` | PC, LR e pilha de retorno de um crash fatal. O program ID é o do jogo usado no *title takeover*, não o do homebrew |
| `backtrace()` de verdade | `switch/src/nx_backtrace.cpp` (`_Unwind_Backtrace`) | Pilha impressa como `ghclassic.elf+0xOFFSET`. A base vem de `svcQueryMemory` sobre uma função do próprio executável. Resolva com `aarch64-none-elf-addr2line -f -C -e ghclassic.elf 0xOFFSET` |
| Handler de `std::terminate` | `switch/src/nx_backtrace.cpp` | No Switch, `abort()` deixa só "signal 6" no log. O handler grava o tipo e o `what()` da exceção não tratada |
| Retrato do agendador do runtime a cada segundo (removido depois do boot: inflava o log) | no PS2Recomp, `runtime.eeScheduler().snapshot()` | Threads do console original com PC, RA, o que esperam, mais os registradores ao vivo da thread corrente (`currentThread()->activeContext()`; `runtime.cpu()` **não** é o contexto ativo). Mostra onde o jogo está parado quando não trava, só não anda |
| Contadores do host | `switch/src/nx_trace.cpp` (`--wrap=__cxa_throw`, `--wrap=pthread_cond_timedwait`) | Exceções por segundo (troca de thread do agendador) e esperas com prazo (pedido x real) |
| Teste de relógio no boot (removido depois de responder) | era `timingProbe()` no frontend: 4 esperas de 5 ms de cada tipo, medidas com `steady_clock` | Quanto `cv.wait_until`, `wait_for`, `sleep_for` e `svcSleepThread` dormem de fato |

Resultado do teste de relógio no Switch: todas as esperas de 5 ms levaram
5003 a 5007 us. O relógio e as esperas do libnx/libstdc++ são confiáveis.

## Problemas, na ordem em que apareceram

### 1. hbmenu mostra um NRO por pasta
Com `ghc_probe.nro` e `ghclassic.nro` na mesma pasta, só um aparece. A
sondagem foi para `sdmc:/switch/ghc_probe.nro`.

### 2. `sdmc:` duplicado nos caminhos
Sintoma: `disc image "sdmc:/switch/ghclassic/sdmc:/switch/ghclassic/PUT_DISC_HERE/..."`.
Causa: o `getcwd()` do libnx devolve `sdmc:/switch/ghclassic`, e o
`std::filesystem` só trata como absoluto o caminho que começa com `/`. Aí o
`absolute()` cola o diretório atual na frente de qualquer caminho `sdmc:`.
Correção: `--wrap=getcwd` (`switch/src/nx_posix.c`) tira o `sdmc:` do
começo. O libnx abre `/switch/...` no dispositivo padrão (o SD), e o
`std::filesystem` passa a reconhecer o caminho como absoluto. O `chdir` em
`nx_startup.cpp` também usa `/switch/ghclassic`.

### 3. `rename` não sobrescreve no FAT
Sintoma: `could not write .../input.ini` em loop.
Causa: o upstream grava em `.tmp` e renomeia por cima do arquivo antigo. No
FAT do SD, `rename` falha quando o destino já existe.
Correção: `--wrap=rename` apaga o destino e tenta de novo.

### 4. `sysconf` ausente e `SWITCH_bootstrap` indefinido no link
- `sysconf` é declarado pelo newlib, mas o libnx não implementa. Foi
  implementado em `nx_posix.c` (`_SC_PAGESIZE` = 4096).
- `SWITCH_bootstrap`: os backends do SDL para o Switch começam com
  `#if SDL_VIDEO_DRIVER_SWITCH` antes de qualquer `#include`. A configuração
  vinha do header pré-compilado, que foi desligado (ele quebra com caminhos
  MSYS). Correção: `-include SDL_internal.h` no alvo `SDL3-static`
  (`switch/cmake/deps.cmake`).

### 5. `std::thread::detach()` lança `system_error` (ENOSYS)
Sintoma: `[crash] signal 6` no meio do boot, sem pilha.
O handler de terminate mostrou `uncaught St12system_error: Function not implemented`
vindo de `std::thread::detach()`.
Causa: o pthread do libnx não implementa `pthread_detach`.
Correção: `--wrap=pthread_detach` devolve 0 quando o real dá ENOSYS. A thread
só é recolhida quando o processo sai.

### 6. GCC 16.1 + sse2neon perdem a extensão de sinal dos registradores (o grande)
Sintoma: o jogo roda sem crash, mas `game: 0.0 fps`, nenhum draw e cerca de
50 vblanks perdidos por segundo. O retrato do kernel mostrou só a thread
principal, sempre no construtor estático do Joypad (`0x2a4a90`/`0x2a5ce0`).
Os registradores ao vivo mostraram o contador do laço `s1` passando de −1 e
descendo para sempre (`0xffea2fae`), com `s0` avançando 0x30 por volta e
sobrescrevendo a RAM do PS2.

Causa: o upstream escreve os 64 bits baixos de um GPR com
`_mm_move_sd(_mm_castsi128_pd(r), _mm_castsi128_pd(_mm_cvtsi64_si128(v)))`.
O sse2neon implementa `_mm_move_sd` com `vcombine_f32` de metades de 32 bits.
O GCC 16.1 do devkitA64, ao simplificar essa combinação, **descarta o `sxtw`**
de `(int64_t)(int32_t)`. No disassembly: `sub w0, w0, #1; fmov d31, x0; uzp1 ...`,
sem `sxtw`. Resultado: `addiu $s1, $s1, -1` a partir de 0 vira
`0x00000000ffffffff`, e todo `bne`/`beq`/`slt` de 64 bits erra.

Correção: header sombra `switch/shadow/ps2_runtime_macros.h`, primeiro no
include path do runtime e do jogo. Ele faz `#include_next` do original e
redefine `SET_GPR_U32/S32/ZE32/U64` com `vsetq_lane_s64` (uma única lane de
64 bits). Para conferir, compile o lote que tem a função e procure o `sxtw`
antes do `str q31` no `objdump -d`.

Lição para outros portes: **todo runtime de recompilação que usa SSE via
sse2neon precisa de um teste de semântica dos macros de registrador no
ARM**, porque o compilador pode errar onde o x86 nunca erra. Conferir o
disassembly do laço mais simples que trava é o caminho mais rápido.

Custo: mudar esse header recompila todo o código gerado (uns 30 min).


### 7. Caminhos com dispositivo viram relativos no `std::filesystem`
Sintoma: o NSP com o disco no romfs abre, fecha em menos de 1 s e volta para a tela inicial. O log do jogo só tem `[crash] std::terminate` no desligamento, porque a mensagem de erro ficou no buffer do log.

- **Causa:** para o `std::filesystem`, só é absoluto o caminho que começa com `/`. Então `absolute("romfs:/PUT_DISC_HERE/x.iso")` cola o diretório atual na frente. O runtime do PS2Recomp normaliza todo caminho de E/S assim (`PS2Runtime::setIoPaths`), e o disco não abria.
  - O problema 2 é a mesma coisa com o `sdmc:`.
  - No Vita o próprio runtime já pula caminhos com dispositivo; no Switch não.
- **Correção:** `switch/src/nx_paths.cpp` embrulha `std::filesystem::absolute(path, error_code&)` (`--wrap=_ZNSt10filesystem8absoluteERKNS_7__cxx114pathERSt10error_code`). Um caminho com `dispositivo:` antes da primeira barra volta como está.
  - Confira com `nm` qual sobrecarga o executável usa: só a com `error_code` estava linkada.
- **Achado junto:** quando o `main` volta cedo por erro, o frontend é destruído sem o `shutdown` do runtime. Uma `std::thread` ainda *joinable* chama `std::terminate` e esconde a mensagem de erro. Todo estado com thread precisa de `join` no destrutor, não só no `shutdown`.

## Problemas achados no porte do God of War (vitaRT)

Achados lendo o porte de terceiros do God of War ([jogos/god-of-war/runtime.md](../jogos/god-of-war/runtime.md)). Nenhum é do vitaRT: são do libnx, do hbloader e do FFmpeg, e valem para qualquer recompilação. Ainda não foram reproduzidos no GH Classic.

### 8. Erro 2168-0001 ao sair, sem log
- **Sintoma:** ao fechar, abortar ou numa exceção não tratada, o Atmosphère mostra o erro 2168-0001 (Instruction Abort), e nem o tratador de exceções roda.
- **Causa:** `abort`, `exit` e `std::terminate` voltam ao hbloader, que descarrega o NRO com as outras threads ainda rodando. A próxima que acorda executa código que já não está mapeado.
- **Correção:** `std::set_terminate`, `std::signal(SIGABRT, ...)` e `std::atexit(...)` levam a uma única saída, que:
  1. deixa passar só a primeira thread (as outras dormem para sempre);
  2. grava o motivo e esvazia o log;
  3. desmonta o SD (`fsdevUnmountAll`, que grava os saves) e chama `appletUnlockExit`;
  4. termina com `svcExitProcess()`, **sem destrutores estáticos**. O kernel libera GPU, som e serviços.
- Com `std::exit`, os destrutores estáticos derrubavam o renderer por baixo das threads ainda vivas, e o fechamento pelo HOME travava. `appletLockExit()` no início impede o HOME de matar o processo antes de o jogo gravar.
- O nosso `nx_backtrace.cpp` grava o motivo do `terminate`, mas não cobre `atexit` nem termina com `svcExitProcess`.

### 9. `pthread_create` falha com ENOMEM depois de um tempo
- **Causa:** no libnx, uma thread destacada que termina não devolve a pilha nem o objeto da thread. Cada tarefa curta (carregar um som, decodificar um PNG) vaza a pilha inteira. Com 4 MiB por thread, o processo fica sem memória.
- **Correção:** um pool de threads paradas. A thread que termina espera numa `condition_variable` a próxima tarefa, e quem lança tarefa reaproveita uma parada antes de criar outra. Para trabalho em rajada (centenas de texturas ao entrar numa área), use uma fila com um número fixo de threads.
- É a outra face do problema 5: lá o `detach` falha; aqui, quando ele "funciona", vaza.

### 10. Ler arquivo direto na memória emulada derruba outra thread
- **Sintoma:** crash raro numa thread que não estava fazendo E/S. No God of War, numa varredura da memória durante as cenas em vídeo.
- **Causa:** o buffer de um `fsFileRead`/`fsFileWrite` vai por IPC e, enquanto a chamada dura, o kernel **tira do processo as páginas inteiras desse buffer**. Se o buffer é a RAM do console original, outra thread do jogo que toca a mesma página cai.
- **Correção:** ler e gravar por um buffer próprio (1 MiB por thread no God of War) e copiar com `memcpy`.
- **Para o PS2Recomp:** vale para tudo que lê arquivo para dentro da `rdram` (o cache de disco entrega por `memcpy`, mas leituras diretas do runtime para a RAM do PS2 merecem uma conferida).

### 11. Bibliotecas que leem `sdmc:` como protocolo
- O FFmpeg interpreta `sdmc:/...` como um protocolo chamado `sdmc` (como `http:`) e não abre o arquivo. Prefixe `file:`.
- É parente do problema 7: o `std::filesystem` também não reconhece um caminho com dispositivo. Qualquer biblioteca que interpreta `esquema:` num caminho precisa desse cuidado.

### 12. `pread`/`pwrite` ausentes
O newlib do Switch não tem. Implemente com uma trava global + `lseek` (salvar, posicionar, ler, restaurar): várias threads do jogo usam o mesmo descritor.

## Mais ferramentas de diagnóstico (do porte do God of War)

| O quê | Como | Para quê |
|---|---|---|
| Tratador de exceções próprio | `__nx_exception_stack[0x8000]` (alinhado a 16), `__nx_exception_stack_size` e `__libnx_exception_handler(ThreadExceptionDump *)`, que grava um arquivo e chama `svcExitProcess` | `crash.txt` na pasta do jogo, com `error_desc`, PC e LR relativos a `main` (achar no `.map`), FAR e x0–x28. Se o FAR cai na RAM emulada, grava também o **endereço do console original** (`far − base`): diz de cara se foi um acesso fora da RAM |
| Trace dos primeiros quadros | os 3 primeiros presents logam cada passo | mostra onde o boot para, sem log verboso permanente |
| Vigia de travamento | uma thread a cada 2 s; com o quadro parado, lista as operações de SD pendentes (`--wrap=fsFsOpenFile` e companhia) e as pilhas de todas as threads (pausa, `svcGetThreadContext3`, frame pointers) | um congelamento vira log com quem está esperando o quê |
| Tempo do jogo contra o relógio | soma do `dt` do jogo dividida pelo tempo real | abaixo de 1 é câmera lenta por VSync |
