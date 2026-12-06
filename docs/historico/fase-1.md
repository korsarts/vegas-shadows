# Fase 1 — Pipeline de ponta a ponta sem sombra (2026-12-03)

- `ImageSpaceEffect` no modelo do VPAO, registrado com `PrependPostDepthEffect`, com blend multiplicativo e modos debug (D4, D5, D6).
- Shader Loader com listener de recarga, callback de reset do device e hook em `0x00870C3C` com trava de 1×/frame (D7, D8).
- Confirmado: o efeito roda em todo frame de exterior, o viewmodel fica fora do INTZ e o hook não roda no cubemap do RTR.
- Sem testes numerados.

Decisões em [../DECISOES.md](../DECISOES.md). Mudanças no plano em [mudancas-no-plano.md](mudancas-no-plano.md).

<!-- Abaixo: texto original do antigo VegasShadows-Progresso.md, sem alteração. -->

### Fase 1 — Pipeline de ponta a ponta sem sombra (2026-12-03)
Commit: `e9823b5` (feito no branch `fase-1`, já integrado ao `master`).

**Entregue:**
- Árvore única de headers: a do VPAO (decisão D4). `GAME_SOURCES` no CMake; `external/README.md` atualizado.
- `ImageSpaceEffect` próprio (`src/ApplyEffect.cpp`), registrado com `PrependPostDepthEffect`. Cadeia **Mask → Apply** com máscara G16R16F e o INTZ como entrada.
- Aplicação por **blend multiplicativo** (`src/ImageSpaceShaderEx.hpp`, decisão D5).
- Modos debug ao vivo: `SetGS iVSDebugMode 1` (depth linear), `2` (grade de 1 m fixa no mundo), `3` (xadrez, teste de blend). Outras opções: `iVSEnabled`, `iVSApplyMode`, `iVSFrameStats` (`src/Settings.cpp`).
- Shaders `src/Shaders/*.hlsl` compilados no build para `build/vs/shaders/` e copiados pelo `tools/deploy.sh` para `Shaders/Loose/VegasShadows/`. Listener `"Shader Loader"` tipo 0 recarrega os shaders.
- Callback de reset do device (`AddResetNotificationFunc`): atlas e cópia da cena liberados e recriados; máscara recriada se a resolução mudar.
- Hook em `0x00870C3C` (`src/ShadowMaps.cpp`, decisão D7): atlas 4096² R32F + D24S8 só limpo, com save/restore de RT0–3, DS, viewport, scissor e máscara de cor, e trava de 1×/frame.
- Estatísticas por intervalo no log (`src/FrameStats.cpp`, linhas `[stats]`).

**Resultados no jogo** (Novac, perfil Viva New Vegas):
- Modo 0: imagem idêntica. Modos 1, 2 e 3 corretos; o xadrez do modo 3 cai só na geometria, com o céu intacto, o que confirma o blend.
- **O efeito roda sempre que o hook roda:** contagens iguais em todos os intervalos de exterior. O risco do `bSetupWaterRefractionDepth` não se confirmou.
- **O hook roda 1×/frame**, também com o Real Time Reflections ativo; a trava só atuou em transições de load.
- **O viewmodel fica fora do INTZ:** é desenhado depois do efeito (visto no modo 1).
- **A view D3D do jogo já é relativa à câmera** (translação 0). A posição no mundo vem de `BSShaderManager::pCamera->m_kWorld` (decisão D8).
- **Projeção no efeito:** a do mundo, perspectiva com depth invertido (`_33 ≈ −1,4e−5`, `_43 ≈ 5`). FOV 96,4° h × 64,4° v em 16:9.
- **Interior:** o efeito e o atlas desligam e voltam ao sair. **Pip-Boy e menus** (Real Time Menus): o efeito continua.
- **Outro plugin já encadeia `0x00870C3C`** (destino `0x09EA95E0`); o encadeamento funciona.

**Problemas encontrados e corrigidos durante a fase:**
- `SetGS` respondia "UNKNOWN TYPE": as opções usavam os prefixos `b`/`u`. Agora usam `i` (decisão D6).
- A grade do modo 2 usava a posição da câmera tirada da view, que dava (0, 0, 0). Agora usa o `NiCamera`.
- O plano B (`iVSApplyMode 1`) sobrescrevia a cena com branco porque a cópia não era criada. Agora cai no blend quando não há cópia, e o log diz onde a cópia falhou. A causa não foi investigada: o blend resolveu.
- `ScreenSize` em c7 não era usado no Apply, e o compilador pôs constantes `def` em c7. Foi removido.
