# 09 - Desempenho e travadinhas

O que se aprendeu fazendo um recomp rodar liso no Switch. As regras e ferramentas valem para qualquer jogo. Os números de cada jogo ficam na ficha dele, por exemplo [GH Classic](../jogos/gh-classic/desempenho.md).

## Regras do Horizon que mudam tudo

- **Sem fatiamento de tempo entre threads de mesma prioridade.** Só a prioridade 0x3B, nos núcleos 0 a 2, é preemptiva. Uma thread em espera ativa segura para sempre outra de mesma prioridade no mesmo núcleo. Consequências:
  - **nada de spin lock;** use o `Mutex` da libnx;
  - **threads de tempo real** (áudio, vídeo, streaming) ganham núcleo e prioridade próprios ([04-console.md](04-console.md));
  - a **thread principal** fica sozinha no núcleo 0, e as outras usam a máscara `0x6` (núcleos 1 e 2).
- **Fixar uma thread por núcleo pode ser pior.** Duas threads pesadas que caem no mesmo núcleo dobram o tempo. Deixe cada uma preferir um núcleo, com uma máscara que permita os outros, e meça.
- **Escrita no SD é cara e trava tudo.** Escrever pouco por vez é pior: um BMP de 2,7 MB gravado linha a linha segurou o sistema de arquivos por 5 a 20 s. Monte o arquivo na memória e grave com um `fwrite`.
- **O SD alimenta o jogo.** Log, capturas, `stat` periódico e leitura do disco disputam o mesmo cartão. Tudo que não é do jogo sai do caminho dele.
- **Clock:** o próprio app sobe a CPU para 1785 MHz com `clkrstSetClockRate` no `userAppInit` e devolve na saída. Escolha primeiro o desempenho máximo; o equilíbrio com a bateria fica para depois.

## Fontes de travadinha encontradas (e as correções genéricas)

| Causa | Como apareceu | Correção | Arquivo |
|---|---|---|---|
| Leitura de imagem de disco setor por setor (`seekg` + `read` de 2 KB descarta o buffer do `filebuf`) | E/S na thread do jogo em quase todo quadro lento | cache de disco: blocos de 256 KB num LRU de 8 MB por imagem, leitura antecipada numa thread | `nx_disc_cache.cpp` |
| `malloc` do newlib (dlmalloc com trava global) | 12% da thread do jogo em `_malloc_r`/`_free_r` | alocador por classes de tamanho na frente do newlib | `nx_malloc.cpp` |
| Log com `fflush` a cada linha | escrita no SD na thread que loga | buffer de 256 KB no `stderr` e uma thread que grava a cada 2 s | `nx_log.cpp` |
| `stat` periódico de arquivo de configuração na thread do jogo | chamadas de serviço no perfil | uma thread olha o arquivo; a função do jogo só roda quando ele muda | caso de cada jogo |
| Capturas de tela de diagnóstico | picos a cada 5 s | só com um arquivo-gatilho no SD | `nx_frontend.cpp` |
| Thread de áudio sem prioridade própria | som parando | núcleo 2, prioridade 0x28 | `nx_trace.cpp` |
| O profiler despejando o arquivo na prioridade de amostragem | áudio reiniciando logo depois dos dumps | dump numa prioridade baixa, e o quadro dele não entra na conta | `nx_profile.cpp` |

### Cache de disco

`nx_disc_cache.cpp` reconhece os descritores abertos em `.iso` e `.bin`, nos wraps de `_open_r`, `_read_r`, `_lseek_r` e `_close_r`. Só entram arquivos **abertos somente para leitura e com pelo menos 32 MB**. Sem esse filtro, o save do GH (`save.bin`) foi servido pelo cache e nenhuma gravação chegava ao cartão; a extensão sozinha não identifica um disco. Para cada imagem:
- abre um descritor próprio e lê blocos de 256 KB com `lseek` + `read` sob uma trava. Funciona no SD e no romfs;
- guarda 32 blocos (8 MB) num LRU;
- mantém a posição de cada descritor do jogo no próprio cache;
- uma thread busca o bloco seguinte antes de ele ser pedido.

O `.chd` fica de fora: a libchdr já lê e guarda por hunk.

### Alocador

