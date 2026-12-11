# 08 - NSP

O mesmo ELF do NRO vira um título instalável. Como aplicativo, ele já tem a memória cheia, sem *title takeover*, e ganha ícone próprio na tela inicial. Tudo aqui vale para qualquer jogo. Os IDs, nomes e edições de cada um ficam na ficha dele, por exemplo [GH Classic](../jogos/gh-classic/nsp.md).

## Dois formatos para quem clona

| | NRO (ferramenta) | NSP leve | NSP completo |
|---|---|---|---|
| Para quê | testar builds rápido | jogar, com os discos no SD | jogar, com o disco dentro do pacote |
| Tamanho | o programa (~100 MB) | o programa comprimido (~45 MB) | programa + discos (GB) |
| Precisa de | hbmenu em title takeover | `prod.keys`, hacBrewPack, sigpatches | o mesmo, mais as imagens de disco em `ISOS/` |

**Armadilha: launcher que encadeia NROs.** Um NRO pode passar a vez a outro com `envSetNextLoad(caminho, "\"caminho\"")` e sair do `main`: o hbloader carrega o próximo (é como o launcher do God of War abre cada jogo). Num NSP não há hbloader: `envHasNextLoad()` é falso e nada é carregado. Num NSP, cada jogo é um título próprio (o nosso modelo de edições), ou um seletor dentro do mesmo executável, ou um launcher que abre outro título instalado pelo program ID (`appletRequestLaunchApplication`, não testado aqui).

## Partes (`switch/tools/make_nsp.sh`)

| Parte | Como sai |
|---|---|
| `exefs/main` | `elf2nso <jogo>.elf` |
| `exefs/main.npdm` | `npdmtool switch/nsp/<jogo>.json` |
| `control/control.nacp` | `nacptool --create "<nome>" "<autor>" "<versão>" ... --titleid=0x<id>` |
| `control/icon_<Idioma>.dat` | JPEG 256x256, uma cópia por idioma (16) |
| `romfs/` | os discos e a edição, no NSP completo; só um leia-me no leve (o hacBrewPack exige um romfs) |

### NPDM: o que um aplicativo precisa

O JSON do `npdmtool` (modelo em `switch/nsp/ghclassic.json`):
- `pool_partition` 0 (aplicativo), `address_space_type` 3 (39 bits), `application_type` 1;
- núcleos 0 a 2, prioridades de 28 a 59, pilha principal de 4 MB;
- `system_resource_size` **múltiplo de 2 MB**: 0x2000000 (32 MB) serve. O deko3d usa essa memória.

**Armadilhas:**
- O `npdmtool` atual lê `program_id`, `program_id_range_min` e `program_id_range_max`. O template de sysmodule do devkitPro ainda usa `title_id*`, que é ignorado em silêncio, e o NPDM sai com ID zero. Confira o ID em little-endian no `main.npdm` com `od`.
- **Erro 2009-0082 ao abrir, sem log nem crash report:** é o loader (módulo 2009) recusando o processo com `ldr::ResultInvalidSize`. Ele só dá esse erro quando o `system_resource_size` não é múltiplo de `os::MemoryBlockUnitSize` (2 MB) (`ldr_process_creation.cpp`, Atmosphère). O 0x1900000 que aparece em guias dá 12,5 blocos. O código aparece em `sd:/atmosphere/erpt_reports/` ([04-console.md](04-console.md)).

### IDs

Use um ID de **aplicativo**, `0100xxxxxxxxx000`. A faixa `05…`, comum em homebrew, também instala e abre, mas o *title takeover* do Atmosphère (segurar R ao abrir para cair no hbmenu com a memória cheia) só vale para `0100…`. Para não colidir com um jogo real, monte o meio com algo do projeto: o GH Classic usa `01004748C1A5x000` ("GH" = `4748`, `C1A5` = "classic"). Termine em `000` (aplicativo base) e espace os títulos em `0x2000`, porque a atualização de um ocupa `+0x800` e os DLCs `+0x1000…`. Dê um ID por jogo e por edição. Coloque a faixa inteira em `program_id_range_min/_max` do NPDM. Se a pasta de dados vier da edição, e não do ID, trocar o ID não perde save; o título antigo é desinstalado à parte.

## Chaves e assinatura

- **`prod.keys`:** sai do próprio console com o Lockpick_RCM (fica em `sd:/switch/prod.keys`). Copie para `%USERPROFILE%\.switch\prod.keys` ou passe `-DGHC_PROD_KEYS=<arquivo>`. Nunca entra no repositório.
- **Para que servem:** as chaves **criptografam** as NCAs do jeito que o console espera. A **assinatura** usa uma chave privada da Nintendo, que ninguém tem. O hacBrewPack assina com uma chave própria, e o DBI mostra "fake signature". Qualquer NSP caseiro aparece assim.
- **Sigpatches:** desligam essa conferência no Atmosphère. Sem eles, ou desatualizados para o firmware, o DBI recusa instalar ou o título não abre.

