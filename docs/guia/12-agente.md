# 12 - nxagent: o console controlado pelo PC

O `nxagent` é um sysmodule que sobe com o Atmosphère. Ele atende na porta TCP **6200** e, se ligado, no cabo USB. Toda conexão começa com um login por chave. Com o cliente `nxagent/nxagent.py`, o PC (ou um agente como o Claude Code) testa um porte sem ninguém mexer no console. Ele vale para qualquer jogo.

| Quero... | Comando (`py nxagent/nxagent.py ...`) |
|---|---|
| saber se o console e o agente estão no ar | `info` |
| rodar um NRO com a memória cheia e ver o stdout | `run -s --seconds 60 build/nx/jogo.nro` |
| instalar, abrir e desinstalar um NSP | `install x.nsp`, `launch`, `uninstall <id>` |
| ver a tela | `shot tela.jpg` |
| apertar botões | `press A`, `press R+A`, `hold R`, `hold` |
| ler um log | `get /switch/jogo/jogo.log -`, `tail /switch/jogo/jogo.log` |
| mandar ou buscar um arquivo | `put local /pasta/`, `get /caminho local` |
| fechar o jogo aberto | `close` |
| ver por que travou | [receita abaixo](#receitas) |
| atualizar o agente | `update` (reinicia só o agente, sem reboot) |
| usar o cabo em vez da rede | `--usb` antes de qualquer comando |

## Antes de usar

- **Endereço e chave:** `nxagent/host.txt` (IP do console) e `nxagent/key.txt` (chave de login, 64 hex). Os dois ficam fora do git. Também valem `--host`, `NXAGENT_HOST` e `NXAGENT_KEY`. **Nunca imprima a chave** em log ou terminal.
- **Git Bash:** rode com `MSYS_NO_PATHCONV=1`. Sem isso, `/switch/...` vira `C:/Program Files/Git/switch/...`. A alternativa é escrever `sdmc:/switch/...`.
- **Não teste portas com connect e close:**
  - na 6200, cada teste conta como login errado, e 5 seguidos bloqueiam o PC por 5 minutos;
  - na 28280, um teste mata o servidor nxlink do sphaira.

  Use `info`.
- **Reboot:** no Mariko deste projeto, o console não volta sozinho para o Atmosphère depois de um reboot remoto. Peça para a pessoa antes. Quase nunca é preciso: o `update` e o `restart` trocam o agente sem reboot.

## Instalação e atualização

```sh
# build (bash do devkitPro, docs/guia/01-ambiente.md)
cmake -S nxagent/sysmodule -B build/nxagent -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build/nxagent          # -> build/nxagent/nxagent.nsp
cmake -S nxagent/restart -B build/nxagent-restart -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build/nxagent-restart  # -> nxagent-restart.nro, usado pelo update

echo <ip-do-console> > nxagent/host.txt
py nxagent/nxagent.py bootstrap      # 1a vez: agente + chave nova, pelo FTP do DBI (porta 5000)
# a pessoa reinicia o console uma vez
py nxagent/nxagent.py update         # daí em diante: envia a build e reinicia só o agente
```

| No SD | O que é |
|---|---|
| `atmosphere/contents/4200000000004E58/exefs.nsp` + `flags/boot2.flag` | o agente |
| `config/nxagent/key` | a chave de login (a mesma do `nxagent/key.txt`) |
| `config/nxagent/allow` | opcional: endereços e redes que podem conectar |
| `config/nxagent/usb.flag` | existe = USB ligado no boot |
| `config/nxagent/agent.log` | log do agente; começa vazio a cada boot |

Para remover, apague a pasta do `contents` e a `config/nxagent`.

**Reiniciar só o agente** (`update` ou `restart`):
1. O cliente faz o takeover e solta o controle virtual (`DETACH`).
2. Manda o `nxagent-restart.nro` pelo netloader.
3. O NRO encerra o agente (`pmshellTerminateProgram`) e sobe de novo o ExeFS do SD (`pmshellLaunchProgram` com `NcmStorageId_None`).
4. O cliente fecha o menu que ficou aberto.

O agente fica ~150 ms fora do ar.

## Comandos

| Comando | O que faz |
|---|---|
| `info` | versão do agente, do HOS e do Atmosphère, emuMMC, aplicativo aberto, memória do agente |
| `ls`, `stat`, `get`, `put`, `rm`, `mkdir`, `mv`, `df` | arquivos. Caminho sem dispositivo é do SD. `put x /pasta/` mantém o nome; o `put` cria as pastas e grava num `.nxpart` que só vira o arquivo no fim. O `rm` de pasta é recursivo |
| `get <arq> -`, `get --offset N`, `tail <arq>` | lê para o stdout; a partir de um ponto; acompanha um arquivo que cresce |
| `mount user\|system\|safe\|prodinfof`, `umount` | monta uma partição da NAND como `user:/` etc. Escreve de verdade (no emuMMC, se o boot for dele) |
| `ps`, `app` | processos (pid, program id) e o aplicativo aberto |
| `close` | fecha o aplicativo como uma pessoa: HOME, X, A |
| `killapp`, `kill <pid>` | encerra à força. Com o aplicativo, o sistema mostra "o software foi fechado porque ocorreu um erro" |
| `apps` | títulos instalados: id, versão, nome, publicadora |
| `install arq.nsp [--nand]` | instala um NSP em fluxo: nada passa pelo SD, então um NSP acima de 4 GB serve |
| `installfile /caminho.nsp` | instala um NSP que já está no SD |
| `uninstall <id>` | desinstala (`nsDeleteApplicationCompletely`) |
| `launch [--right N] [--title ID]` | abre o ícone da tela inicial (o primeiro é o último instalado ou jogado) e confirma o usuário; com `--title`, calcula a posição pela lista `apps`, que no firmware 22.1.0 sai na ordem da tela inicial, e passa pela grade "Todos os softwares" do 9º título em diante (8 ícones na fileira, 6 colunas na grade). Não abre outros títulos no caminho e recusa se já houver um aberto. Antes de qualquer A, confere na captura de tela que o cursor está no primeiro ícone (precisa do Pillow) |
| `takeover` | abre o menu de homebrew como aplicativo (segura R e confirma no primeiro ícone); só aceita títulos `0100…`, os únicos em que o Atmosphère faz o takeover |
| `run [-s] [--seconds N] [-p /caminho] arq.nro [args]` | takeover + envio do NRO pelo protocolo do nxlink. Com `-s`, o stdout do NRO volta para o terminal |
| `press <botões> [--ms N]`, `hold [botões]`, `stick L\|R x y`, `detach` | controle virtual. Botões: A B X Y L R ZL ZR PLUS MINUS UP DOWN LEFT RIGHT HOME CAPTURE LSTICK RSTICK; juntos com `+` |
| `shot [arq.jpg]` | tela em JPEG 1280x720 |
| `update [--no-restart] [--reboot]`, `restart` | envia a build do agente e o reinicia; só reinicia |
| `rekey` | chave nova: grava no console, troca a do PC (a velha fica em `key.txt.old`) e reinicia o agente |
| `allow show\|set <ip\|rede>...\|clear` | quem pode conectar. O `set` recusa uma lista que deixe este PC de fora (`--force` para forçar) |
| `usb on\|off\|status`, `--usb` | transporte USB; `--usb` antes do comando fala pelo cabo |
| `reboot`, `shutdown` | energia (`bpc`); veja "Antes de usar" |

## Receitas

**Testar um NRO do porte:**
```sh
py nxagent/nxagent.py run -s --seconds 60 build/nx/ghclassic.nro   # abre e mostra o stdout
py nxagent/nxagent.py press A; py nxagent/nxagent.py shot tela.jpg # navega e confere
py nxagent/nxagent.py get /switch/ghclassic/ghclassic.log -        # log completo
py nxagent/nxagent.py close
```

**Testar um NSP do porte:**
```sh
py nxagent/nxagent.py install build/nsp/GHClassic-GH2.nsp   # 2 a 4 MB/s na rede, ~6 no cabo (--usb)
py nxagent/nxagent.py launch                                  # o recém-instalado é o primeiro ícone
py nxagent/nxagent.py shot tela.jpg
py nxagent/nxagent.py close
py nxagent/nxagent.py uninstall 0500000047481000              # se for o caso
```

**O jogo fechou ou travou: onde olhar.** Os detalhes estão em [04-console.md](04-console.md#onde-o-console-registra-erros).
```sh
py nxagent/nxagent.py ls /atmosphere/crash_reports        # <tick>_<programid>.log: PC, LR, pilha
py nxagent/nxagent.py ls /atmosphere/erpt_reports         # binários; strings -n 4 mostra o ErrorCode
py nxagent/nxagent.py get /atmosphere/crash_reports/<arquivo>.log -
```

**Perdi o acesso ao agente:**

| Situação | O que fazer |
|---|---|
| `info` dá "login refused" | a chave do PC não é a do console. Copie `config/nxagent/key` pelo FTP do DBI para `nxagent/key.txt`, ou volte o `key.txt.old` |
| `info` não conecta ou não responde | veja a tabela de problemas abaixo; se nada servir, a pessoa abre o FTP do DBI (`Run FTP server`, porta 5000) e lê `config/nxagent/agent.log` |
| a lista `allow` deixou o PC de fora | apague `config/nxagent/allow` pelo FTP do DBI |

## Problemas e sintomas

| Sintoma | Causa | O que fazer |
|---|---|---|
| `login refused` | chave errada ou ausente | veja "Perdi o acesso" |
| no meio de um envio longo: `USBError: No such device` e, logo depois, nem a rede responde (`WinError 10060`) | o console entrou em repouso automático, parado na tela inicial | a pessoa acorda o console; para sessões longas, Configurações → Modo de repouso → Nunca. O arquivo pela metade fica como `.nxpart` ou some; reenvie |
| `info` conecta mas não responde; `ConnectionResetError` logo depois do login | um comando está rodando ou preso no outro transporte: os comandos têm uma trava única | espere: um comando USB cortado desiste em 15 s. Na v0.3.0 ou antes, um `PUT` USB grande travava tudo até o reboot |
| `--usb`: "o agente não respondeu pelo USB" | um comando USB anterior ainda espera bytes | rode de novo: o cliente fica 17 s calado entre os `HELLO` para o comando desistir |
| `--usb`: "console não encontrado no USB" | cabo, `usb on` desligado ou sem driver WinUSB | `usb on` pela rede; driver pelo Zadig (seção USB) |
| `0x615 could not open caps:sc` | o sys-botbase segura a única sessão livre de captura | o cliente já cai para o `pixelPeek` do sys-botbase na porta 6000 |
| depois de `killapp`: "O software foi fechado porque ocorreu um erro" | encerramento à força | `press A` fecha o diálogo; prefira `close` |
| a macro abriu as Configurações ou o Modo avião | depois de um boot o cursor fica nos botões de cima, e segurar ← dá a volta na fileira | `home_first_tile` aperta ← uma vez por vez e confere na captura; sem o primeiro ícone selecionado, para sem apertar A |
| `could not open caps:sc` no meio de uma macro | o serviço de captura tem poucas sessões | `screen()` tenta de novo e usa o sys-botbase |
| `takeover` não abre nada | o primeiro ícone pede usuário e o R foi solto antes, ou não há jogo no primeiro ícone | `shot` para ver; a macro já repete A segurando R |
| `run` trava ou dá timeout ao enviar | o servidor nxlink do sphaira morreu (um connect e close anterior) | `close` e `run` de novo: o takeover reabre o sphaira |
| `nxlink.exe` trava | o sphaira não responde à descoberta UDP | use `run`, que fala TCP direto |
| o console inteiro congelou, até o sys-botbase parou | o agente foi encerrado com o controle virtual conectado: o `hid` travou | reboot. Evite: `detach` antes de matar o agente (o `restart` já faz) |
| `install` dá "push application record (0xe401)" | sessão do `ns` errada (só existe antes do 3.0.0) | corrigido na v0.3.0 |
| `install` dá "SHA-256 does not match the name" | transferência corrompida | instale de novo |
| `install` dá "NCZ (compressed) is not supported" | NSP comprimido (NSZ) | descomprima antes, ou instale pelo DBI |
| o título instalado abre e fecha na hora | a falha está no jogo (falta de disco, por exemplo), não na instalação | leia o log do jogo |

## Segurança

- **Login por chave em toda conexão.** O desafio é aleatório a cada vez, então uma resposta gravada não serve de novo, e a chave nunca passa pela rede. A comparação é em tempo constante.
- **Sem chave no SD,** o agente cria uma e só aceita quem a tiver: busque-a pelo FTP do DBI. Uma chave ilegível recusa todo login.
- **Bloqueio:** 5 logins errados seguidos de um endereço o bloqueiam por 5 minutos. Cada erro espera 1,5 s para responder.
- **`allow`:** com o arquivo presente, um endereço fora da lista é fechado antes do login. Ele é lido a cada conexão, então muda sem reiniciar. Exemplo: `allow set 192.168.15.2` aceita só este PC.
- **Conexão parada:** sem pedido por 120 s na rede, o agente fecha a conexão.
- **O que não protege:** o tráfego não é cifrado. Quem escuta a rede vê os arquivos que passam, mas não consegue entrar. E quem tem o cartão SD na mão tem a chave.
- **Para desligar o agente,** apague `atmosphere/contents/4200000000004E58/flags/boot2.flag` e reinicie.

## USB

- **No console:** `usb on` abre o `usbComms` da libnx (VID 057E, PID 3000, um par bulk) numa thread própria, e o `usb.flag` o religa a cada boot. Enquanto o agente segura o `usb:ds`, o MTP do DBI e do sphaira não funcionam. `usb off` apaga o flag e vale a partir do próximo `restart`.
- **No PC:**
  - `py -m pip install pyusb libusb-package`;
  - uma vez, o driver WinUSB para "Nintendo Switch" (057E:3000) pelo Zadig (`github.com/pbatard/libwdi/releases`, assinado pela Akeo). Sem driver, o Gerenciador de Dispositivos mostra o console com erro. Um `zadig.ini` ao lado do executável com `list_all = true` e `default_driver = 0` deixa a escolha pronta. A instalação pede administrador.
- **Medido (v0.3.2):** 32 MB vão e voltam idênticos, a ~5,7 MB/s na subida e ~14 MB/s na descida. Um envio interrompido no meio libera o agente em ~15 s, e o próximo `--usb` reconecta sozinho em ~25 s.

## Protocolo

- **Login:** ao conectar, o agente manda `NXAGENT<TAB>versão<TAB>nonce` (32 bytes aleatórios em hex). O cliente responde `AUTH<TAB>HMAC-SHA256(chave, nonce)` em hex, e o agente devolve `OK 0` ou recusa e fecha. No USB não há evento de conexão: o PC manda `HELLO`, que (re)começa o login.
- **Pedidos:** uma linha por pedido, campos separados por TAB, terminada em `\n`. A resposta é `OK <n>\n` seguido de `n` bytes, ou `ERR <result> <mensagem>\n`. `PUT <caminho> <tamanho>` e `INSTALL <tamanho> [sd|nand]` mandam os bytes logo depois da linha. Uma conexão serve vários pedidos. TCP e USB se revezam: um comando por vez.
- **Código:** `nxagent/sysmodule/source/`. `main.c` cuida dos transportes, do despacho e do USB; `auth.c` do login; `fs_cmds.c`, `sys_cmds.c`, `input.c` e `install.c` dos comandos. O `nxagent/restart/` é o NRO de reinício.

## Como funciona por dentro (HOS 22.1.0, Atmosphère 1.11.1, Mariko)

Achados que valem para qualquer ferramenta parecida:

- **Por que um sysmodule, e não um NRO.** Um NRO roda como **o** aplicativo em primeiro plano, e o Switch só tem um aplicativo por vez: abrir o jogo a testar fecha o NRO. O hbloader e um sysmodule têm acesso a todos os serviços (`service_access: ["*"]` no NPDM); a barreira é de arquitetura, não de permissão.
- **Iniciar um aplicativo por serviço não dá mais.** `nsdevLaunchApplicationForDevelop` vai até o 9.2.0, e `...WithStorageIdForDevelop` até o 17.0.1. O `pmshellLaunchProgram` cria o processo sem o AM, e o jogo fica sem applet. O que funciona é o caminho de uma pessoa: o controle virtual na tela inicial (`launch`, `takeover`).
- **Title takeover pelo controle virtual.** O Atmosphère lê o R do controle virtual como o de qualquer outro. O R precisa continuar apertado **até o processo ser criado**, e isso acontece depois da tela de escolher usuário. A macro segura R e repete A até o `app` responder, e nunca aperta A depois disso: no menu de homebrew, o A abre um NRO.
- **O "hbmenu" pode ser o sphaira.** O `sdmc:/hbmenu.nro` deste console é o sphaira. Ele escuta o nxlink na 28280 sozinho, sem o Y do NetLoader, mas:
  - não responde à descoberta UDP, ou responde para a porta 28771 do PC, que o firewall corta;
  - lê o nome e o tamanho antes da primeira resposta;
  - uma conexão que fecha sem mandar nada deixa a thread dele em loop no `recv`;
  - ele mesmo acrescenta `<ip>_NXLINK_` aos argumentos, e o NRO com `nxlinkStdio()` conecta de volta na 28771 do PC.
- **Captura:** `capsscCaptureJpegScreenShot`. O `caps:sc` tem poucas sessões, e o sys-botbase segura uma.
- **Controle virtual:** `hiddbgAttachHdlsWorkBuffer` + `hiddbgAttachHdlsVirtualDevice` (Pro Controller, `HidDeviceType_FullKey3`). Espere ~500 ms depois de conectar: a entrada enviada antes disso se perde. O `hid` mapeia a memória de trabalho, que é do processo do agente. Solte o controle antes de encerrar o agente, ou o `hid` trava (e com ele a interface).
- **Instalação de NSP:**
  - o NCA é escrito num placeholder do `ncm` enquanto chega;
  - o SHA-256 precisa bater com o nome (o content id são os 16 primeiros bytes do hash);
  - o meta NCA se abre com `fsOpenFileSystemWithId(..., FsFileSystemType_ContentMeta, caminho)` para ler o `.cnmt`;
  - no banco vão o cabeçalho, o extended header, os `NcmContentInfo` (com o próprio meta NCA primeiro, tipo `Meta`), os meta infos e, num patch, o extended data;
  - o registro usa a `IApplicationManagerInterface` pedida ao getter (`nsGetApplicationManagerInterface`). A sessão `nsGetServiceSession_ApplicationManagerInterface()` só existe antes do 3.0.0 e dá `0xE401`;
  - comandos sem wrapper na libnx: 16 `PushApplicationRecord`, 17 `ListApplicationRecordContentMeta`, 27 `DeleteApplicationRecord` e 404 `InvalidateApplicationControlCache`. O ticket vai pelo `es`, comando 1 `ImportTicket` (dois buffers *MapAlias In*);
  - **corrigido no código (2026-12-14), vale a partir do próximo `update` do sysmodule:** reinstalar com o **mesmo número de versão** deixava os conteúdos antigos órfãos no SD (`remove_older`, em `install.c`, saía cedo quando a versão era igual). No God of War II foram 8 GB por reinstalação. O `hacbrewpack` não muda a versão do pacote (sempre 0), então o caso é comum. Com um sysmodule antigo, use `uninstall <id>` antes do `install` (o save do jogo em `/switch/` não é afetado). Os órfãos que já existem só saem pela limpeza do DBI;
  - teste: o `GHClassic.nsp` (52 MB) instalou em 11 s, apareceu com ícone, abriu e foi desinstalado.
- **USB com o `usbComms`:**
  - **não use o `usbCommsRead`/`Write` síncrono com buffer qualquer.** Fora do alinhamento de página, a libnx passa por uma página intermediária, e a primeira transferência tem `0x1000` menos o desalinhamento (`0xFF0`, por exemplo). Isso não é múltiplo de 512: o pacote cheio do PC transborda, e o endpoint morre. As versões síncronas também esperam para sempre. O agente usa `usbCommsReadAsync`/`WriteAsync` sobre 64 KB alinhados à página, com prazo de 15 s;
  - uma transferência com tamanho múltiplo de 512 termina sem pacote curto, e o outro lado espera mais dados. Os dois lados encurtam esses envios em um byte;
  - um comando cortado no meio engole o que vem depois: no USB não há conexão para cair. O agente desiste depois de 15 s sem dados. O cliente, sem resposta ao `HELLO`, fica 17 s calado antes de tentar de novo.
- **Memória:** sysmodules dividem um pool pequeno. O agente usa ~3,4 MB com heap de 3 MB. Junto com sys-clk, sys-con, MissionControl e sys-botbase, o boot funcionou.
- **Rede:** buffers TCP de 0x20000 deram ~2,5 MB/s; 0x40000 deram 3,7/3,0 MB/s. Daí para cima o limite é o Wi-Fi (sinal a 67%; o SD grava a 11-16 MB/s).
- **Reboot no Mariko:** o `bpcRebootSystem` reinicia o console inteiro, que passa de novo pelo modchip e pelo hekate. Sem autoboot configurado, ele para ali.
