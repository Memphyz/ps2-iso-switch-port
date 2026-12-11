# <Nome do jogo> (<título original>, <console>)

Copie este arquivo para `docs/jogos/<id-do-jogo>/README.md` ao começar um porte, e crie ao lado um `.md` por assunto (build, boot, renderer, desempenho, nsp) quando ele crescer. Preencha conforme avança, na mesma sessão de cada marco. O que for genérico vai para [docs/guia](../guia), não aqui.

## Ficha

| Campo | Valor |
|---|---|
| Upstream | repositório, submódulo em `upstream/<nome>`, commit |
| Console original | |
| Recompilador | PS2Recomp, N64Recomp, XenonRecomp... |
| API gráfica do upstream | e em quantos arquivos e linhas |
| Como desenha | renderer nativo ou emulação do chip gráfico |
| Fronteira quadro/desenho | a struct ou a classe |
| RAM do console original | `new`, `mmap` fixo, fastmem |
| Threads do console original | como trocam de contexto |
| Janela, entrada, áudio | biblioteca e número de funções |
| ARM | já roda? sse2neon? |
| Dependências escondidas | |
| Código do jogo | gerado de onde |
| Discos | quais, formatos, obrigatórios e opcionais |

## Estado

| Etapa | Estado |
|---|---|
| Build sem editar o upstream | |
| Boot no console | |
| Entrada e áudio | |
| Renderer | |
| Desempenho (fps alvo e atingido) | |
| NRO | |
| NSP | |

## Documentos

Os mesmos do GH Classic, quando houver o que registrar:

| Doc | Assunto |
|---|---|
| `build.md` | geração do código (comando exato), erros de compilador deste upstream |
| `boot.md` | o que foi específico deste jogo no primeiro boot |
| `renderer.md` | o renderer deste jogo |
| `desempenho.md` | números, perfis, causas de travadinha |
| `nsp.md` | IDs, edições, ícones |

## Para a matriz ([README](README.md)) e a automação ([guia/11](../guia/11-automacao.md))

- **Manifesto de porte:** o rascunho do arquivo do guia 11, preenchido para este jogo.
- **Tamanhos e tempos:**
  - arquivos gerados;
  - tempo de geração;
  - tempo de compilação;
  - tamanho do ELF.
- **Erros de compilador:** quantos, e de que categoria.
- **Problemas de runtime:** quais do guia 06 apareceram e quais foram novos (estes vão para o guia).
- **Wraps do jogo:** quais e por quê.
- **Datas:** o que foi feito em cada data, e o que mais custou.
