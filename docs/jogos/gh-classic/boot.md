# GH Classic: primeiro boot e ajustes do jogo

Os problemas gerais do primeiro boot (caminhos `sdmc:`, `rename` no FAT, `pthread_detach`, sse2neon) estão em [guia/06-runtime.md](../../guia/06-runtime.md). Aqui fica só o que foi do GH.

## Onde o boot passa o tempo

Depois da correção dos registradores (2026-12-09):
- O boot chega a `bootup_load` em ~19 s, passa por `bootup_create_save` e `cut_scene_screen` e para em `guitar_help_screen`, que roda a 59,9 fps com ~21 draws por quadro.
- O `bootup_load` levava **~55 s** a 1020 MHz. As amostras de PC caíam quase todas em `yylex`, `yy_get_next_buffer` e `yy_get_previous_state` (o lexer flex do GH2) e em `BufStream::ReadImpl`.
  - **Causa:** o GH2 interpreta os ~520 KB de scripts DTA em texto que o GH Classic embute (`build/nx/dta/dta.h`). No PC isso é rápido; o código recompilado no Switch, não.
  - **Primeira medida:** a CPU a 1785 MHz (`nx_startup.cpp`).
  - **Próximas opções:** pré-compilar as DTAs em `.dtb` no build (o upstream já lê `.dtb`, `src/formats/dtb.cpp`) ou um parser nativo no lugar do lexer do guest.
- As esperas de ~33 ms do rastreio (`[nx] waiter`) eram do próprio frontend (`frames().latest(shown, 2 * period)`), não do agendador.
- Hoje o boot leva cerca de 45 s até o jogo animar. A tela de carregamento cobre esse tempo ([guia/07-renderer.md](../../guia/07-renderer.md)).

## Controles

- **O jogo identifica controles por GUID + path** (`host/device_id.h`). Com o SDL3 do Switch, os 8 npads pareciam um só ([guia/04-console.md](../../guia/04-console.md)).
- **Troca A/B e X/Y:** o GH usa o botão de baixo (`SOUTH`) como o A do 360 para confirmar. Com a troca no mapeamento do SDL, A confirma e B volta, como os ícones do jogo mostram.
- **`gh2::input::ownsControllers`:** a cada meio segundo, abria e fazia `stat` de `tmp/GHClassic.controllers`. O arquivo existe para duas janelas do jogo no mesmo PC. No SD, isso levou até 35 ms na thread principal.
  - **Correção:** `--wrap=_ZN3gh25input15ownsControllersEv`, que devolve `true` (`nx_joystick.c`).

## Configuração relida a cada quadro

`settings::rereadGraphics` roda no fim de **todo quadro** para ver se o `settings.ini` mudou, com um `stat` no SD na thread do jogo. No perfil, isso era quase todas as chamadas de serviço dela.

**Correção:** `switch/src/nx_settings_watch.cpp` embrulha `_ZN3gh28settings14rereadGraphicsEv`. Uma thread própria olha o arquivo a cada 2 s, e a função do upstream só roda quando ele muda.

## Configuração recomendada no `settings.ini`

- `frame_rate_cap = 30`: no Switch, define o vblank (33,4 ms). O GH conta o tempo de jogo por ciclos do PS2 (`frame_step.cpp`), então a jogabilidade não muda.
- `strum_limit = false`: com ele ligado, o limite de palhetadas do PS2 depende da taxa de quadros.
