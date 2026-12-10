# NSP do God of War (plano)

Ainda não gerado. O plano reaproveita o [guia/08-nsp.md](../../guia/08-nsp.md) e o `switch/tools/make_nsp.sh` do GH Classic.

## Um NSP por jogo, sem o launcher

O launcher `gow-nx.nro` abre os jogos com `envSetNextLoad`, que só existe quando um NRO roda pelo hbloader (hbmenu). Num NSP não há hbloader: o launcher não consegue abrir nada. Por isso:

| NSP | Conteúdo | program ID (proposta) |
|---|---|---|
| God of War | `gow1.elf` → `exefs/main` | `0500000047570000` (a definir) |
| God of War II | `gow2.elf` → `exefs/main` | `0500000047572000` (a definir) |

- O que se perde sem o launcher: capas, música, a tela de troféus e as opções em abas. As opções continuam no mod menu dentro do jogo (R + Plus) e no `vitart_options.ini`.
- Alternativa futura: adaptar o launcher para abrir os NSPs dos jogos (`appletRequestLaunchApplication` pelo program ID) em vez de NROs.

## NSP leve

Os dados ficam no SD, como o porte espera (`sdmc:/switch/gow-nx/`, fixo em `g_root` no `nx_platform.cpp`). O NSP leva só o executável.

- Pôr os ~4 GB no romfs exigiria trocar o `g_root` e a camada de E/S para ler de `romfs:/` e gravar saves e logs no SD. É possível (o `--wrap` de `fsFsOpenFile` já é um ponto de entrada), mas o ganho é pequeno e um NSP acima de 4 GB não passa por cartão FAT32.

## NPDM e memória

- O jogo já roda como aplicativo (`__nx_applet_type = AppletType_Default`). No NSP ele tem a memória cheia sem *title takeover*.
- `system_resource_size` múltiplo de 2 MB (0x2000000), como no GH. O deko3d e o NVK usam essa memória.
- Núcleos 0 a 2: o porte fixa `main` no 0, `Render` no 1 e a gravação no 2. Prioridades de 28 a 59 cobrem as que ele usa (0x28 a 0x2C).

## Ícone

`res/icon_gow1.jpg` e `res/icon_gow2.jpg`: o `icon0` do PKG do próprio usuário, redimensionado para 256x256 e copiado para os 16 idiomas do NACP, como no GH.
