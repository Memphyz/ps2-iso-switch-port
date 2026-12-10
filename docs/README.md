# Documentação do porte para o Switch

Este repositório é uma base para levar projetos de recompilação estática ao Nintendo Switch 1 (Atmosphère), como NRO e NSP. A documentação tem duas partes:

| Parte | O que tem | Quando ler |
|---|---|---|
| [guia/](guia) | o método, genérico: ambiente, build, runtime, renderer, desempenho, NSP, catálogo dos módulos e a base para automatizar | sempre; é o roteiro de qualquer jogo |
| [jogos/](jogos) | uma ficha por jogo: o que foi específico dele, os números e a matriz comparativa | ao portar aquele jogo, ou para comparar |

Regra: **o que vale para mais de um jogo vai para o guia; o que só vale para um jogo vai para a pasta dele.** Quando um achado de um jogo aparecer de novo em outro, mova a explicação para o guia e deixe na ficha só o caso concreto.

## Guia

| Doc | Assunto |
|---|---|
| [00-avaliacao.md](guia/00-avaliacao.md) | Avaliar se um projeto de recompilação dá para portar; o ecossistema do Switch |
| [01-ambiente.md](guia/01-ambiente.md) | Toolchain no Windows: devkitPro, MSYS2, CMake e Ninja; armadilhas |
| [02-build.md](guia/02-build.md) | Compilar o upstream sem editá-lo: sombras, compat, prelúdio, wraps, unity build, frontend próprio |
| [03-sondagem.md](guia/03-sondagem.md) | NRO de sondagem: CPU, memória, exceções, threads e SD medidos no console |
| [04-console.md](guia/04-console.md) | Testar no console: FTP, hbmenu, nxlink, NSP, relatórios de erro, controles, áudio |
| [05-codigo-gerado.md](guia/05-codigo-gerado.md) | Gerar o código do jogo a partir do disco |
| [06-runtime.md](guia/06-runtime.md) | O que quebra no primeiro boot (newlib, libnx, SDL, GCC + sse2neon) e as ferramentas de diagnóstico |
| [07-renderer.md](guia/07-renderer.md) | Vulkan → deko3d, shaders com o uam, sincronização, armadilhas, tela de carregamento |
| [08-nsp.md](guia/08-nsp.md) | NSP: NPDM, chaves, assinatura, hacBrewPack, disco dentro do pacote, ícones |
| [09-desempenho.md](guia/09-desempenho.md) | Regras do Horizon, causas de travadinha, cache de disco, alocador, instrumentação, profiler |
| [10-modulos.md](guia/10-modulos.md) | Catálogo do que está em `switch/`: genérico, por recompilador, por SDL ou do jogo |
| [11-automacao.md](guia/11-automacao.md) | Base de estudo para uma ferramenta de porte automatizada: etapas, manifesto, o que medir |

## Jogos

| Jogo | Estado |
|---|---|
| [GH Classic](jogos/gh-classic/README.md) | jogável a 30 fps; NSP gerado, aguardando teste |
| [God of War e God of War II](jogos/god-of-war/README.md) | estudo de um porte de terceiros (vitaRT); NSP planejado |

Modelo para um jogo novo: [jogos/\_modelo.md](jogos/_modelo.md). Matriz comparativa: [jogos/README.md](jogos/README.md).

## Como manter

- A cada marco (build, boot, renderer, desempenho, NSP), atualize o guia e a ficha na mesma sessão. Registre comandos exatos, versões, armadilhas e becos sem saída.
- Docs em português; identificadores e nomes de arquivo em inglês.
- Ao fechar um jogo, preencha a coluna dele na matriz e revise o [guia/11](guia/11-automacao.md).
