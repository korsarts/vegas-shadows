# Fase 2 — Primeira sombra real (2026-12-03)

- Direção e força do sol, cascata Near, travessia das células (só estático opaco), cadeia máscara → blur → aplicar com PCF, bias e névoa.
- Decisões D9–D19.
- Testes 1º a 4º, com numeração própria da fase; a global recomeça na Fase 3.

Decisões em [../DECISOES.md](../DECISOES.md). Mudanças no plano em [mudancas-no-plano.md](mudancas-no-plano.md).

<!-- Abaixo: texto original do antigo VegasShadows-Progresso.md, sem alteração. -->

### Fase 2 — Primeira sombra real (2026-12-03)
Branch `fase-2`.

**Entregue (compilado, ainda não testado no jogo):**
- `src/Game/World.hpp`: TES, Sky, SkyObject, células, refs, GridCellArray, TimeGlobals, BSFadeNode e NiSwitchNode, só os campos usados, com `ASSERT_OFFSET`. Também confere os offsets de `NiDX9Renderer::m_fZClear` e `m_pkRenderState` (D9).
- `src/Sun.cpp` (`SunLight`):
  - direção do sol: de dia, o disco do sol; nos outros casos, o inverso da luz direcional; vetor zero vira (0,0,1);
  - `dayLight`, fade dia/noite e fade no horizonte;
  - força = luz direcional / (direcional + ambiente).
- `src/Cascades.cpp`: cascata Near a partir do `NiCamera` do mundo (D10). Fatia de `near + 10` até `fVSNearDistance`, esfera envolvente, LookAt/Ortho e texel snap.
- `src/CasterWalk.cpp`: travessia das células carregadas com pilha explícita, culling contra a caixa da luz (D11) e raio mínimo em texels. Só geometria estática opaca (D12). Contadores por motivo de descarte.
- `src/CasterDraw.cpp` + `VSShadowMap.hlsl`: desenho com shaders próprios e as funções do jogo que só desenham. Estado pelo cache da engine (D14). Casters dos dois lados (D15).
- Efeito com 3 passes, **Mask → Blur → Apply**:
  - máscara com normal por 3 amostras, normal offset e PCF 3×3 B-spline;
  - blur bilateral 5×5 (D16);
  - aplicação com força × fade, névoa, `fVSDarkness` e tinta do céu.
- Modos debug: 4 (atlas), 5 (máscara crua), 6 (máscara com blur), 7 (área da cascata).
- Opções novas: `fVSNearDistance` (3000), `fVSDarkness` (0,6), `fVSMinRadiusTexels` (2), `fVSSkyTint` (0,5), `fVSBlurSharpness` (40), `iVSCascadeRes` (2048, só na carga).
- Log: linhas `[sombra]` (médias da travessia) e `[sol]` a cada intervalo; mensagem "TES validado" ou erro; "Primeiro atlas com sombra".
- Os registradores dos shaders foram conferidos na desmontagem: as constantes `def` ficam depois dos registradores enviados pela CPU.

**1º teste no jogo (0.0.3, Novac, nublado, 2026-12-03):**
- **O que funcionou:**
  - TES validado (`gridCells` lado 5);
  - sol `(0,81, −0,17, 0,56)`, força 0,53;
  - cascata com raio 4133 e texel 4,04;
  - travessia: 25 células, ~2350 refs (~1460 fora da caixa) e ~520 geometrias desenhadas por frame (máx. 691); descartes: ~570 por alpha, ~77 por tipo de shader.
- **Resultado na tela:** céu preto e nenhuma sombra, com e sem `iVSApplyMode 1`.
- **Modos debug:**
  - modo 1 (entrada 1 do Apply) correto;
  - modo 5 (entrada 4) mostrou uma textura de chão do jogo: o sampler não é ligado;
  - modo 6 (entrada 0, blur no índice 5) todo preto;
  - modo 4 azul uniforme.
- **Diagnóstico:** o `ImageSpaceEffect::Render` da engine só se comporta dentro do envelope usado pelo VPAO, que é 2 entradas por pass e `kTextures` com 4 posições. Nós usávamos 5 entradas e os índices 5 e 6. A causa exata não foi isolada (D17).

**Correção (0.0.4):**
- máscara e blur viraram passes manuais pelo device (`src/FullscreenPass.cpp`), e a engine só desenha o Apply (blur + depth, índices 2 e 3);
- máscara e blur passaram a ser texturas D3D próprias, liberadas e recriadas no reset;
- modos 4 e 5 saem do pass de blur;
- plano B removido (D18);
- `iVSDump 1` salva o atlas, a máscara e o blur em `.dds` na pasta do jogo;
- uma sonda única no `CasterDraw` loga o estado do device antes e depois da função de desenho do jogo, porque não está provado que o atlas recebe os casters.

**2º teste no jogo (0.0.4, Novac, 2026-12-03):**
- A cadeia nova funciona: céu normal no modo 0, e o modo 4 mostra o atlas no quadrado esquerdo. O bege do modo 6 é o 1.0 da máscara depois do HDR e do menu.
- **O atlas estava vazio.** A leitura do `VegasShadows_atlas.dds` achou 0 texels < 1.0 no quadrante Near, e a máscara saiu 1.0 em todos os pixels.
- **Sonda:**
  - a função de desenho do jogo não troca VS, PS, declaração, RT nem viewport;
  - mas o device estava com `zfunc 7` (GREATEREQUAL). O `BSRenderState` não aplicou o LESSEQUAL pedido, porque o jogo usa depth invertido.
- **Correção (0.0.5):** render states do pass do mapa direto no device, salvos e restaurados (D19).

**3º teste no jogo (0.0.5, Novac, 2026-12-03): primeira sombra.**
- A sonda confirma o estado do pass: `zfunc 4`, zenable 1, zwrite 1, cull NONE.
- O modo 4 mostra os prédios, cercas, pedras e veículos de Novac vistos de cima.
- Dump do atlas: 46,6 % dos texels do quadrante Near ocupados.
- Dump da máscara: 16 % dos pixels de geometria com alguma sombra e 14 % com sombra cheia, concentrados na faixa dos prédios. O chão perto da câmera fica claro, como esperado, porque o terreno ainda não faz sombra.
- O usuário viu sombra em alguns prédios no jogo.

**4º teste no jogo (0.0.5, modo 0, Novac, 2026-12-03): fase aprovada.**
- **Perto do meio-dia** (escada da cabeça do dinossauro): as sombras dos pilares e dos degraus nascem na base de cada objeto, sem vão nem deslocamento, e não há acne visível.
- **Fim do dia** (hotel): a sombra longa do prédio cai no chão com a borda definida, e o fade não cortou a sombra cedo demais.
- **Personagens e jogador em 3ª pessoa recebem sombra:** a aplicação é em screen space. Ainda não projetam sombra; isso fica para a Fase 3.
- O fim do alcance da cascata não aparece na tela, graças ao fade nos últimos 10 % da esfera.
- Custo baixo, sem medição formal.
- Pip-Boy aberto: a sombra continua.
- Não testados nesta fase (ficam nas pendências): interiores, névoa, noite.

**Problemas encontrados e corrigidos durante a fase:**
- O namespace `Sun` colidia com a classe `Sun` do jogo (declarada em `TESMain.hpp`). Virou `SunLight`.
- Os headers do `ShadowSceneNode` não compilam com o CRT do xwin (`_CoreCrtNonSecureSearchSortCompareFunction` em `BSSimpleArray`). A névoa passou a ser lida direto: `ShadowSceneNode[GetFogIndex()]+0x134`.
