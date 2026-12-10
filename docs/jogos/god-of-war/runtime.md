# Runtime do porte de referência: vitaRT no Switch

Fonte: `patches/0001` (núcleo do vitaRT: `core.cpp`, `hle_*.cpp`), `patches/0002` (`arc.h`, `arc_runtime.c`, `arc_dll.c`), `patches/0003` (`game_options.cpp`) e `platform/nx/*` do gow-nx (commit `f2ddeba`). O que vale para qualquer recompilação subiu para o guia ([06](../../guia/06-runtime.md), [09](../../guia/09-desempenho.md)); aqui fica o caso inteiro, com arquivo e função.

## Modelo do vitaRT

- O estado da CPU do Vita fica numa struct `arc_ctx` por thread (`r[16]`, flags, VFP/NEON).
- A memória do Vita é um bloco único apontado por `arc_mem`; o código gerado faz `arc_mem + endereço`.
- Imports do jogo vão para funções HLE do runtime (`sceKernel*`, `sceIo*`/fios2, ATRAC9/NGS, `sceCtrl`, `sceGxm*`). Exports de um módulo para outro são resolvidos pelo plano de link.
- No PC, cada módulo é uma DLL e o runtime reserva 4 GiB de espaço de endereços com `VirtualAlloc`, confirmando páginas sob demanda e tratando falhas com `AddVectoredExceptionHandler`. No Switch nada disso existe (veja abaixo).

O porte para o Switch é um `setup.sh` que faz `git archive` do vitaRT no commit base, aplica `patches/*.patch` com `git apply`, apaga o que é só do PC (D3D11, janela, áudio e entrada do Windows) e copia `platform/nx` por cima. É o mesmo princípio do nosso "não editar o upstream", mas com patches grandes (~560 KB) em vez de headers que sombreiam.

## Memória do guest

