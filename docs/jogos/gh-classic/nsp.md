# GH Classic: NSP e edições

Técnica geral (NPDM, chaves, hacBrewPack, disco no romfs, ícones) em [guia/08-nsp.md](../../guia/08-nsp.md).

## Pacotes

| Arquivo | Alvo | ID | Nome | Discos no romfs | Dados no SD |
|---|---|---|---|---|---|
| `GHClassic.nsp` (45 MB) | `ghclassic_nsp` | 01004748C1A50000 | GH Classic | nenhum: lê de `PUT_DISC_HERE` | `/switch/ghclassic` |
| `GHClassic-GH2.nsp` (4,4 GB) | `ghclassic_nsp_gh2` | 01004748C1A52000 | GH Classic: Guitar Hero II | GH II | `/switch/ghclassic-gh2` |
| `GHClassic-GH1.nsp` (6,6 GB) | `ghclassic_nsp_gh1` | 01004748C1A54000 | GH Classic: Guitar Hero | GH II + GH1 | `/switch/ghclassic-gh1` |
| `GHClassic-GH80s.nsp` (6,2 GB) | `ghclassic_nsp_gh80s` | 01004748C1A56000 | GH Classic: Rocks the 80s | GH II + 80s | `/switch/ghclassic-gh80s` |

- **Os IDs:** `4748` é "GH" em ASCII e `C1A5` lembra "classic"; ID de aplicativo (`0100…`) para o takeover do hbmenu funcionar a partir deles. Até 2026-12-11 eram `050000004748x000`: quem instalou esses desinstala à parte, os saves ficam no SD.
- **O GH II vai em todas** porque é ele que roda; o GH1 e o 80s entram como conteúdo por cima dele (`content/games.h`).
- **De onde vêm os discos:** o `make_nsp.sh` procura pelo nome em `ISOS/`. As variáveis `GHC_DISC_*` trocam o caminho.

## Como o GH acha os discos e grava os dados

- **Discos:** o upstream trata `PUT_DISC_HERE` ao lado do executável como instalação portátil (`disc::portable`). No Switch, o executável é `romfs:/`, então os discos vão em `romfs:/PUT_DISC_HERE/`.
- **Pasta de dados:** o upstream aceita `--data <pasta>` (`settings::useDataDir`). `nx_edition.cpp` embrulha `main` e acrescenta o argumento com a pasta da edição.
  - Interceptar `settings::userDataPath` não bastou: a primeira chamada vem de dentro do `settings.cpp`, e o wrap não a pega.
- **Tema:** `--wrap=_ZN3gh24save8lastGameB5cxx11Ev` responde com o jogo da edição. O boot (`campaigns.cpp`) abre nos menus dele.

## Ícones

`get_icons.sh` baixa as capas USA do `libretro-thumbnails/Sony_-_PlayStation_2`. As capas têm 512 de largura e cerca de 726 de altura; os recortes, em `x y lado`, são:

| Edição | Recorte | Por quê |
|---|---|---|
| gh2 | `0 85 512` | logo e os dois guitarristas, abaixo da faixa "PlayStation 2" |
| gh1 | `68 216 444` | o logo fica embaixo; o recorte desce e evita a etiqueta da ESRB |
| gh80s | `0 85 512` | logo "Encore – Rocks the 80s" |
| leve | `assets/icon.png` do upstream inteiro | a arte do GH Classic |

## Histórico

- **Primeira geração:** os três completos deram **2009-0082** ao abrir. O `system_resource_size` era 0x1900000, e o valor precisa ser múltiplo de 2 MB. Foi corrigido para 0x2000000 ([guia/08-nsp.md](../../guia/08-nsp.md)).
- **Segunda geração:** os completos abriam e fechavam em 0,6 s. O disco em `romfs:/PUT_DISC_HERE` passava no `disc::find` e no `bootElf`, mas o `setIoPaths` do runtime o transformava em `/switch/ghclassic-gh80s/romfs:/...`, e o upstream saía com "could not open". O `--wrap` do `std::filesystem::absolute` corrigiu ([guia/06-runtime.md](../../guia/06-runtime.md), problema 7). A thread de capturas sem `join` derrubava o processo na saída e escondia a mensagem.
- **Terceira geração:** o GH 80s abriu e chegou aos menus, mas o save não gravava (`[save] could not write .../save.bin`). O jogo entrava em laços de "retry" e "perfil duplicado", e a seleção de personagem ficou preta. A causa era o cache de disco, que servia o `save.bin` como se fosse imagem de disco; agora ele só aceita arquivo somente leitura e com 32 MB ou mais. Na mesma rodada:
  - o profiler estava ligado em todas as edições, por um `profile.on` esquecido em `/switch/ghclassic`;
  - a edição começava com as configurações do PC (60 fps) em vez das do jogador.
