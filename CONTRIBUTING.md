# Como contribuir

Contribuições são bem-vindas: correções, desempenho, novos jogos, documentação. Prefira mandar um pull request para cá em vez de manter um fork separado, para que todo mundo aproveite a melhoria.

## Antes de começar

- Leia o [README](README.md) para montar o ambiente e o [docs/README.md](docs/README.md) para entender a organização.
- Para mudanças grandes (um jogo novo, uma troca de arquitetura), abra uma issue antes, para combinar o caminho.

## Regras do projeto

- **Não edite `upstream/`.** O upstream é um submódulo fixo. O que o Switch precisa vai em `switch/`, nesta ordem de preferência ([docs/guia/02-build.md](docs/guia/02-build.md)):
  1. header sombra;
  2. header de compatibilidade;
  3. prelúdio;
  4. `--wrap` do linker;
  5. por último, um patch em `switch/patches/`.
- **Documente junto com o código.** Toda mudança que ensina algo vai para os docs no mesmo pull request:
  - o que vale para qualquer jogo vai em `docs/guia/`;
  - o que é de um jogo vai em `docs/jogos/<jogo>/`;
  - um arquivo novo ou movido em `switch/` também atualiza a classificação em [docs/guia/10-modulos.md](docs/guia/10-modulos.md).
- **Idioma:**
  - identificadores, nomes de arquivo, comentários de código e mensagens de commit em inglês;
  - docs e texto mostrado ao jogador em português.
- **Commits:** [Conventional Commits](https://www.conventionalcommits.org/), no imperativo, sem emoji e sem ponto final. Exemplo: `fix: keep device paths absolute in std::filesystem`.
- **Teste no console.** Diga no pull request em que console e firmware testou, e o que viu: fps, log, travadinhas. Uma mudança que não foi testada no console precisa dizer isso.

## O que nunca entra no repositório

- imagens de disco (ISO, CHD, BIN), código gerado a partir delas, ou qualquer arquivo do jogo;
- `.nro`, `.nsp` ou outros builds;
- chaves do console (`prod.keys`, `title.keys`);
- arte dos jogos (capas, logos).

O `.gitignore` já cobre isso. Confira o `git status` antes de abrir o pull request. Cada pessoa gera o próprio build a partir dos próprios discos; não poste builds nem links para eles em issues ou pull requests.

## Um jogo novo

1. Abra uma issue com o projeto de recompilação que você quer portar.
2. Copie [docs/jogos/\_modelo.md](docs/jogos/_modelo.md) para `docs/jogos/<jogo>/README.md` e preencha a avaliação ([docs/guia/00-avaliacao.md](docs/guia/00-avaliacao.md)).
3. Reaproveite os módulos genéricos de `switch/`. O que for só do jogo fica separado.
4. No fim, preencha a coluna do jogo na matriz de [docs/jogos/README.md](docs/jogos/README.md).

## Licença

O projeto é GPL-3.0, a mesma licença do GH Classic e do PS2Recomp, dos quais deriva ([LICENSE](LICENSE)). Ao mandar um pull request, você concorda que a sua contribuição seja publicada sob a GPL-3.0.
