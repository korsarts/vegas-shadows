# Código de terceiros (GPLv3)

Cópias sem alteração, fixadas por commit. Não editar aqui: para atualizar, rode
`tools/fetch-deps.sh` com o novo commit e copie de novo.

| Pasta | Origem | Commit |
|---|---|---|
| `dr/shared`, `dr/nvse`, `dr/internal/Game` | github.com/pr0bability/fnv-depth-resolve (`shared/`, `nvse/`, `DepthResolve/internal/Game/`) | `2140d27` (v1.3.1) |
| `vpao/internal`, `vpao/Defines.hpp` | github.com/pr0bability/fnv-vanilla-plus-ao (`VanillaPlusAO/internal/`, `shared/Defines.hpp`) | `b1e4a88` (v1.0.3) |

A árvore `vpao/internal/Game` é uma evolução da do DR e contém todos os arquivos
dela (vários com mudanças: BSShader, BSShaderManager, ImageSpaceEffect,
ImageSpaceManager…), mais ImageSpaceShader, ShadowSceneNode/Light, BSFogProperty etc.
O `vpao/Defines.hpp` também cobre o `dr/shared/Defines.hpp`.

**Desde a Fase 1 a árvore compilada é a do VPAO** (`vpao/internal`, com
`/FI vpao/Defines.hpp`). Do DR são usados só `dr/shared` (SafeWrite, DebugLog) e
`dr/nvse`; `dr/internal/Game` fica apenas como referência. A lista de `.cpp`
compilados está em `CMakeLists.txt` (`GAME_SOURCES`): `ImageSpaceShader.cpp` fica de
fora (caminho `VPAO\` fixo; o carregador próprio está em `src/ImageSpaceShaderEx.hpp`).

Créditos: pr0bability (Depth Resolve, Vanilla Plus AO).
