# 00 - Avaliar um projeto de recompilação antes de portar

Antes de prometer um porte, abra o código e responda às perguntas abaixo. Uma estimativa feita só pelo README e pelo CMake costuma errar metade dos pontos. No GH Classic errou; a ficha dele tem as respostas: [jogos/gh-classic](../jogos/gh-classic/README.md).

Guarde as respostas na ficha do jogo ([modelo](../jogos/_modelo.md)). Com vários jogos avaliados, a matriz em [jogos/README.md](../jogos/README.md) mostra o que se repete, e é daí que sai o que dá para automatizar ([11-automacao.md](11-automacao.md)).

## Checklist

| Pergunta | Onde olhar | Por que importa no Switch |
|---|---|---|
| Qual API gráfica? | `grep -rl "vk[A-Z]\w*("`, includes de volk, GL ou D3D | Não há Vulkan nem D3D. Tudo vira deko3d ou GL ([07-renderer.md](07-renderer.md)); quanto mais isolada a API, menor a reescrita |
| O jogo desenha emulando o chip gráfico (GS, RDP, Xenos), traduzindo a API gráfica do console (GXM, GCM) ou por um renderer nativo? | procure "GS", "VU1", "RDP", `sceGxm`, interceptação de funções de render do engine | Emular o chip gráfico gasta a CPU, e a CPU do Switch é fraca. Um renderer nativo (o engine interceptado) é o caso bom. Traduzir a API do console (o caso do vitaRT) fica no meio: o custo é por desenho, e os shaders do console precisam ser traduzidos fora do console |
| De onde vêm os shaders? | GLSL no upstream, ou programas do console traduzidos (GXP, microcódigo de VU) | GLSL do upstream compila no build. Programas do console só aparecem quando o jogo os carrega: é preciso coletá-los jogando e traduzi-los no PC ([07-renderer.md](07-renderer.md)) |
| O upstream do recompilador está vivo e público? | o repositório, forks, o commit exato que o porte usa | O vitaRT, de que o God of War depende, saiu do GitHub em dezembro de 2026. Guarde uma cópia do commit usado |
| Existe uma fronteira limpa entre montar o quadro e desenhar? | uma struct de quadro ou lista de draws sem tipos da API | É onde o backend novo encaixa. Sem ela, o renderer inteiro vira trabalho de porte |
| Como a RAM do console original é emulada? | `new`/`malloc` contra `mmap` em endereço fixo, fastmem, SIGSEGV | O Horizon não tem sinais POSIX nem `mmap` em endereço escolhido. Fastmem por SIGSEGV exige reescrita |
| Como as threads do console original são emuladas? | scheduler, fibers, `ucontext`, `setjmp`, exceções | `ucontext` não existe no newlib. Troca de contexto por exceção C++ custa cerca de 14 µs no Switch ([03-sondagem.md](03-sondagem.md)) |
| Biblioteca de janela, entrada e áudio? | quantas funções distintas e em quantos arquivos | SDL3 e SDL2 existem para o Switch. Muitas chamadas espalhadas: porte o SDL em vez de reescrever |
| Já roda em ARM? | sse2neon, `aarch64` no CMake | Sem caminho ARM, todo intrínseco SSE vira trabalho. Mesmo com sse2neon, há armadilha ([06-runtime.md](06-runtime.md), problema 6) |
| Dependências escondidas no runtime? | includes nos headers públicos do runtime | Uma biblioteca de desktop puxada por um header (raylib, ImGui, FFmpeg) precisa de stubs ([02-build.md](02-build.md)) |
| Código só de um SO? | `grep "#if.*_WIN32\|__APPLE__\|__linux__"` | Cada trecho precisa de um caminho para o Switch |
| De onde vem o código do jogo? | o README e o script de build | Se é gerado do disco do usuário, a etapa de geração roda no PC ([05-codigo-gerado.md](05-codigo-gerado.md)) |
| Quanta memória ele pede? | tamanho da RAM emulada, caches, texturas | Um título tem cerca de 3,2 GB. Um applet (pelo Álbum) tem cerca de 442 MB |
| Quantas threads de CPU pesadas? | threads do runtime, decodificação, streaming | O jogo tem 3 núcleos, sem fatiamento de tempo entre mesma prioridade ([09-desempenho.md](09-desempenho.md)) |
| Como lê o disco? | leitura de imagem (ISO, CHD), setor por setor ou em blocos | Ler setor por setor do SD trava o jogo; o cache de disco resolve ([09-desempenho.md](09-desempenho.md)) |