## hacBrewPack

O repositório original (The-4n) saiu do GitHub. O código está no fork XITRIX, que foi revisto antes de adotar: sem rede, sem `system()`, e ele só apaga a própria `hacbrewpack_temp`.

Uma vez só: `sh switch/tools/get_hacbrewpack.sh`. O script:
1. instala `gcc` e `make` pelo pacman do MSYS2 do devkitPro, se faltarem;
2. clona o fork no commit fixo `745b16e` em `tools/hacbrewpack-src` (ignorado pelo git);
3. compila.

O `.exe` depende de `msys-2.0.dll`, então roda do bash do MSYS2.

**Armadilhas:**
- O `--noconfirm` de guias antigos não existe nesse fork.
- O CMake do MSYS2 estraga `$ENV{USERPROFILE}`, então quem acha o caminho padrão das chaves é o script, com `cygpath -u`.
- Quando falta o ELF, as chaves ou o hacBrewPack, o alvo falha dizendo o que fazer, em português.

## NSP completo: o disco dentro do pacote

A técnica não toca no upstream e serve para qualquer jogo que leia a imagem de disco de uma pasta.

1. **Os discos vão no romfs.** O `make_nsp.sh` monta o romfs com hardlinks das imagens de `ISOS/` (zero cópia) e os apaga depois. O hacBrewPack copia o romfs em blocos de 100 MB, então aguenta discos de vários GB.
2. **O jogo acha os discos.**
   - No Switch, o `SDL_GetBasePath()` é `romfs:/`.
   - Se o upstream procura os discos ao lado do executável (uma instalação "portátil"), basta pôr a pasta certa no romfs.
   - Se não procura, use um `--wrap` na função que devolve a pasta dos discos.
3. **A edição.** Um `romfs:/edition.txt` diz qual jogo é aquele NSP. `nx_startup.cpp` lê o arquivo antes do `main` (`romfsInit()` no `userAppInit`) e muda a pasta de trabalho para uma pasta própria no SD.
4. **Os dados não vão para o romfs.** O romfs é só leitura, e uma instalação "portátil" gravaria saves e configurações ao lado do executável. Redirecione:
   - pelo argumento de linha de comando do próprio upstream, se houver (`--wrap=main` acrescenta o argumento);
   - ou por um `--wrap` na função que devolve a pasta de dados.

   **Armadilha:** o `--wrap` só pega chamadas **entre arquivos objeto**. Uma função chamada dentro do próprio arquivo onde foi definida escapa do wrap. Prefira o argumento de `main`.
5. **O cache de disco funciona no romfs:** ele lê pelo mesmo dispositivo do arquivo ([09-desempenho.md](09-desempenho.md)).

Gere os NSPs completos com `ninja -j1`. Cada um tem gigabytes, e os temporários do hacBrewPack se acumulam se rodarem em paralelo. Antes, confira o espaço livre: cada NSP ocupa mais ou menos o tamanho dos discos.

## Ícones

`sh switch/tools/get_icons.sh` (opcional) gera os ícones em `tools/art/`, que o git ignora:
- **De onde vem a arte:** as capas vêm do acervo `libretro-thumbnails` do console (`Named_Boxarts`). Os nomes são os do Redump, os mesmos das imagens de disco.
- **Recorte:** cada capa é recortada num quadrado, por jogo, e vira JPEG 256x256 com `System.Drawing`, pelo `powershell.exe`. Não precisa de ferramenta extra. Confira cada recorte olhando a imagem: o logo muda de lugar de capa para capa.
- **Por idioma:** o `make_nsp.sh` copia o ícone para os 16 idiomas do NACP, porque a tela inicial mostra o do idioma do sistema. Sem `tools/art/`, ele usa o ícone padrão da libnx.
- **Fora do repositório:** a arte é dos jogos e nunca entra no repositório.

### Configurações da primeira execução

Uma edição usa uma pasta de dados nova, então o upstream grava os padrões dele, que são os do PC (60 fps, por exemplo). Na primeira execução, o `nx_startup.cpp` copia o `settings.ini` da pasta compartilhada (`/switch/<jogo>`), se houver, para a pasta da edição. Depois disso, cada edição mantém o seu.

Caminhos de diagnóstico (`profile.on`, `shots.on`, `profile/`, `shots/`) são relativos à pasta de trabalho, ou seja, à pasta da edição. Um caminho fixo para a pasta do NRO faria todas as edições ligarem o profiler por causa de um arquivo esquecido lá.
