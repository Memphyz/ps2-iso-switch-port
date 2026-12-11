# 12 - nxagent: o console controlado pelo PC

O `nxagent` é um sysmodule que sobe junto com o Atmosphère e atende na porta TCP **6200** e, se ligado, no cabo USB. Toda conexão começa com um login por chave. Com o cliente `nxagent/nxagent.py`, o PC (ou o Claude Code) testa um porte sem ninguém mexer no console:
- envia e baixa arquivos;
- abre um NRO como aplicativo, com a memória cheia, e lê o stdout dele;
- aperta botões num controle virtual;
- captura a tela;
- abre, fecha, instala (NSP, direto pela rede) e desinstala títulos;
- reinicia a si mesmo sem reiniciar o console.

Ele vale para qualquer jogo: não depende do GH Classic.

## Por que um sysmodule, e não um NRO

Um NRO roda como **o** aplicativo em primeiro plano, e o Switch só tem um aplicativo por vez. Abrir o jogo a testar fecha o NRO. Um sysmodule é um processo de sistema: fica vivo enquanto os aplicativos abrem e fecham.

O hbloader e o sysmodule têm acesso a todos os serviços (`service_access: ["*"]` no NPDM). A única barreira é de arquitetura (um aplicativo por vez), e não de permissão.

## Instalação

```sh
# build (bash do devkitPro, docs/guia/01-ambiente.md)
cmake -S nxagent/sysmodule -B build/nxagent -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build/nxagent          # -> build/nxagent/nxagent.nsp

cmake -S nxagent/restart -B build/nxagent-restart -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build/nxagent-restart  # -> nxagent-restart.nro, usado pelo update

echo <ip-do-console> > nxagent/host.txt   # fora do git
py nxagent/nxagent.py bootstrap      # 1a vez: agente + chave nova pelo FTP do DBI (porta 5000)
# reinicie o console
py nxagent/nxagent.py update         # depois: envia a build e reinicia só o agente
```

| No SD | O que é |
|---|---|
| `atmosphere/contents/4200000000004E58/exefs.nsp` + `flags/boot2.flag` | o agente |
| `config/nxagent/key` | a chave de login (64 hex). A mesma fica no PC em `nxagent/key.txt`, fora do git |
| `config/nxagent/allow` | opcional: endereços e redes que podem conectar |
| `config/nxagent/usb.flag` | existe = USB ligado no boot |
| `config/nxagent/agent.log` | log do agente; começa vazio a cada boot |

Para remover, apague a pasta do `contents` e a `config/nxagent`.

### Reiniciar só o agente

O `update` (ou o `restart`) faz o takeover e manda o `nxagent-restart.nro` pelo netloader. O NRO encerra o agente (`pmshellTerminateProgram`) e sobe de novo o ExeFS do SD (`pmshellLaunchProgram` com `NcmStorageId_None`; o Atmosphère acha o `exefs.nsp` em `contents`). Leva ~150 ms, sem reiniciar o console. Antes, o cliente solta o controle virtual (`DETACH`): veja os achados.

## Comandos

