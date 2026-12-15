# 04 - Testar no console

Console de teste: Switch Mariko com Atmosphère, DBI, sphaira e hbmenu. O IP e a porta do FTP são os do console de quem porta; troque pelos seus.

## Transferir arquivos: FTP do DBI

No DBI: **Run FTP server**. Ele responde em `<ip>:5000`, sem login, com a raiz do SD em `/`.

```sh
curl ftp://<ip>:5000/switch/                                   # listar
curl --ftp-create-dirs -T arquivo.nro ftp://<ip>:5000/switch/<jogo>/arquivo.nro
curl ftp://<ip>:5000/switch/<jogo>/<arquivo>.log                # baixar
```

- Antes de mexer num serviço desconhecido, identifique-o: um FTP responde com um banner `220`. A porta 1234 do DBI (instalação pela rede) não manda banner.
- **Armadilha:** `curl -C -` com um arquivo remoto **maior** que o novo não envia nada e devolve sucesso. Para trocar um NRO, envie sem `-C -`. Use a retomada só depois de uma falha no mesmo envio, e confira o arquivo enviado comparando pedaços de 1 MB (`curl -r`).

## Rodar um NRO

- **hbmenu em title takeover:** segure **R** ao abrir qualquer jogo. O homebrew roda como título e tem a memória cheia. Pelo Álbum ele roda como applet, com cerca de 442 MB, o que não basta para um recomp.
- **Um NRO por pasta:** o hbmenu só mostra um. Ponha a sondagem e o jogo em pastas diferentes.
- **nxlink:** no hbmenu, **Y** abre o NetLoader. No PC, `nxlink -s arquivo.nro` envia, executa e devolve o stdout (`-s`) para o terminal, pela porta 28280. Não precisa instalar nada no console.

## Instalar um NSP

Pela instalação de rede, MTP ou cartão do DBI. Um NSP assinado por você precisa de sigpatches para o firmware atual. O DBI mostra "fake signature": é esperado ([08-nsp.md](08-nsp.md)).

- **Cartão em FAT32:** não aceita arquivos acima de 4 GB. Um NSP com o disco dentro passa disso; instale pelo MTP do DBI.

## Onde o console registra erros

| Situação | Onde olhar |
|---|---|
| O app abriu e travou (crash) | `sd:/atmosphere/crash_reports/<tick>_<programid>.log`: PC, LR e pilha. O program ID de um NRO é o do jogo usado no title takeover |
| O sistema mostrou um código de erro sem nem abrir o app | `sd:/atmosphere/erpt_reports/<uuid>`: binário; `strings -n 4` mostra `ApplicationID`, `ErrorCode` e flags como `CreateProcessFailureFlag` |
| Erro fatal do sistema | `sd:/atmosphere/fatal_reports/` |
| Log do próprio jogo | a pasta de dados do jogo no SD |

O `<tick>` no nome é segundos desde 1970: `date -d @<tick>` diz quando foi. Para saber o que um código `2XXX-YYYY` quer dizer, procure o módulo no código do Atmosphère (o 2009 é o loader, por exemplo) e o número no `results` dele.

## Controles (SDL3 no Switch)

- **O driver de joystick do SDL3 (`switch-sdl-3.4`) lista sempre os 8 npads,** conectados ou não. Todos têm o nome "Switch Controller", o mesmo GUID e **nenhum path**: `SWITCH_JoystickGetDevicePath` devolve `NULL`.
  - **Efeito:** um jogo que identifica controles por GUID + path enxerga os 8 como um só e pode ocupar o assento com um npad vazio. O hardware lê os botões, o SDL também, e o jogo não reage a nada.
  - **Correção:** `switch/src/nx_joystick.c` embrulha `SDL_GetJoystickPath` (`-Wl,--wrap=SDL_GetJoystickPath`) e devolve `npad N` a partir do instance ID.
  - **Diagnóstico:** uma linha de log com os botões lidos direto pela libnx (`padGetButtons`) e pelo SDL (`SDL_GetGamepadButton`). Se as duas camadas mostram o botão, a perda está dentro do jogo.
- **Botões de face.** O SDL nomeia os botões do controle do Switch pela posição: o de baixo (`SOUTH`) é o B do Switch. Um jogo de Xbox ou PlayStation usa o de baixo para confirmar.
  - **Correção:** `nx_joystick.c` troca `a`↔`b` e `x`↔`y` no mapeamento do próprio SDL (`SDL_GetGamepadMappingForGUID` + `SDL_AddGamepadMapping`). Assim A confirma e B volta.
  - Decida por jogo: em um jogo que mostra os ícones do Switch, a troca não é desejada.
- **Ícones dos botões sem arte própria:** a fonte compartilhada `PlSharedFontType_NintendoExt` (`plGetSharedFontByType`) tem os glifos na área de uso privado: A = U+E0E0, B = U+E0E1, X = U+E0E2, Y = U+E0E3, L = U+E0E4, R = U+E0E5, + = U+E0EF. Com FreeType, `FT_New_Memory_Face` direto sobre a memória da fonte, e um cache de glifos.
- **Teste remoto:** use o `nxagent` deste repositório ([12-agente.md](12-agente.md)): arquivos, NRO com stdout, controle virtual, captura e fechar o aplicativo, tudo pela porta 6200. Antes dele, o `sys-botbase` v2.5 (olliz0r) vai em `atmosphere/contents/430000000000000B/` (`exefs.nsp` + `flags/boot2.flag`). Ele abre a porta 6000 para apertar botões e tirar capturas (`pixelPeek`) sem ninguém no console.

## Áudio: a thread do dispositivo pode morrer de fome

- **Sintoma:** em algumas execuções o som para de vez depois de alguns segundos.
- **Causa:** a thread de áudio do SDL é uma pthread comum, na prioridade 0x2C, igual às do jogo. O Horizon não reveza threads de mesma prioridade por tempo, então uma thread do jogo em espera ativa impede a de áudio de rodar.
- **Correção:** `switch/src/nx_trace.cpp` embrulha `SDL_OpenAudioDeviceStream`. Na primeira chamada do callback, move a thread para o núcleo 2 com prioridade 0x28 (`svcSetThreadCoreMask`, `svcSetThreadPriority`).
- **Música que para de vez:** o áudio do SDL no Switch (`SDL_switchaudio.c`) usa dois buffers e fica em loop no `audrenWaitFrame` até o renderer dizer que o buffer está tocando. Às vezes ele fica preso ali.
  - **Correção:** `nx_audren_watchdog.cpp` (vale para todo jogo que toca pelo SDL; tirado do `nx_trace.cpp` em 2026-12-13, porque o God of War não o tinha) embrulha `audrvVoiceAddWaveBuf` e `audrenWaitFrame`. Depois de 200 ms sem buffer novo, para a voz, marca os buffers como concluídos, reenfileira o último e religa a voz.
  - O log mostra `[audio] device restarted`.
- **Regra para qualquer porte:** toda thread de tempo real (áudio, vídeo) precisa de núcleo e prioridade definidos à mão.


Desempenho, travadinhas e as ferramentas de medida estão em [09-desempenho.md](09-desempenho.md).