`nx_malloc.cpp` atende de 16 a 2048 bytes em 24 classes, numa arena de 48 MB tirada do próprio newlib (`__real__memalign_r`), dividida em runs de 64 KB. Cada classe tem uma lista livre sob um `Mutex` da libnx. O resto vai para o dlmalloc.

**Armadilha:** o `realloc`, o `calloc` e o `memalign` do newlib chamam `_malloc_r` de outro objeto, ou seja, pelo wrap. Se receberem um bloco da arena, tratam-no como chunk do dlmalloc e corrompem o heap. Embrulhe os seis: `_malloc_r`, `_free_r`, `_realloc_r`, `_calloc_r`, `_memalign_r` e `_malloc_usable_size_r`.

### Ritmo de quadros

- Se o jogo conta o tempo pelos ciclos do console original, um vblank mais longo produz menos quadros do **mesmo** jogo. Isso permite cravar 30 fps sem acelerar nem desacelerar a jogabilidade.
- Abaixo de 31 fps, use intervalo de swap 2 (cada quadro fica dois refreshes na tela).
- Meça quantos presents repetiram o quadro anterior e quantos quadros do jogo foram pulados. É o número que o jogador sente.

## Instrumentação: uma rodada só

Uma rodada no console é cara: copiar, abrir, jogar uma música, ler o log. Ponha toda a medida no mesmo build, em vez de uma suspeita por rodada.

| Linha no log | O que mostra | Onde |
|---|---|---|
| `[pace]` por segundo | presents, quadros novos, repetidos, pulados; tempo médio e pior de GPU por etapa | frontend |
| `[hitch] host` | laço da thread principal acima de 45 ms, por etapa (fence, acquire, espera do quadro, gravação, envio), com a E/S e as travas desse quadro | frontend |
| `[hitch] game` | quadro do jogo acima de 45 ms, com E/S e travas, e as pilhas desse quadro num arquivo próprio | `nx_profile.cpp` |
| `[diag]` por segundo | `_read_r`, `_write_r`, `_open_r`, `_stat_r` por tipo de thread (chamadas, KB, tempo, pior); a abertura mais lenta, com o caminho; a trava mais lenta, com quem chamou; o cache de disco; a arena do alocador. A cada 5 s, clocks e temperatura do SoC | `nx_diag.cpp` |
| tempo de GPU | `dkCmdBufReportCounter(DkCounter_Timestamp)` entre as etapas do quadro, lido depois da fence do slot (16 bytes por relatório, em ns) | frontend e renderer |
| uso de núcleo por thread | `svcGetInfo(InfoType_ThreadTickCount, handle, UINT64_MAX)` sobre `armGetSystemTick`, por segundo | `nx_threads.cpp` |

Notas:
- Para medir travas, conte o `pthread_mutex_lock` só quando o `trylock` falha. Assim o custo fica só na contenção.
- Temperatura: `tsOpenSession(TsDeviceCode_LocationInternal)` + `tsSessionGetTemperature` a partir do firmware 10, com `tsGetTemperature` como alternativa.

### Profiler por amostragem

`switch/src/nx_profile.cpp`, ligado só se existir `profile.on` na pasta de dados. Ele roda no núcleo 2, com prioridade 0x20, e a cada 1 ms, para cada thread observada:
1. pausa a thread (`svcSetThreadActivity(..., ThreadActivity_Paused)`);
2. lê os registradores (`svcGetThreadContext3`);
3. sobe a cadeia de frame pointers;
4. solta a thread.

O mapa de contagens só é atualizado depois de soltar a thread, para não travar num lock que ela esteja segurando (o do `malloc`, por exemplo).

- **Precisa de `-fno-omit-frame-pointer`.** Sem ele, o GCC do AArch64 usa o x29 como registrador comum.
- **Saída:** a cada 30 s grava `profile/NNN.txt` com linhas `contagem pc chamador...`, em offsets do `.text`.
- **Dar nome:** `switch/tools/profile_report.sh` resolve os offsets com `aarch64-none-elf-addr2line -f -C -e <elf>`. Ponha o `devkitA64/bin` no PATH.
- **Quanto tempo é espera:** a espera em `svcWaitProcessWideKeyAtomic` na thread do jogo é o agendador ocioso até o próximo vblank. É folga, não custo.