| Comando | O que faz |
|---|---|
| `info` | versão do HOS e do Atmosphère, emuMMC, aplicativo aberto, memória do agente |
| `ls`, `stat`, `get`, `put`, `rm`, `mkdir`, `mv`, `df` | arquivos. Caminho sem dispositivo é do SD. `put x /pasta/` mantém o nome. O `rm` de pasta é recursivo |
| `get <arq> -`, `tail <arq>` | lê um log para o stdout. O `tail` acompanha um arquivo que cresce, como `tail -f` |
| `mount user\|system\|safe\|prodinfof` | monta uma partição da NAND como `user:/` etc. Escreve de verdade (no emuMMC, se o boot for dele) |
| `ps`, `app` | processos (pid, program id) e o aplicativo aberto |
| `close` | fecha o aplicativo como uma pessoa: HOME, X, A |
| `killapp`, `kill <pid>` | encerra à força (`pmshellTerminateProcess`). Com o aplicativo, o sistema mostra "o software foi fechado porque ocorreu um erro" |
| `apps`, `uninstall <id>` | títulos instalados (id, versão, nome, publicadora) e desinstalação (`nsDeleteApplicationCompletely`) |
| `install arq.nsp [--nand]` | instala um NSP, enviado em fluxo: nada passa pelo SD, então um NSP acima de 4 GB serve. ~4,3 MB/s pelo Wi-Fi |
| `installfile /caminho.nsp` | instala um NSP que já está no SD |
| `launch [--right N]` | abre o ícone da tela inicial (o primeiro é o último instalado ou jogado) e confirma o usuário |
| `press A`, `press R+A`, `hold R`, `hold`, `stick L x y`, `detach` | controle virtual (hiddbg HDLS, um Pro Controller a mais) |
| `shot [arq.jpg]` | tela em JPEG 1280x720 |
| `takeover` | abre o menu de homebrew como aplicativo (segura R e confirma no último jogo) |
| `run [-s] arq.nro [args]` | takeover + envio do NRO pelo protocolo do nxlink. Com `-s`, o stdout do NRO volta para o terminal |
| `update`, `restart` | envia a build do agente e o reinicia; só reinicia |
| `rekey` | chave nova: grava no console, troca a do PC (a velha fica em `key.txt.old`) e reinicia o agente |
| `allow show\|set <ip\|rede>...\|clear` | lista de quem pode conectar. O `set` recusa uma lista que deixe este PC de fora (`--force` para forçar) |
| `usb on\|off\|status` e `--usb` | liga o transporte USB; `--usb` antes do comando fala pelo cabo |
| `reboot`, `shutdown` | energia (`bpc`). Veja a armadilha do reboot abaixo |

Um ciclo de teste de porte fica assim:

```sh
py nxagent/nxagent.py run -s --seconds 60 build/nx/ghclassic.nro   # abre e mostra o stdout
py nxagent/nxagent.py press A                                      # navega
py nxagent/nxagent.py shot tela.jpg                                # confere
py nxagent/nxagent.py get /switch/ghclassic/ghclassic.log -        # log completo
py nxagent/nxagent.py close
```

## Protocolo

- **Login:** ao conectar, o agente manda `NXAGENT<TAB>versão<TAB>nonce` (32 bytes aleatórios em hex). O cliente responde `AUTH<TAB>HMAC-SHA256(chave, nonce)` em hex, e o agente devolve `OK 0` ou recusa e fecha. No USB não há evento de conexão: o PC manda `HELLO` e o agente responde com o desafio.
- **Pedidos:** uma linha por pedido, campos separados por TAB, terminada em `\n`. A resposta é `OK <n>\n` seguido de `n` bytes, ou `ERR <result> <mensagem>\n`. `PUT <caminho> <tamanho>` e `INSTALL <tamanho> [sd|nand]` mandam os bytes logo depois da linha. Uma conexão serve vários pedidos. TCP e USB se revezam: um comando por vez.

## Achados (HOS 22.1.0, Atmosphère 1.11.1, Mariko)

- **Iniciar um aplicativo pelo serviço não dá mais.** `nsdevLaunchApplicationForDevelop` vai só até o 9.2.0, e `...WithStorageIdForDevelop` até o 17.0.1. O `pmshellLaunchProgram` cria o processo sem passar pelo AM, e o jogo não ganha applet. O caminho que funciona é o de uma pessoa: o controle virtual na tela inicial.
- **Title takeover pelo controle virtual funciona.** O Atmosphère lê o R do controle virtual como de qualquer outro. O R precisa continuar apertado **até o processo ser criado**, e isso acontece depois da tela de escolher usuário que alguns jogos mostram. A macro segura R e repete A até o `app` responder. Ela nunca aperta A depois disso, porque no menu de homebrew o A abre um NRO.
- **O "hbmenu" pode ser o sphaira.** O `sdmc:/hbmenu.nro` deste console é o sphaira. Ele escuta o nxlink na 28280 sozinho, sem o Y do NetLoader, mas:
  - **não responde à descoberta UDP**, ou responde para a porta 28771 do PC, que o firewall corta. O `nxlink.exe` trava esperando. O cliente fala o protocolo direto pelo TCP;
  - **lê o nome e o tamanho antes da primeira resposta.** Esperar resposta depois do nome trava os dois lados;
  - **uma conexão que fecha sem mandar nada mata o servidor dele:** a thread fica em loop no `recv` que devolve 0 e não atende mais ninguém até o sphaira reabrir. **Nunca teste a porta 28280 com um connect e close.** O `run` faz uma conexão só e a usa até o fim;
  - ele mesmo acrescenta o marcador `<ip>_NXLINK_` aos argumentos; o NRO com `nxlinkStdio()` conecta de volta na 28771 do PC.
