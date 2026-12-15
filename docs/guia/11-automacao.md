# 11 - Base de estudo para uma ferramenta de porte automatizada

A ideia é: o usuário entra com a imagem de disco, a ferramenta gera o código, compila para o Switch e devolve um NSP. Este capítulo registra o que já se sabe para chegar lá. Ele cresce a cada jogo portado: a cada jogo novo, preencha a matriz de [jogos/README.md](../jogos/README.md) e revise este capítulo.

## O que nunca vai ser automático

Uma ferramenta automática só funciona para jogos que **já têm um projeto de recompilação rodando no PC**. A recompilação em si é trabalho manual de meses por jogo, e nada aqui encurta isso:
- símbolos;
- stubs e skips;
- a interceptação do renderer do engine;
- correções de timing, de áudio e de disco.

Para qualquer disco sem esse trabalho, o único caminho genérico é a emulação, que é outro método e não roda liso no Switch.

O que é automatizável é a **travessia PC → Switch** de um jogo que já tem projeto. Num primeiro jogo, essa travessia levou dias. Com este repositório como base, a estimativa é cerca de uma semana, quase toda no renderer.

## Etapas e o quanto cada uma automatiza

| Etapa | Automatizável | Entrada por jogo | Referência |
|---|---|---|---|
| Identificar o jogo pelo disco | sim | serial (`SLUS-21447`), hash do Redump | `SYSTEM.CNF` do disco |
| Gerar o código | sim, chamando os scripts do upstream | qual upstream e commit, comando de geração | [05](05-codigo-gerado.md) |
| Configurar o build | sim, com um manifesto | lista de fontes (âncoras do CMake), dependências, defines | [02](02-build.md) |
| Erros de compilador | parcial: as categorias se repetem | prelúdio, headers sombra e de compatibilidade | [02](02-build.md) |
| Runtime no Switch | sim (os módulos genéricos) | pasta de dados, threads observadas | [06](06-runtime.md), [10](10-modulos.md) |
| Frontend (laço, swapchain, entrada, áudio) | parcial: o laço é o mesmo, a interface muda | a classe do upstream que recebe os quadros | [07](07-renderer.md) |
| Renderer | **não** hoje; parcial se o upstream usar Vulkan e GLSL | o renderer do jogo | [07](07-renderer.md) |
| Shaders | sim, para GLSL de Vulkan (`dksh.cmake`) | lista de shaders | [07](07-renderer.md) |
| Ajustes do jogo por `--wrap` | não: são achados por medida | nomes mangled | [10](10-modulos.md) |
| NSP, edições, ícones | sim | IDs, nomes, discos, recorte do ícone | [08](08-nsp.md) |

## Manifesto de porte (rascunho)

Tudo o que hoje está espalhado em `CMakeLists.txt`, `make_nsp.sh`, `get_icons.sh`, `nx_startup.cpp` e `nx_edition.cpp` e é dado do jogo cabe num arquivo só. Um esboço do que o GH Classic precisaria:

```toml
[jogo]
id = "gh-classic"
nome = "GH Classic"
recompilador = "ps2recomp"
upstream = { repo = "https://github.com/noahbaxter/GHClassic", commit = "44321492" }

[geracao]
comando = ["python", "switch/tools/generate.py", "{disco}"]
saida = "upstream/GHClassic/build/recomp/output"

[build]
fontes = { cmake = "upstream/GHClassic/CMakeLists.txt", inicio = "set(GHC_GAME_SOURCES", fim = ")" }
frontend = "gh2::VulkanFrontend"          # a classe que o porte implementa
renderer = "switch/src/host/nx_scene_renderer.cpp"
shaders = "upstream/GHClassic/src/host/shaders/*.{vert,frag}"
wraps = ["_ZN3gh28settings14rereadGraphicsEv", "_ZN3gh25input15ownsControllersEv"]

[dados]
pasta = "/switch/ghclassic"
argumento_pasta = "--data"

[[edicao]]
id = "gh2"
titulo = "GH Classic: Guitar Hero II"
program_id = "01004748C1A52000"
discos = ["Guitar Hero II (USA)"]
icone = { capa = "Guitar Hero II (USA)", recorte = [0, 85, 512] }
```

Ao portar o segundo jogo, escreva o manifesto dele antes de escrever código. Os campos que faltarem mostram o que ainda está fixo no código e precisa virar parâmetro.

## O que medir em cada jogo (para a matriz)

Registre na ficha de cada jogo:
- **Tamanhos:** arquivos gerados, linhas, tempo de geração e de compilação, tamanho do ELF.
- **Erros de compilador:** quantos e de que categoria ([02](02-build.md)).
- **Problemas de runtime:** quais dos de [06](06-runtime.md) apareceram e quais foram novos.
- **Renderer:** API do upstream, quantos shaders, quantas linhas reescritas, que recursos (MSAA, compute, HDR).
- **Desempenho:** fps alvo e atingido, uso da thread do jogo, causas de travadinha.
- **Wraps do jogo:** quais e por quê.
- **Tempo gasto por etapa:** é o número que diz onde a ferramenta economiza mais.