## Como medir rápido

```sh
# Funções de SDL distintas e em quais arquivos
grep -rhoE "SDL_[A-Za-z]+\(" src | sort | uniq -c | sort -rn | wc -l
# Recursos de Vulkan usados (render pass, MSAA, compute...)
grep -o "VK_[A-Z_]*\|vkCmd[A-Za-z]*" src/host/*.cpp | awk -F: '{print $2}' | sort | uniq -c | sort -rn
# Código por plataforma
grep -rn "#if.*\(_WIN32\|__APPLE__\|__linux__\)" src | awk -F: '{print $1}' | sort | uniq -c | sort -rn
# Contagem de threads e pools
grep -rn "std::thread\|pthread_create\|hardware_concurrency" src | wc -l
```

## Ecossistema do Switch (dezembro de 2026)

- **Vulkan existe, mas fora do pacman.** O devkitPro não distribui Vulkan, e o deko3d diz não ser Vulkan. Mesmo assim, o porte do God of War (gow-nx) roda com o **NVK (Mesa) compilado para o Switch e ligado estaticamente** (`libnvk.a` + `libnvk_support.a`, carregado pelo Volk com `vk_icdGetInstanceProcAddr`, superfície `VK_NN_vi_surface`). Ninguém publica a receita do build do NVK. E o próprio gow-nx trocou para o deko3d na v1.4: o NVK custa ~6 ms de CPU por quadro com 800 desenhos ([jogos/god-of-war/renderer.md](../jogos/god-of-war/renderer.md)). As opções:
  - **deko3d:** API explícita parecida com Vulkan, shaders GLSL compilados pelo `uam`. Recomendado.
  - **NVK estático:** o renderer Vulkan do upstream quase sem mudança, com custo de CPU por comando e um driver que precisa ser compilado à mão. Precisa de `NVK_I_WANT_A_BROKEN_VULKAN_DRIVER=1`, senão não expõe o GM20B.
  - **OpenGL do switch-mesa 20.1:** mais CPU no driver, compila shader em tempo de execução.

  Os ports de recomp se dividem: DK64Recomp-NX e Bomberman64 usam GL; Lost Odyssey Recomp-NX e God of War Collection NX usam deko3d (o segundo também NVK).
- **SDL:** o pacman do devkitPro só tem SDL2 (2.28.5). O SDL3 existe na branch `switch-sdl-3.4` do repo `devkitPro/SDL`, que precisa ser compilada à mão ([02-build.md](02-build.md)).
- **Toolchain:** devkitA64 com GCC 16.1 e C++20 completo, newlib no lugar da glibc.
- **Memória:** um título (NSP ou NRO por title takeover) tem cerca de 3,2 GB; pelo Álbum (applet), cerca de 442 MB.
- **CPU:** 4 Cortex-A57, 3 para o jogo, 1020 MHz de fábrica. O próprio app pode subir para 1785 MHz (`clkrst`); o Mariko vai além com o sys-clk.
- **Recompiladores conhecidos com porte para o Switch:** PS2Recomp (GH Classic, este repositório), vitaRT (PS Vita, ARMv7 → C; God of War Collection NX), N64Recomp (DK64, Bomberman64), XenonRecomp (Lost Odyssey).
- **Referências de desempenho:** God of War II (vitaRT) segura 30 fps no clock de fábrica (CPU 1020) depois de otimizar o runtime ([jogos/god-of-war](../jogos/god-of-war/README.md)). Lost Odyssey Recomp (Xbox 360, deko3d) roda a cerca de 28 fps no clock padrão em 540p. Emuladores de PS2 no Switch precisam de overclock, e um recomp estático deve ir bem melhor. O GH Classic chegou a 30 fps estáveis na música.
