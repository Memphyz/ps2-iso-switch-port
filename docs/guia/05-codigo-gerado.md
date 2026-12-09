# 05 - Gerar o código do jogo a partir do disco

Num projeto de recompilação estática, o código do jogo não está em nenhum repositório. Ele é gerado do executável do disco do usuário. Por isso o NRO ou NSP final é só para uso pessoal e nunca é distribuído.

A geração roda no PC (Windows, Python nativo, fora do MSYS2). Ela usa o recompilador e os scripts do próprio upstream e para antes do build de desktop. O build do Switch depois compila o que saiu.

## Etapas típicas (PS2Recomp)

| Etapa | O que faz | Genérica? |
|---|---|---|
| Extrair o executável de boot do disco | lê o `SYSTEM.CNF` e copia o ELF | sim |
| Dar nome às funções | aplica um arquivo de símbolos (de builds de debug, de mapas) | não: cada jogo tem o seu, se tiver |
| Patch regional | converte outra região para a do arquivo de símbolos | não |
| Compilar o recompilador | `ps2_analyzer` e `ps2_recomp`, no PC | sim |
| Analisar | `ps2_analyzer` gera o TOML com funções, stubs e skips | sim, mas o TOML é revisado à mão por jogo |
| Recompilar | `ps2_recomp` grava o C++ | sim |

Um projeto novo precisa do próprio TOML de stubs e skips (veja o README do PS2Recomp). As etapas por jogo e o comando exato ficam na ficha, por exemplo [GH Classic](../jogos/gh-classic/build.md).

## Regras

- **A saída fica dentro do submódulo**, numa pasta que o `.gitignore` do upstream já cobre, ou em `build/`. Nunca no repositório.
- **Grave o tamanho da saída na ficha** (arquivos, MB, tempo de geração e de compilação). Com isso dá para prever o custo de compilar o próximo jogo.
- **Uma mudança num header do runtime recompila todo o código gerado.** No GH Classic, são uns 30 min. Teste macros do runtime num arquivo pequeno antes ([06-runtime.md](06-runtime.md)).

## Outros recompiladores

N64Recomp, XenonRecomp (Xbox 360) e ReXGlue seguem o mesmo desenho: uma ferramenta no PC transforma o executável em C/C++, e um runtime faz o papel do hardware. Muda a etapa de extração (ROM, XEX) e o formato da configuração. Ao portar o primeiro jogo de outro recompilador, acrescente aqui a tabela de etapas dele.