## Lições de desempenho para a ferramenta (God of War, 2026-12-12)

- **A ferramenta deve medir o teto de cada etapa sozinha**, antes de propor otimização: rodar com o trabalho a jusante descartado (no PS2Recomp, `PS2X_GS_DISCARD_DRAWS=1`) e comparar a taxa. Um perfil por amostragem sozinho engana ([09](09-desempenho.md)).
- **A divisão de núcleos deve ser um parâmetro do manifesto**, testado automaticamente (o `NX_THREAD_CORES` permite isso sem recompilar), com a etapa mais pesada sozinha num núcleo.
- **Bancos determinísticos:** uma cena que dá a mesma imagem toda vez (a tela de título do God of War, ±0,2 fps entre rodadas) serve para A/B rápido. Uma cena de jogo varia até 50% e precisa de várias rodadas alternadas.
- **Referências antes de código:** [13-referencias.md](13-referencias.md) lista quem já resolveu cada parte. O dkgl e a verificação de microprogramas da VU1 pacote a pacote são peças reaproveitáveis entre jogos.

## Lições do God of War II: o segundo jogo no mesmo runtime (2026-12-14)

O God of War II levou um dia, do zero ao NSP definitivo, porque o runtime, o renderer e a camada do Switch vieram do I. Para o próximo jogo do PS2Recomp (Bully, Midnight Club 3), na ordem em que custaram tempo:

1. **Separe o que é do jogo antes de compilar.** Todo arquivo da camada do Switch que cita um endereço do jogo anterior (wraps de `sub_XXXX`, `frame_cap`, módulos de truque) sai do link, ou vira por jogo. Escrever num endereço do jogo errado não dá erro: corrompe a memória em silêncio. Um `grep -rn "0x[0-9a-fA-F]\{6\}" switch/<jogo>/src` acha quase todos.
2. **Disco original, e confira o SHA-1 do executável** contra o do projeto de onde veio o mapa de funções. Um disco modificado com o mesmo executável muda os dados e cria "bugs" que não são do porte (no GoW II, o Kratos sem cabeça).
3. **Capture todo microprograma da VU1 antes de entregar para jogar.** VU1 a ~97% com o GS quase parado é a assinatura de programa sem código nativo (8 fps no pátio do Colosso até capturar). Use o salto de fase do jogo (`GOW_WARP`) para passar por todas as fases num teste sozinho.
4. **Nunca `malloc`/`free` num caminho por pacote entre threads.** A trava global do heap do newlib faz uma thread esperar a outra: a fila do GS com `malloc` derrubou o jogo para 9–12 fps. Reserve tudo na partida.
5. **Meça a ocupação real de cada thread** (`GOW_NX_BUSY=1`, tempo de CPU de cada thread) antes de propor mais núcleos. O perfil por amostragem conta espera como trabalho num núcleo dividido. No GoW II, a VU1 a 99% num núcleo e os outros dois a 188% de 200% mostraram que dividir a VU1 não tinha para onde ir.
6. **Bancada antes de build.** Uma mudança no código gerado da VU1 só vale se a bancada de tarefas gravadas (`switch/gow2/tools/vu1_bench/`) mostrar ganho acima do ruído (±6%) e o mesmo digest por tarefa. A última rodada do GoW II foi descartada assim em uma hora, sem build de console.
7. **Só conte fps de tempo jogado.** Menu, vídeo, pausa e carregamento ficam de fora da média: separe pelas janelas em que a VU1 trabalha (`vu_ms` alto).
8. **Instalação:** o `hacbrewpack` sempre gera a versão 0. Desinstale antes de reinstalar, ou use o sysmodule com o `install.c` corrigido, senão cada reinstalação deixa ~8 GB órfãos no SD.

O que se repete e vira peça da ferramenta: o salto de fase para testes, o roteiro de controle (`*_PAD_SCRIPT`), a captura de microprogramas faltantes durante o jogo, a bancada de VU1, o `[gow-perf]` com `guest_flip_hz` e a resolução dinâmica do GS.

## Perguntas em aberto

- **Gerar o renderer:** dá para gerar automaticamente o lado GPU a partir de um renderer Vulkan? O mapeamento de [07](07-renderer.md) é mecânico em boa parte (push constants, sets, barreiras). O lado de pipelines e render passes ainda é manual.
- **Achar os pontos de wrap:** dá para achar sozinho, a partir do perfil, as funções periódicas que fazem E/S na thread do jogo, como o `stat` por quadro do GH?
- **Mais recompiladores:** um backend comum para o PS2Recomp, e depois N64Recomp e XenonRecomp, cada um com o seu `shadow/` e o seu runtime?
- **Disco no romfs:** o NSP completo depende de o upstream achar os discos numa pasta. Quantos upstreams fazem isso?
