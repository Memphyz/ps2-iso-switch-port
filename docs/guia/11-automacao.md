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
program_id = "0500000047481000"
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

## Segundo caso estudado: vitaRT (God of War, PS Vita)

O porte de terceiros do God of War ([jogos/god-of-war](../jogos/god-of-war/README.md)) mostra uma travessia PC → Switch feita com outro recompilador. O que ele acrescenta à ferramenta:

- **O recompilador é um parâmetro.** PS2Recomp gera C++ com o estado do console num `ctx`; vitaRT gera C com a base da RAM num global. Os problemas de runtime do Switch (06) se repetem; os de codegen (09) dependem do recompilador.
- **Patches contra um commit fixo** (`setup.sh`: `git archive` do upstream + `git apply` + a camada do Switch por cima) é a alternativa ao nosso "sombras + wraps". Funciona, mas cada atualização do upstream obriga a refazer patches de centenas de KB. As sombras escalam melhor; os patches cobrem mudanças que um wrap não alcança.
- **Vários executáveis do console no mesmo NRO:** cada módulo compilado à parte, juntado com `ld -r`, isolado com `objcopy -G` e `--redefine-sym` (prefixo por módulo) e registrado numa tabela estática. A ferramenta precisa disso para jogos com overlays, IRX ou bibliotecas do sistema recompiladas.
- **Shaders do console coletados jogando** (07): uma etapa que não é automática no sentido de "sem console", porque exige jogar. A ferramenta pode guiar as rodadas (SD → PC → pacote → SD).
- **Flags do código gerado que não devem faltar:** `-fwrapv` (aritmética com sinal dá a volta, como no console), `-fno-strict-aliasing` (o código gerado lê a mesma memória por tipos diferentes), `-ffp-contract=off` (sem FMA implícito, que arredonda diferente do console), `-ffunction-sections -fdata-sections` + `--gc-sections`, mapa do link (`-Wl,-Map`) para resolver o PC de um crash.
- **Campos novos para o manifesto:** módulos do console e o plano de link; ferramenta de extração do disco (PKG + licença no Vita); pasta de shaders e a ferramenta de tradução; renderizador escolhido; combinação de botões do menu do porte.
- **Dependência que some:** o vitaRT saiu do GitHub. A ferramenta deve guardar uma cópia de cada upstream no commit usado.

## Perguntas em aberto

- **Gerar o renderer:** dá para gerar automaticamente o lado GPU a partir de um renderer Vulkan? O mapeamento de [07](07-renderer.md) é mecânico em boa parte (push constants, sets, barreiras). O lado de pipelines e render passes ainda é manual.
- **Achar os pontos de wrap:** dá para achar sozinho, a partir do perfil, as funções periódicas que fazem E/S na thread do jogo, como o `stat` por quadro do GH?
- **Mais recompiladores:** um backend comum para o PS2Recomp, e depois N64Recomp e XenonRecomp, cada um com o seu `shadow/` e o seu runtime?
- **Disco no romfs:** o NSP completo depende de o upstream achar os discos numa pasta. Quantos upstreams fazem isso?
