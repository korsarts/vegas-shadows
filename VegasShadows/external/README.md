# Código de terceiros (GPLv3)

Cópias sem alteração, fixadas por commit. Não editar aqui: para atualizar, rode
`tools/fetch-deps.sh` com o novo commit e copie de novo.

| Pasta | Origem | Commit |
|---|---|---|
| `dr/shared`, `dr/nvse`, `dr/internal/Game` | github.com/pr0bability/fnv-depth-resolve (`shared/`, `nvse/`, `DepthResolve/internal/Game/`) | `2140d27` (v1.3.1) |
| `vpao/internal`, `vpao/Defines.hpp` | github.com/pr0bability/fnv-vanilla-plus-ao (`VanillaPlusAO/internal/`, `shared/Defines.hpp`) | `b1e4a88` (v1.0.3) |

A árvore `vpao/internal/Game` é uma evolução da do DR: vários headers em comum
diferem (BSShader, BSShaderManager, ImageSpaceEffect, ImageSpaceManager,
ImageSpaceShaderParam, ImageSpaceTexture…). Na Fase 0 só `dr/` é compilado.
A escolha de uma árvore única (provavelmente a do VPAO, completada com o que só
existe no DR) fica para a Fase 1, quando o efeito de tela entrar.

Créditos: pr0bability (Depth Resolve, Vanilla Plus AO).