- **`caps:sc` tem poucas sessões.** Com o sys-botbase instalado, abrir o serviço dá `0x615` (sm *OutOfSessions*). O agente abre e fecha o serviço a cada captura, mas com o sys-botbase vivo isso ainda falha: ele segura a sessão. Nesse caso o cliente pede a tela ao `pixelPeek` do sys-botbase (porta 6000).
- **Encerrar o aplicativo à força mostra um diálogo de erro.** O `close` usa HOME, X, A. Só cai no encerramento forçado (seguido de A para fechar o diálogo) quando o aplicativo não fecha.
- **Matar o agente com o controle virtual conectado trava o console.** O `hid` mapeia a memória de trabalho do HDLS, que pertence ao processo do agente. Encerrado assim, o `hid` trava e, com ele, a interface e a captura de tela (até o sys-botbase parou de responder). Solte o controle (`DETACH`) antes; o `restart` já faz isso.
- **`nsGetServiceSession_ApplicationManagerInterface()` não serve no firmware atual.** A libnx só abre essa sessão antes do 3.0.0; no 22.1.0 ela dá `0xE401` (handle inválido). Peça a interface ao getter: `nsGetApplicationManagerInterface(&srv)`. O registro do aplicativo usa comandos dela sem wrapper na libnx: 16 `PushApplicationRecord`, 17 `ListApplicationRecordContentMeta`, 27 `DeleteApplicationRecord`, 404 `InvalidateApplicationControlCache`. O ticket vai pelo `es`, comando 1 `ImportTicket` (dois buffers *MapAlias In*: ticket e certificado).
- **Instalação:** o NCA é escrito num placeholder do `ncm` enquanto chega. O SHA-256 dele precisa bater com o nome (o content id são os 16 primeiros bytes do hash), e isso pega uma transferência corrompida. O meta NCA se abre com `fsOpenFileSystemWithId(..., FsFileSystemType_ContentMeta, caminho)` para ler o `.cnmt`. Os dados gravados no banco são: cabeçalho, extended header, os `NcmContentInfo` (com o próprio meta NCA primeiro, tipo `Meta`), os meta infos e, num patch, o extended data. Teste: o `GHClassic.nsp` (52 MB) instalou em 11 s, apareceu na tela inicial com ícone, abriu e foi desinstalado.
- **Teste de porta conta como login errado.** Um `connect` seguido de qualquer linha que não seja `AUTH` soma uma falha; 5 seguidas bloqueiam o IP por 5 minutos. Para saber se o agente está no ar, use o cliente (`info`), não um teste de porta.
- **Memória:** sysmodules dividem um pool pequeno. O agente usa ~3,4 MB com heap de 3 MB (v0.2.0). O boot com sys-clk, sys-con, MissionControl, sys-botbase e o agente juntos funcionou.
- **Velocidade:** com buffers TCP de 0x20000 no máximo, a transferência ficou em ~2,5 MB/s nos dois sentidos (Wi-Fi a 67%; o SD grava a 11-16 MB/s). Com 0x40000 (v0.2.0), 3,7 MB/s na subida e 3,0 MB/s na descida: daí para cima o limite é o Wi-Fi. Um arquivo de 113 MB fez a ida e a volta idêntico.
- **Git Bash:** um argumento `/switch/...` vira `C:/Program Files/Git/switch/...`. Rode com `MSYS_NO_PATHCONV=1` ou escreva `sdmc:/switch/...`.
- **Reboot no Mariko:** o `bpcRebootSystem` reinicia o console inteiro, que passa de novo pelo modchip e pelo hekate. Se a configuração do hekate não entrar sozinha no Atmosphère, o console fica parado ali, longe do alcance do agente. Só use `reboot` com o autoboot configurado ou com alguém perto.

