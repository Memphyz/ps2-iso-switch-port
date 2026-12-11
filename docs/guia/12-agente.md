# 12 - nxagent: o console controlado pelo PC

O `nxagent` é um sysmodule que sobe junto com o Atmosphère e abre um servidor TCP na porta **6200**. Com o cliente `nxagent/nxagent.py`, o PC (ou o Claude Code) testa um porte sem ninguém mexer no console:
- envia e baixa arquivos;
- abre um NRO como aplicativo, com a memória cheia, e lê o stdout dele;
- aperta botões num controle virtual;
- captura a tela;
- fecha o aplicativo, lista e desinstala títulos;
- reinicia.

Ele vale para qualquer jogo: não depende do GH Classic.

## Por que um sysmodule, e não um NRO

Um NRO roda como **o** aplicativo em primeiro plano, e o Switch só tem um aplicativo por vez. Abrir o jogo a testar fecha o NRO. Um sysmodule é um processo de sistema: fica vivo enquanto os aplicativos abrem e fecham.

O hbloader e o sysmodule têm acesso a todos os serviços (`service_access: ["*"]` no NPDM). A única barreira é de arquitetura (um aplicativo por vez), e não de permissão.

## Instalação

```sh
# build (bash do devkitPro, docs/guia/01-ambiente.md)
cmake -S nxagent/sysmodule -B build/nxagent -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build/nxagent          # -> build/nxagent/nxagent.nsp

echo <ip-do-console> > nxagent/host.txt   # fora do git
py nxagent/nxagent.py bootstrap      # 1a vez: pelo FTP do DBI (porta 5000)
# reinicie o console
py nxagent/nxagent.py update         # depois: pelo próprio agente, vale no próximo boot
```

Fica em `sdmc:/atmosphere/contents/4200000000004E58/exefs.nsp` + `flags/boot2.flag`. O log do agente vai para `sdmc:/config/nxagent/agent.log`, que começa vazio a cada boot. Para remover, apague a pasta.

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
| `apps`, `uninstall <id>` | títulos instalados (id, versão, nome) e desinstalação (`nsDeleteApplicationCompletely`) |
| `press A`, `press R+A`, `hold R`, `hold`, `stick L x y`, `detach` | controle virtual (hiddbg HDLS, um Pro Controller a mais) |
| `shot [arq.jpg]` | tela em JPEG 1280x720 |
| `takeover` | abre o menu de homebrew como aplicativo (segura R e confirma no último jogo) |
| `run [-s] arq.nro [args]` | takeover + envio do NRO pelo protocolo do nxlink. Com `-s`, o stdout do NRO volta para o terminal |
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

Uma linha por pedido, com os campos separados por TAB e terminada em `\n`. A resposta é `OK <n>\n` seguido de `n` bytes, ou `ERR <result> <mensagem>\n`. O `PUT <caminho> <tamanho>` manda os bytes logo depois da linha. Uma conexão serve vários pedidos.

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
- **Memória:** sysmodules dividem um pool pequeno. O agente usa ~3,4 MB com heap de 3 MB (v0.2.0). O boot com sys-clk, sys-con, MissionControl, sys-botbase e o agente juntos funcionou.
- **Velocidade:** com buffers TCP de 0x20000 no máximo, a transferência ficou em ~2,5 MB/s nos dois sentidos (Wi-Fi a 67%; o SD grava a 11-16 MB/s). Com 0x40000 (v0.2.0), 3,7 MB/s na subida e 3,0 MB/s na descida: daí para cima o limite é o Wi-Fi. Um arquivo de 113 MB fez a ida e a volta idêntico.
- **Git Bash:** um argumento `/switch/...` vira `C:/Program Files/Git/switch/...`. Rode com `MSYS_NO_PATHCONV=1` ou escreva `sdmc:/switch/...`.
- **Reboot no Mariko:** o `bpcRebootSystem` reinicia o console inteiro, que passa de novo pelo modchip e pelo hekate. Se a configuração do hekate não entrar sozinha no Atmosphère, o console fica parado ali, longe do alcance do agente. Só use `reboot` com o autoboot configurado ou com alguém perto.

## Segurança

Qualquer máquina na rede local que alcance a porta 6200 controla o console, sem senha. Use só em rede de casa. Para desligar o agente, apague `atmosphere/contents/4200000000004E58/flags/boot2.flag` e reinicie.

## Próximos passos

- **Instalar NSP** pelo agente: placeholders do `ncm`, importação do ticket pelo `es` (que não tem wrapper na libnx), registro no `ns`. Até lá, instale pelo DBI ou pelo sphaira.
- **Cabo USB** como transporte alternativo (`usbComms`), para quando não houver rede.
- Abrir um título instalado sem o takeover (por exemplo, um NSP do porte já instalado), pela tela inicial com o controle virtual.