- **Um `aligned_alloc` de 1 GiB, não virtmem.** A faixa de usuário do Vita (`0x80000000`–`0xC0000000`) vira um bloco do heap do newlib, zerado de uma vez (`memset`, ou seja, 1 GiB físico desde o início). A "base da janela" é `p - 0x80000000`. Não há proteção: um acesso fora da faixa cai em memória do host ou dá Data Abort. `commit_range`, `dump_regions` e os watchpoints por proteção de página viram no-ops. Funções: `nxp::guest_window`, `nxp::g_window_base`, `mem_init` (ramo `__SWITCH__`).
- **Orçamento:** o processo tem ~3,1 GB e 1 GB vai para o guest. Por isso o cache de texturas HD caiu de 1536 MB (PC) para 384 MB (`kTexpackMax` em `hle_gxm.cpp`).
- **Bits livres de ponteiro.** Os alocadores do guest devolvem endereços com o bit 30 zerado, como a memória de usuário do Vita, porque o God of War guarda uma flag nesse bit e a apaga antes de usar o ponteiro. As faixas de endereço do console original precisam ser respeitadas.
- **Variáveis que o sistema exporta** (`__stack_chk_guard`) são mapeadas à mão num endereço fixo (`map_region(0x80f00000, 16, ...)` no `main`). No PC vinham de um arquivo gerado pelo plano de link.
- **`VirtualQuery` com `svcQueryMemory`.** O jogo varre a própria memória (procurando o cabeçalho do Bink nas cenas em vídeo, a vida dos inimigos para o mod). Varrer páginas não mapeadas derrubava o processo (issue #8). O `shim/windows.h` responde `MEM_FREE` para `MemType_Unmapped` ou sem `Perm_R`.
- **Applet:** `u32 __nx_applet_type = AppletType_Default`. O `__nx_heap_size` não é mexido: o libnx pega toda a memória livre.

## Codegen e despacho

- **`arc_mem` como `extern uint8_t *const`** para o código gerado. Só `arc_runtime.c` e `arc_dll.c` a veem gravável (definem `ARC_MEM_WRITABLE` antes do include). Sem o `const`, todo store na memória do guest podia, para o compilador, alterar o próprio `arc_mem`, e ele recarregava o ponteiro global depois de cada escrita: 54 recargas numa função quente, 2 depois. No GoW II, a cena pesada foi de 27–35 para 31–46 fps só com isso. Declarar o mesmo símbolo `T *const` num arquivo e `T *` em outro é UB pela norma, mas funciona no GCC/ELF, e a escrita acontece antes de qualquer código gerado rodar.
- **Cache direto de 16K entradas** no `arc_dispatch` (saltos indiretos, vtables) antes da busca binária na tabela de funções.
- **Caches por thread com contador de geração.** Padrão repetido em todo o runtime: um array `thread_local` pequeno, indexado por hash do endereço, cada entrada com `(chave, geração, ponteiro)`; um `std::atomic<uint32_t>` global sobe quando a tabela muda. Sem trava e sem contagem atômica de `shared_ptr` no caminho quente.
  - `find_binding` (import → função HLE): 512 entradas, índice `(stub>>2 ^ stub>>11) & 511`, invalidado quando os imports são religados. Antes era um `unordered_map::find` por chamada.
  - `host_dispatch_miss` (ponteiro de função que cruza módulos, callbacks): 256 entradas.
  - `mutex_of` (UID → objeto do kernel): 16 entradas por `(key>>3) & 15`.
  - `context_of` (contexto GXM): o último por thread.
  - Export resolvido uma vez: `Binding::tfn` guarda o alvo na primeira chamada.
- **Contadores em lote:** `count_batched` incrementa um contador `thread_local` e só faz `fetch_add(256)` a cada 256. O `fetch_add` por chamada fazia a thread do jogo e a `Render` disputarem a mesma linha de cache.

## Kernel do Vita (HLE)

- Mutex, LwMutex, semáforo, event flag e LwCond são `std::mutex` + `std::condition_variable` por objeto, num `unordered_map` de UID para `shared_ptr` sob uma trava global (`hle_kernel.cpp`).
- **Notificar só quando há quem espere.** Cada objeto tem `int waiters` (protegido pelo próprio mutex). `wait_for_w` incrementa antes de esperar; `mutex_unlock`, `SignalSema`, `SetEventFlag` e `WaitLwCond` só chamam `notify_*` com `waiters > 0`. No Horizon cada `notify` é uma syscall, mesmo sem ninguém esperando, e o jogo faz milhares por quadro.
- **Threads do guest são threads do host com pilha de 4 MiB** (`pthread_attr_setstacksize(4u << 20)`): o C recompilado empilha os quadros do guest na pilha do host.
- **Pool de threads em vez de `detach`.** No libnx, uma thread destacada que termina não devolve a pilha nem o objeto da thread. Cada tarefa curta (busca do Bink a cada vídeo, carga de som, material PBR, PNG) vazava 4 MiB até `pthread_create` falhar com ENOMEM. `vt::spawn_detached` reaproveita uma thread parada (`g_parked`, esperando num `condition_variable`), renomeia e reaplica o perfil de núcleo.
- **Trocar de executável encerra.** `LoadExec` para outro módulo (voltar ao menu da coletânea) vira `hard_exit(0)`: um NRO por jogo. Reiniciar o processo para aplicar mods (no PC, `CreateProcess` de si mesmo) só fecha.

## Threads: núcleos e prioridades

`apply_thread_profile` roda no começo de cada tarefa, também nas threads reaproveitadas:

| Thread | Núcleo ideal / máscara | Prioridade |
|---|---|---|
| `main` (lógica) | 0 / `0x1` | 0x2A |
| `Render` (`sceGxm*`) | 1 / `0x2` | 0x2A |
| `gravacao vk` / `copia dk` (gravação de comandos) | 2 / `0x4` | 0x2B |
| `audio`, `audio_out_thread`, `SndStreamThread` | 2 / `0x7` | 0x28 |
| demais | 2 / `0x7` | a de criação (0x2C) |
| log assíncrono | padrão | 0x3B |

São exatamente três threads pesadas em três núcleos, cada uma sozinha; o resto flutua e só roda onde uma das três espera. `VITART_NX_PIN=0` volta ao rodízio (`g_next_core++ % 3`, máscara `0x7`). O `sysconf(_SC_NPROCESSORS_ONLN)` devolve 3.

Medido no GoW II, portátil, CPU 1020: 23–25 fps → (threads por núcleo + `present` sem a trava global) 27–35 → (`arc_mem` constante) 31–46 → (áudio a 0x28) 30 fps estáveis, o teto do jogo. "`main` e `Render` passam a maior parte do quadro esperando."

## E/S

- **Raiz fixa** `sdmc:/switch/gow-nx/` (`nxp::root_dir`). `installed_args` monta o `argv` que o PC receberia (`--app`, `--data`, `--log`, módulos) e cria `logs/` e `data/`. O jogo vem do nome compilado (`-DGOW_GAME="gow1"`), não do `argv`. Variáveis de ambiente do runtime do PC são postas com `setenv(..., 0)` no início, o que mantém o mecanismo de configuração do PC.
- **Buffer de rebote para ler e gravar.** `sceIoRead`, `sceIoWrite` e a E/S posicional passam por um buffer `thread_local` de 1 MiB, em pedaços, com `memcpy` para a memória do guest (`hle_io.cpp`: `bounce`, `bounced_pio`). Causa: o buffer de um `fsFileRead`/`fsFileWrite` vai por IPC e, enquanto a chamada dura, o kernel tira do processo as páginas inteiras desse buffer. Outra thread que tocava a mesma página caía. O crash aparecia na varredura do Bink durante as cenas em vídeo.
- **`pread`/`pwrite`** (o newlib do Switch não tem) com uma trava global + `lseek` salvar/posicionar/ler/restaurar (`posix_nx.c`). Várias threads do jogo usam o mesmo descritor.
- **Pacote em vez de arquivos soltos:** abrir arquivo no SD custa ~20 ms. Os shaders SPIR-V viraram `shaders.pak` (`"SPVPAK1\0"`, `u32 n`, `n × {char nome[28], u32 tamanho, u64 offset}`, dados), com o índice na memória e `fseek` + `fread` num arquivo aberto uma vez com `setvbuf` de 64 KB. Com o pacote, não há busca em arquivos soltos quando falta um shader: cada falta custaria uma busca na pasta.
- **Wraps de `fsFs*`** (`--wrap=fsFsOpenFile,fsFsOpenDirectory,fsFsCreateFile,fsFsCreateDirectory,fsFsGetEntryType`): cada operação ocupa um de 32 slots (tick de início, thread, caminho). O vigia lista as **pendentes** ("abrir X por Render há 3,2 s") e as 8 últimas; acima de 200 ms vai para o log. Uma flag `thread_local` evita recursão, porque o próprio log abre arquivo.
- **Maiúsculas:** `_stricmp` → `strcasecmp` no shim. O FAT/exFAT do SD já não diferencia.

## Áudio

- **`audout`** a 48 kHz estéreo, 4 buffers de 480 quadros (10 ms; 40 ms de latência), `aligned_alloc(0x1000, ...)` com tamanho arredondado a 4 KB. Laço: `audoutWaitPlayFinish(&done, &count, 100 ms)` → mistura direto em `done->buffer` → `audoutAppendAudioOutBuffer`. Iniciado numa thread própria; se o `audoutInitialize` falha, o jogo segue sem som em vez de travar (`host_audio_nx.cpp`, `mixer`).
- **Mixer por porta:** anel float estéreo de 500 ms por porta do jogo; cheio, descarta o mais antigo. Uma porta parada só volta a tocar com 1536 quadros (32 ms) no anel, o que evita micro-cortes no começo de cada som; underrun para a porta e é contado.
- **Limitador suave** acima de 0,9: `0.9 + 0.1·tanh((|x|−0.9)/0.1)` antes de converter para `int16`.
- Reamostragem linear só se a porta não for 48 kHz, guardando a última amostra do bloco anterior.
- **ATRAC9** com LibAtrac9 compilada no NRO. O NGS decodifica cada arquivo para PCM numa thread (`pcm_of` devolve `nullptr` até ficar pronto), com cache LRU por bytes: o áudio comprimido é decodificado fora da thread de áudio.

## Entrada

- `padConfigureInput(1, HidNpadStyleSet_NpadStandard)` + `padInitializeDefault`; botões **pela posição** do Vita: B (embaixo) = cruz, A = círculo, Y = quadrado, X = triângulo, L/R = L1/R1, ZL/ZR = L2/R2, + = Start, − = Select.
- Eixos: `(v + 32768) >> 8`, com o Y invertido (no libnx, para cima é positivo). Zona morta radial de 20 em 0..255.
- **Círculo → quadrado.** O stick do Switch é redondo: na diagonal, cada eixo chega só a ~71%. O do Vita chega aos cantos, e o jogo lê os eixos separados, então o Kratos andava mais devagar na diagonal. `circle_to_square` mantém a direção e faz a força (distância do centro, saturada em 1) valer o maior eixo: `k = mag / max(|dx|, |dy|)`.
- **Combinação reservada:** R + Plus abre o menu do porte. Com R apertado, o Plus não chega ao jogo; com o menu aberto, e até os botões serem soltos depois de fechar, o jogo recebe um estado neutro.

## Clocks

- A política deles é **clock de fábrica**: a v1.0 pedia GPU de 614 MHz para 2x, a v1.1 tirou todo overclock, e a v1.4 usa o perfil oficial do portátil.
- **Perfis do `apm`** no modo Normal (portátil): `0x92220007` = CPU 1020 / GPU 307,2 / memória 1331 (o padrão); `0x92220008` = CPU 1020 / GPU 460,8 / memória 1331. `apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, 0x92220008)`; na saída volta ao `0x92220007`.
- **Por que o `apm`:** com o `clkrst` sozinho, o sistema reaplicava o perfil dele e derrubava a GPU de volta a 307 MHz em poucos segundos. Com o perfil pedido pelo `apm`, o sistema passa a reaplicar o perfil novo.
- **Reforço:** a cada 15 quadros (~0,25 s), só no portátil, `clkrstGetClockRate(PcvModuleId_GPU)`; abaixo de 460,8 MHz, `clkrstSetClockRate` e conta (log nas 3 primeiras e a cada 100). O valor anterior é guardado e devolvido ao sair.
- **Na base** não mexe: o sistema já dá GPU 768 e memória 1600. `appletGetOperationMode() == AppletOperationMode_Console`.
- **`ApmCpuBoostMode_FastLoad`** sobe a CPU para 1785 MHz e **derruba a GPU para 76,8 MHz**. Serve só para carregamento sem GPU.
- `clkrstExit` é contado por referência: não derruba uma sessão aberta por outro uso.
- Funções: `apm_perfil`, `gpu_720p`, `gpu_rate`, `gpu_set`, `gpu_restaurar`, `log_clocks` (`nx_platform.cpp`), chamadas a cada quadro por `game_options_tick`.

## Applet, HOME e base

- `appletLockExit()` no início: o HOME não mata o processo antes de o jogo gravar. `appletUnlockExit()` no `hard_exit`.
- `appletSetFocusHandlingMode(AppletFocusHandlingMode_NoSuspend)`: com o menu HOME aberto, o jogo continua rodando.
- `appletMainLoop()` é chamado a cada `pump()` da janela; quando devolve falso, o porte marca a saída.
- **Encaixar e desencaixar:** o `pump()` compara `appletGetOperationMode()` e, se mudou, refaz a swapchain (`nwindowSetDimensions` 1280x720 ou 1920x1080). A resolução interna troca entre `resolution_switch=` e `resolution_docked=`, conferida a cada 30 quadros.

## Saídas e falhas

- **Erro 2168-0001 ao sair.** `abort`, `exit` e exceção C++ sem `catch` voltam ao hbloader, que descarrega o NRO com as outras threads ainda rodando. A próxima que acorda cai em código desmapeado (Instruction Abort) e nem o tratador de exceções roda.
- **Correção:** `std::set_terminate` (relança para pegar o `what()`), `std::signal(SIGABRT, ...)` e `std::atexit(...)` levam a `hard_exit`. O `hard_exit` usa um `once` atômico (a segunda thread que chega dorme para sempre), grava o motivo, restaura GPU e `apm`, faz `log_flush` e `fflush(nullptr)`, chama `fsdevUnmountAll` (grava saves) e `appletUnlockExit`, e termina com **`svcExitProcess()`**, sem destrutores estáticos.
  - Com `std::exit`, os destrutores estáticos derrubavam o Vulkan por baixo das threads do jogo, do som e da gravação, e o fechamento pelo HOME travava. O kernel libera GPU, som e serviços sozinho.
- **Tratador de exceções:** `__nx_exception_stack[0x8000]` (alinhado a 16) + `__nx_exception_stack_size` + `__libnx_exception_handler(ThreadExceptionDump *)`. Grava `logs/crash.txt` com `error_desc`, PC e LR (absolutos e **relativos a `main`**, para achar no `.map`), FAR e x0–x28. Se o FAR cai na janela do guest, grava também o **endereço do Vita** (`far − base`). Depois `svcExitProcess`.

## Log

- Travava 50–90 ms a cada 10 s: cada `fflush` era uma escrita no SD feita pela thread do jogo.
- Agora o `logf` só faz `memcpy` num buffer estático de 256 KB sob uma trava; uma thread nativa (`threadCreate`, prioridade 0x3B) grava a cada 1 s com `fwrite` + `fflush` + `fsync`. Buffer cheio conta as linhas perdidas. Só tipos sem construtor nos globais, porque o `logf` pode rodar antes dos construtores estáticos. Antes de a thread existir, grava direto.
- `stderr` (mensagens do Mesa) vai para `logs/mesa.txt` com `freopen` + `setvbuf(_IOFBF, 64 KB)`.
- **Trace dos primeiros quadros:** os 3 primeiros presents logam cada passo. Mostra onde o boot para, sem log verboso permanente.

## Perfilador e vigia

- **Perfilador:** a cada 4 ms, `svcSetThreadActivity(h, ThreadActivity_Paused)` → `svcGetThreadContext3` → `ThreadActivity_Runnable`, sobre `main`, `Render` e `gravacao vk` (handles registrados por nome).
  - **Quem espera por quem:** se o PC está dentro de `svcWaitProcessWideKeyAtomic`, `svcArbitrateLock` ou `svcWaitSynchronization` (comparando com o endereço dessas funções, numa janela de −4 a +0x40), ele varre até 8 KB da pilha (limitada por `svcQueryMemory(sp)`) e guarda os 6 primeiros valores que caem no `.text` como "chave de espera".
  - A cada 10 s, os 12 PCs mais vistos por thread no log e `logs/perfil_<jogo>.txt` com `pc`, `lr` e `espera`, em offsets de `main` (resolva com `aarch64-none-elf-nm -n` ou o `.map`). Ligado por padrão; `VITART_NX_PROF=0` desliga.
- **Vigia:** uma thread a cada 2 s (depois do quadro 250) registra o quadro atual, a E/S e os pipelines novos. Parado há 2 s: lista as operações de SD pendentes. Há 6 s e há 30 s: pausa cada thread conhecida, grava PC e LR relativos a `main`, segue a cadeia de frame pointers (16 níveis) e varre 16 KB de pilha atrás de endereços de código.
- **Travadinhas:** quadro acima de 40 ms vai para o log com texturas e pipelines novos; resumo a cada 10 s, com o tempo de CPU por etapa (índices, atributos, estado e texturas, espera da GPU, gravação).
- **Tempo do jogo contra o relógio:** a soma do `dt` do jogo dividida pelo tempo real. Abaixo de 1 é câmera lenta por VSync.

## Menu dentro do jogo (R + Plus)

- `nxmenu::update()` roda na thread que apresenta, com um `PadState` próprio.
- **Pausa sem mexer no jogo:** com o menu aberto, o `present()` não retorna. Ele repete o último quadro num laço (`svcSleepThread(4 ms)` → `update` → reapresenta) até o menu fechar. A thread `Render` fica presa ali, e o jogo para sozinho na próxima sincronização com ela.
- **Desenho na CPU:** o painel é um buffer BGRA redesenhado só quando muda, com FreeType sobre a fonte compartilhada do sistema (`plGetSharedFontByType`). Na apresentação, depois da imagem do jogo, ele é copiado para a imagem da swapchain. Escala por `altura/720` (720p no portátil, 1080p na TV).
- **Opções:** as gráficas valem na hora; o resto vira um pedido atômico aplicado no próximo `game_options_tick` (thread do jogo). Ações perigosas (sair, diagnóstico de GPU) pedem confirmação. Itens sem suporte aparecem como "Indisponível".

## Opções

- `data/vitart_options.ini`, lido no primeiro quadro. Ao gravar, as chaves conhecidas são regravadas e **as linhas de outros donos (launcher, ferramentas do PC) são mantidas**.
- Chave nova quando o significado muda no Switch (`resolution_switch=`; o `resolution=` do PC é ignorado).
- **Migração única:** uma flag no ini (`nx_gow2_30fps_v1=1`) aplica um perfil (30 fps, VSync, 720p) uma vez e depois deixa o usuário mudar.
- Chaves de teste sem recompilar: `nvk_debug.txt` vira `NVK_DEBUG`; `dk_tile=`, `dk_depth=`, `dk_blit3d=`, `dk_gpu_diag=`.

## Shims

- `nx_compat.h` (forçado com `-include`): `_stricmp`, `_strnicmp`, `_fseeki64` → `fseeko`, `_ftelli64` → `ftello`, `gmtime_s`/`localtime_s` sobre as versões `_r`, `timegm` pelo algoritmo civil.
- `shim/windows.h` mínimo: tipos, `Sleep` → `svcSleepThread`, `GetTickCount64` por `armGetSystemTick`, `VirtualQuery` por `svcQueryMemory`, `GetAsyncKeyState` → 0. `shim/io.h` (`_open`, `_read`, `_lseeki64` → POSIX). `dlfcn.h` e `mmsystem.h` vazios: o Volk recebe o `vk_icdGetInstanceProcAddr` do NVK ligado estático.
- `posix_nx.c`: `posix_memalign`, `sysconf` (página 0x1000, 3 núcleos, memória por `svcGetInfo`), `getuid` e companhia → 0, `getpwuid_r` → ENOENT, `flock` → 0, `pthread_sigmask` no-op, `fstatat` (só caminho absoluto), `pread`/`pwrite`, `regcomp`/`regexec` que nunca casam (o Mesa só usa em filtros de depuração).
- **NVK:** `MESA_SHADER_CACHE_DISABLE=true`, `MESA_GLSL_CACHE_DISABLE=true` e `NVK_I_WANT_A_BROKEN_VULKAN_DRIVER=1`. Sem esta última, o NVK não expõe o GM20B e `vkEnumeratePhysicalDevices` devolve 0.

## Vídeos HD

- Trocam a **imagem** do Bink do jogo por um `.mp4` HEVC/H.264; o Bink continua com o som, o fim e o pular. Índice em `data/videos/<jogo>/index.tsv`.
- **NVDEC:** FFmpeg do devkitPro com `AV_HWDEVICE_TYPE_NVTEGRA`; o `get_format` só aceita `AV_PIX_FMT_NVTEGRA`. Pela CPU, 1080p60 não aguenta.
- **Armadilha `file:`:** o FFmpeg lê `sdmc:/...` como protocolo `sdmc` (como `http:`) e não abre. Prefixe `file:`.
- **Cópia do quadro pelo VIC** (`av_hwframe_transfer_data`): exige endereço e pitch alinhados a 256 e páginas inteiras; senão o FFmpeg cai numa cópia pela CPU. Pool próprio (`av_buffer_pool_init` com `aligned_alloc(0x1000, ...)`), pitch `(w·bps + 255) & ~255`, plano UV num offset alinhado a 4 KB.
- **NV12 → RGBA num compute shader.** A CPU só copia ~3 MB por quadro (1080p), sem conversão de cor.
- Uma thread decodifica até 4 quadros à frente; o present pede o quadro pelo contador do Bink do jogo, interpolando entre os 29,97 fps do Bink e os 60 do arquivo. Salto de mais de 90 quadros reinicia o decodificador (contador de geração atômico).

## Texturas HD

- Pack com índice (hash da textura original → PNG), carregado com `stb_image`.
- **ENOMEM ao entrar numa área com centenas de texturas novas:** uma thread (4 MB de pilha) por PNG. Agora é uma fila com 3 threads fixas. Limite de 384 MB decodificados, com descarte das menos usadas.
- Hash do conteúdo em 4 trilhas independentes de 64 bits (as multiplicações não esperam uma pela outra), combinadas no fim. Materiais PBR limitados a 2 decodificações simultâneas por semáforo.

## Ritmo de quadros

- Jogos misturam lógica por `dt` e por quadro. Menus que animam por quadro ficam limitados a 60 fps mesmo com "FPS máximo", detectados por uma palavra da memória do jogo (no menu principal do GoW I) ou pelo estado do jogo.
- No GoW II, um remendo grava qual caminho de passo o jogo tomou; com passo fixo de 1/60 s, é um quadro por vblank (senão o menu andava a meia velocidade a 30 fps).
- Uma varredura sem pausa (ícones de teclado e mouse do PC) foi desligada no Switch: tomava o núcleo da thread do present.

## Bugs corrigidos, com a causa

| Sintoma | Causa | Correção |
|---|---|---|
| Crash nas cenas em vídeo | `fsFileRead` tira do processo as páginas do buffer durante o IPC; outra thread tocava a mesma página da RAM do guest | buffer de rebote de 1 MiB por thread |
| `pthread_create` falha (12) depois de um tempo | thread destacada não devolve pilha nem objeto | pool de threads paradas |
| ENOMEM com muitas texturas HD | uma thread de 4 MB por PNG | fila + 3 threads fixas; cache de 384 MB |
| 2168-0001 ao fechar ou abortar | `abort`/`exit`/`terminate` voltam ao hbloader com threads vivas | `hard_exit` com `svcExitProcess` |
| Fechar pelo HOME travava | `std::exit` destruía estáticos sob threads vivas | `hard_exit` sem destrutores; `appletLockExit` |
| Kratos lento na diagonal | stick redondo contra stick quadrado | círculo → quadrado |
| Vídeos HD não abriam | FFmpeg lê `sdmc:` como protocolo | prefixo `file:` |
| Engasgos de som | áudio com prioridade igual ou abaixo da gravação de comandos no núcleo 2 | áudio a 0x28 |
| Travadas de 50–90 ms a cada 10 s | `fflush` no SD pela thread do jogo | log em buffer com thread |
| GPU voltava a 307 MHz | o sistema reaplica o perfil dele | perfil `0x92220008` pelo `apm` + conferência a cada 15 quadros |
| Varredura de memória derrubava o jogo | páginas não mapeadas | `VirtualQuery` por `svcQueryMemory` |
| GoW II parado no primeiro carregamento | shaders traduzidos faltando | coletar `shaders/miss` jogando |
| Mancha no rosto | `SetUniformDataF` copiava contíguo, mas um `vec3` ocupa 8 bytes alinhados por par | passo `(comps·4 + 7) & ~7` |