## Segurança

- **Login por chave em toda conexão.** O desafio é aleatório a cada vez, então uma resposta gravada não serve de novo, e a chave nunca passa pela rede. A comparação é em tempo constante.
- **Sem chave no SD,** o agente cria uma e só aceita quem a tiver: busque-a pelo FTP do DBI. Uma chave ilegível recusa todo login.
- **Bloqueio:** 5 logins errados seguidos de um endereço o bloqueiam por 5 minutos. Cada erro também espera 1,5 s para responder.
- **`allow`:** com o arquivo presente, um endereço fora da lista é fechado antes do login. Ele é lido a cada conexão, então muda sem reiniciar. Exemplo: `allow set 192.168.15.2` aceita só este PC.
- **Conexão parada:** sem pedido por 120 s, o agente fecha a conexão. Um cliente travado não segura o agente.
- **O que não protege:** o tráfego não é cifrado. Quem escuta a rede vê os arquivos que passam, mas não consegue entrar. E o agente continua no sistema de arquivos do console: quem tem o cartão SD na mão tem a chave.
- **Se você se trancar para fora** (chave perdida, `allow` errado), apague `config/nxagent/allow` ou troque a `key` pelo FTP do DBI ou com o cartão no PC.
- **Para desligar o agente,** apague `atmosphere/contents/4200000000004E58/flags/boot2.flag` e reinicie.

## USB

**Estado (v0.3.2):** testado. 32 MB vão e voltam idênticos, a ~5,7 MB/s na subida e ~14 MB/s na descida (contando a partida do Python). Um envio interrompido no meio libera o agente em ~15 s, e o próximo `--usb` reconecta sozinho em ~25 s.

- **No console:** `usb on`. O agente abre o `usbComms` da libnx (VID 057E, PID 3000, um par bulk) numa thread própria, e o `usb.flag` o religa a cada boot. Enquanto ele segura o `usb:ds`, o MTP do DBI e do sphaira não funcionam. `usb off` apaga o flag e vale a partir do próximo `restart`.
- **No PC:** `py -m pip install pyusb libusb-package`, e uma vez o driver WinUSB para "Nintendo Switch" (057E:3000) pelo Zadig (`github.com/pbatard/libwdi/releases`, assinado pela Akeo). Sem driver, o Gerenciador de Dispositivos mostra o console com erro. Um `zadig.ini` ao lado do executável com `list_all = true` e `default_driver = 0` deixa a escolha pronta; a instalação pede administrador.
- **Pacotes de 512 bytes:** uma transferência com tamanho múltiplo de 512 termina sem pacote curto, e o outro lado espera mais dados. Os dois lados encurtam esses envios em um byte.
- **Não use o `usbCommsRead`/`usbCommsWrite` síncrono com buffer qualquer.** Com um buffer fora do alinhamento de página, a libnx passa por uma página intermediária, e a primeira transferência tem `0x1000` menos o desalinhamento (`0xFF0`, por exemplo). Esse tamanho não é múltiplo de 512: o pacote cheio do PC transborda, e o endpoint morre. O `INFO` passava, mas um `PUT` grande travava tudo. Além disso, as versões síncronas esperam para sempre. O agente usa `usbCommsReadAsync`/`WriteAsync` sobre um buffer de 64 KB alinhado à página, com prazo de 15 s.
- **Um comando cortado no meio engole o que vem depois.** No USB não há conexão para cair: um `PUT` interrompido continua esperando bytes, e o `HELLO` seguinte vira conteúdo do arquivo. O agente desiste depois de 15 s sem dados. O cliente manda um `HELLO` e, sem resposta, fica 17 s calado antes de tentar de novo, porque falar nesse meio-tempo manteria o comando vivo.
- **Um transporte preso trava o outro.** Os comandos têm uma trava única: a thread USB parada no meio de um `PUT` deixa a rede esperando. Foi o que exigiu um reboot antes da v0.3.1.
