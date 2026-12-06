# Plano rev. 4 — arquivo (congelado em 2026-12-06)

Cópia sem alteração do antigo `VegasShadows-Plano.md`, como estava na reorganização dos docs (D54). Não edite. O plano vivo é [../PLANO.md](../PLANO.md); dependências, arquitetura e a tabela de peças técnicas estão em [../REFERENCIA.md](../REFERENCIA.md).

Os links do texto para `VegasShadows-Progresso.md` apontam para o arquivo antigo. O conteúdo dele está nesta pasta (`fase-N.md`, `v0.1-validacao.md`, `v0.2.md`), em [../DECISOES.md](../DECISOES.md) e em [mudancas-no-plano.md](mudancas-no-plano.md).

<!-- Abaixo: texto original, sem alteração. -->

# Vegas Shadows — plano de implementação (rev. 4)

Uma DLL xNVSE pequena e independente que coloca sombras em tempo real no Fallout: New Vegas e nada mais. Ela usa o **Depth Resolve** para obter a profundidade da cena e o ponto de inserção do efeito.

> **Base deste plano.** Projeto novo, escrito do zero sobre o Depth Resolve (`github.com/pr0bability/fnv-depth-resolve`, commit `2140d27`, v1.3.1, GPLv3).
> O **Vanilla Plus AO** (`github.com/pr0bability/fnv-vanilla-plus-ao`, commit `b1e4a88`, v1.0.3, GPLv3, mesmo autor do DR) é o **modelo do efeito de tela**: ele já cria um `ImageSpaceEffect`, o registra no DR, carrega shaders pelo Shader Loader, trata o reset do device e expõe as opções no MCM.
> O Vegas Shaders (`github.com/adeesababa/VegasShaders`, commit `4d06d96`) entra **só como referência** para portar a lógica de sombra do sol.
> Referências `arquivo:linha` com prefixo **DR** apontam para o Depth Resolve (relativas a `src/`), **VPAO** para o Vanilla Plus AO (relativas a `VanillaPlusAO/`) e **VS** para o Vegas Shaders (relativas a `src/`).
>
> **O que mudou em relação à rev. 3** (revisão feita contra o fonte do DR e do VPAO e contra os mods instalados no perfil Viva New Vegas):
> - o construtor de `ImageSpaceEffect` é conhecido (`0xBA4080`); o risco da "vtable clonada sem construtor" saiu;
> - o DR passa o mesmo render target como origem e destino, então o efeito vira uma cadeia **máscara → blur → aplicar**, sem ler e escrever a mesma textura;
> - registro com `PrependPostDepthEffect`, para a sombra rodar antes do AO do VPAO;
> - reset do device, Shader Loader como API (com recarga a quente) e configuração ao vivo pelo MCM;
> - integração com mods instalados: Real Time Menus, Real Time Reflections, MoonlightNVSE/Climate Control, névoa, MSAA 8×, B42 Optics, Smooth Terrain.
>
> A rev. 2 (cortar o VS até sobrar a sombra) foi descartada na rev. 3: código grande, emaranhado e com build só em MSVC v142.
>
> **Progresso, decisões e mudanças** ficam em [VegasShadows-Progresso.md](VegasShadows-Progresso.md). Este arquivo é só o plano.

---

## 1. Ideia e decisões

- **O que o Depth Resolve fornece:**
  - **Profundidade da cena:** uma textura INTZ com o depth real. É obtida chamando a função do jogo `ImageSpaceManager::GetDepthTexture` (`0xB54090`), que o DR redireciona (DR `DepthResolve/main.cpp:61`, `:293`). Não depende de nenhuma API própria do DR.
  - **Ponto de inserção:** o DR exporta `PrependPostDepthEffect` e `AppendPostDepthEffect(ImageSpaceEffect*)` (DR `main.cpp:362-374`). Os efeitos rodam **logo depois da resolução do depth e antes da água e dos transparentes** (DR `main.cpp:112-132`). Assim a sombra não cai sobre água, vidro nem partículas, um defeito clássico do pós-processo no fim do frame.
  - **Ordem:** usamos **Prepend**. O VPAO usa Append no `kMessage_DeferredInit`, e os plugins carregam em ordem alfabética (conferido no `nvse.log`). Com Append, o VegasShadows rodaria depois do AO. Com Prepend, a sombra entra antes e o AO, que reduz o efeito em pixels claros (`fLuminanceThreshold`), fica correto nas áreas sombreadas.
  - **Condição:** a lista de efeitos só roda quando o acumulador tem `bSetupWaterRefractionDepth` (DR `main.cpp:118`). A Fase 1 precisa confirmar que isso vale em todo frame de exterior.
- **Não substitui nenhum shader do jogo.** Os shaders do mod são compilados offline (`.vso`/`.pso`) e carregados pelas exportações `CreateVertexShader`/`CreatePixelShader` do Fallout Shader Loader, a partir de `Shaders\Loose\VegasShadows\` (VPAO `main.cpp:557-561`). O Shader Loader já é exigido pelo DR, e a mensagem `"Shader Loader"` tipo 0 permite **recarregar os shaders com o jogo aberto** (VPAO `main.cpp:505-515`, `:548`). Nada de VanillaPlus* ou do loader é sobrescrito.
- **Aplicação em screen-space** (estilo NVR clássico): reconstruir a posição a partir do depth, amostrar as cascatas e escurecer. Limitação aceita: escurece também a luz ambiente.
- **Base de código:** `shared/` e `DepthResolve/internal/Game/` do DR, complementados pelos headers do VPAO:
  - 157 headers Gamebryo/Bethesda do DR com layout conferido por `ASSERT_OFFSET`;
  - do VPAO (`internal/Game/Bethesda/`): `ImageSpaceShader`, `ImageSpaceShaderParam`, `ImageSpaceTexture`, `BSRenderedTexture`, `ShadowSceneNode`/`ShadowSceneLight`, `BSShaderPPLightingProperty`, `BSFogProperty`, `BSShaderManager`, `TESMain`, e `internal/Misc/CustomGameSetting.hpp`;
  - `ThisCall`/`CdeclCall` (`shared/Defines.hpp:42-60`);
  - `SafeWrite`/`ReplaceCall`/`ReplaceVirtualFunc` (`shared/SafeWrite/SafeWrite.hpp`);
  - `IDebugLog` e `BS_ALLOCATORS` (objetos do jogo sempre com `NiNew`, pelo alocador do jogo; o Psycho Engine Fixes troca o heap).
  - Sem assembly inline nem funções naked.
- **O que falta nos headers do DR e do VPAO e é preciso portar:** TES, Sky, Sun, TESObjectCELL, GridCellArray, PlayerCharacter, BGSTerrainManager, BSFadeNode/BSMultiBoundNode, BSTreeNode e NiDirectionalLight. Vêm do VS (`NewVegas/nvse/Game.h`, `GameNi.h`) ou dos headers do xNVSE, **só os campos usados**, no estilo `ASSERT_OFFSET` do DR.
- **Licença:** GPLv3 (DR, VPAO e VS são GPLv3). Fonte publicado, com créditos ao DR e ao VPAO (pr0bability) e ao TESReloaded/NVR/VS.

**Dependências em runtime:**
- xNVSE.
- Depth Resolve ≥ 1.3, que por sua vez exige LOD Flicker Fix (DR `main.cpp:385-415`). A versão é lida com o `NVSEPlugin_Query` do próprio DR, como o VPAO faz (VPAO `main.cpp:566-577`).
- Fallout Shader Loader ≥ 131, agora **dependência direta** (usamos as exportações dele). Instalado no perfil de teste: 1.40.
- GPU com RESZ (AMD/Intel, ou DXVK fora da faixa 2.6.2–2.7.0) ou Nvidia + NVAPI. O DR verifica e avisa sozinho.
- Opcional: The Mod Configuration Menu, para ajustar as opções no jogo.

**Incompatível com:** Vegas Shaders / NVR completos. Os dois desenham sombras e o VS também usa o sítio `0x00870C3C` (VS `core/HookConflict.cpp:103`). O Vegas Shadows detecta pelo **módulo carregado** (`GetModuleHandle`) e se desliga. Arquivos de configuração órfãos do NVR (por exemplo `VegasShaders.toml` em `Data/NVSE/Plugins`) não contam.

---

## 2. Arquitetura

```
VegasShadows/
├─ CMakeLists.txt + toolchain clang-cl/xwin       build no Fedora (plano B: VS2022 v143)
├─ external/
│  ├─ dr/        cópia fixada de shared/ + internal/Game/ do DR
│  ├─ vpao/      cópia fixada dos headers do VPAO que faltam no DR (ImageSpaceShader*, BSRenderedTexture, CustomGameSetting…)
│  └─ nvse/      PluginAPI.h
├─ src/
│  ├─ Main.cpp         NVSEPlugin_Query/Load; exige o DR e o Shader Loader (GetModuleHandle + GetProcAddress + versão);
│  │                   recusa rodar com VegasShaders.dll / NewVegasReloaded.dll; no DeferredInit cria o efeito,
│  │                   registra com PrependPostDepthEffect e o callback de reset do device
│  ├─ Game/            TES, Sky, Sun, Cell, GridCellArray, Player, BGSTerrainManager, BSFadeNode… (só os campos usados)
│  ├─ Settings.cpp     VegasShadows.ini + CustomGameSetting (ajuste ao vivo pelo MCM), perfis exterior/interior
│  ├─ Sun.cpp          direção do sol/lua, força pela cor real da luz, quantização + glide
│  ├─ Cascades.cpp     splits, esfera envolvente, texel snap, matrizes
│  ├─ CasterWalk.cpp   travessia do scene graph por cascata (pilha explícita, NiBound vs. planos)
│  ├─ CasterDraw.cpp   desenho com os buffers do jogo: opaco, alpha, skinned, SpeedTree, LOD
│  ├─ ShadowMaps.cpp   atlas R32F + D24S8, save/restore de estado D3D, hook de entrada, trava de 1×/frame,
│  │                   liberação/recriação no reset do device
│  ├─ ApplyEffect.cpp  ImageSpaceEffect (construtor do jogo + vtable própria), cadeia máscara → blur → aplicar
│  └─ Shaders/         HLSL → fxc offline → .vso/.pso
└─ package/            Data/NVSE/Plugins/VegasShadows.dll + .ini, Data/Shaders/Loose/VegasShadows/*.vso|pso,
                       Data/MCM/VegasShadows.json, FOMOD
```

**Fluxo de um frame (exterior):**
1. `DrawWorld` chama `0x00871290` em `0x00870C3C`. O nosso `ReplaceCall` intercepta: calcula o sol e as cascatas, percorre os casters, desenha o atlas, restaura o estado D3D e **chama o original**. O VS pula o corpo original; nós não. Uma trava garante **no máximo um atlas por frame, só no pass principal** (o Real Time Reflections renderiza um cubemap do jogador e outros mods podem renderizar a cena de novo).
2. O jogo desenha a cena opaca. O DR resolve o depth para a textura INTZ.
3. O DR chama o nosso efeito. Como origem e destino são o mesmo render target (DR `main.cpp:121-128`), o efeito não lê a cor da cena que vai escrever:
   - **máscara:** reconstrói a posição, amostra o atlas e grava a sombra num buffer próprio;
   - **blur:** suaviza a máscara respeitando as bordas de profundidade (corrige halos de MSAA e ruído do PCF);
   - **aplicar:** multiplica o render target pela máscara já tingida e atenuada.
4. O jogo desenha água, transparentes e image space (HDR, etc.) por cima.

---

## 3. Peças técnicas e de onde portar

| Peça | Como | Referência |
|---|---|---|
| **Entrada por frame** | `ReplaceCall(0x00870C3C, Hook)`. O hook desenha os mapas e chama o destino anterior (normalmente `0x00871290`), lido antes do patch para encadear com outros plugins. Trava por contador de frame: o atlas é desenhado uma vez e só no pass principal | VS `NewVegas/Hooks/Shadows.cpp:1-31`, `core/CpuSplit.h:135`; DR `SafeWrite.hpp:30-34` |
| **Direção do sol** | padrão: `−TES→directionalLight(+0x1C)→direction(+0xF0)`. De dia, em exterior: posição normalizada do disco do sol (`Sky(+0x28)→Sun→RootNode(+0x04)`). À noite: disco da lua (`Sky +0x30`), elevação ≥ 0,22. Vetor zero (load a frio) → (0,0,1). `dayLight` vem do horário de nascer/pôr do sol do Sky + `GameHour` | VS `core/ShaderManager.cpp:1100-1275`; `Sky::Get()` = `*(Sky**)0x11DEA20`, layout em `NewVegas/nvse/Game.h:676-784` |
| **Cores** | `Sky +0x6C` sunDirectional, `+0x60` sunAmbient, `+0x3C` skyUpper. Lidas já com os ajustes de MoonlightNVSE, Climate Control e Atmospheric Lighting Tweaks | VS `ShaderManager.cpp:1287-1301` |
| **Força da sombra e fade dia/noite** | `fade = smoothstep(0.32, 0.08, abs(dayLight − 0.5))` (1 = sem sombra) só para a transição do horizonte. A força vem da **razão entre a luz direcional e a ambiente** (`sunDirectional` vs. `sunAmbient`), não de uma fase da lua recalculada: o MoonlightNVSE já escala a luz noturna pela fase e o clima já escurece o sol em tempo nublado ou tempestade | VS `effects/ShadowsExteriors/ShadowsExterior.cpp:39-65` |
| **Estabilização do sol** | quantizar yaw/pitch em passos (15°) e deslizar entre passos (glide). Essencial contra o "swimming" | VS `ShadowsExterior.cpp:1556+` (`CalculateSmoothedSunDir`) |
| **Cascatas** | 4 splits `lambda·(log − uniforme) + uniforme`, lambda 0,9, de `near + 10` até `near + Distance`. Por cascata: os 8 cantos do frustum → esfera envolvente, raio `ceil(r·16)/16` × razão de FOV (`*(float*)0x1203160`); `D3DXMatrixLookAtRH` (up (0,0,1), ou +Y com o sol a pino) + `OrthoOffCenterRH(−r..r, 0, 2r)`; **texel snap** (projetar a origem, arredondar ao texel, corrigir `_41/_42`). Tudo em espaço do mundo relativo à câmera | VS `ShadowsExterior.cpp:1881-1941`, `:1973-2110` |
| **Atlas** | R32F de 2×res (res 1024–4096, 2048 por padrão), cascata *i* no quadrante `(i%2, i/2)` via viewport, depth-stencil D24S8 **sem MSAA** (o jogo pode estar com `iMultiSample=8`). Grava `z/w` como cor (sem PCF de hardware), depth bias 0 | VS `ShadowsExterior.cpp:899-927` |
| **Reset do device** | atlas, D24S8 e buffers da máscara ficam em `D3DPOOL_DEFAULT`: liberar antes do reset e recriar depois, via `NiDX9Renderer::AddResetNotificationFunc`. Sem isso, alt-tab ou mudança de resolução derrubam o jogo | DR `main.cpp:255-286`, `:356`; VPAO `main.cpp:471-489`, `:497` |
| **Travessia** | raízes: `TES→gridCellArray (+0x08)`, células `size×size` (land + `objectList`). Sem worldspace: `player→parentCell`. Depois o LOD: land `*(NiNode**)0x11D86A8`, objetos `0x11D8690`. Pilha explícita. Descarta: `APP_CULLED`, raio < MinRadius (escalado pela cascata), ref com `NotCastShadows`, **escala > 1000** (atores explodidos), shaders de refração/decal, BSFadeNode com fade < mínimo, LOD dentro das células carregadas. NiSwitchNode: só o filho ativo. O Smooth Terrain subdivide a malha do terreno: medir o custo e prever opção para desenhar o terreno só nas cascatas de longe | VS `core/ShadowSunCascades.cpp:85-274`, `core/ShadowManagerInternal.h:40-69`, `core/ShadowManager.cpp:922-975`; `Game.h:1138-1139` |
| **Desenho** | `NiGeometryData→m_pkBuffData` (`NiGeometryBufferData`: declaração, streams, VBChip, IB; layout já no DR). Streams próprios e depois as funções do jogo que só desenham, `0xE745A0` (shape) / `0xE74840` (strips), salvando/restaurando `m_usDirtyFlags`. VS/PS próprios por pass; c0 world, c4 viewproj, c8 ShadowData. Cull mode a partir do `NiStencilProperty` | VS `core/RenderPass.cpp:238-372` |
| **Atores (skinned)** | `CalculateBoneMatrixes` (`0x00E6FE30`); por partição, 3 linhas por osso a partir de c9, **declaradas como um único array** (bug com mais de 18 ossos). Respeitar as partições de desmembramento. Desenho via `0xE6D310` com o `BuffData` da partição. Ossos já em espaço do mundo relativo à câmera | VS `RenderPass.cpp:565-625`, `core/ShadowBoneUpload.h`, `NewVegas/nvse/GameNi.h:1061` |
| **Alpha (folhagem, cercas)** | `NiAlphaProperty` decide entre opaco e alpha. Textura difusa de `BSShaderPPLightingProperty::ppTextures[0]` em s0, filtro POINT; `discard` com alpha < 0,5. Opacos usam PS sem discard (mantém o early-Z) | VS `RenderPass.cpp:436-488`, `hlsl/NewVegas/Shaders/Shadows/ShadowMap.pso.hlsl`; header em VPAO `internal/Game/Bethesda/BSShaderPPLightingProperty.hpp` |
| **SpeedTree** | c63–64 eixos de billboard, c65 Rock `0x1200658`, c66 Rustle `0x1200668`, c67+ WindMatrices `0x1200688`, c83 leafBase; textura de `BSTreeNode→TreeModel→LeavesTexture`. O pass das folhas é escolhido por `m_eShaderType == kProp_SpeedTreeLeaf`. O hook `LeavesNodeName` do VS parece desnecessário | VS `RenderPass.cpp:638-688`, `Shaders/Includes/Speedtree.hlsl` |
| **LOD do terreno** | morph + `fLODLandDrop` (`0x11AD808`, lido em runtime) + raio carregado + posição da câmera em c140–145 | VS `RenderPass.cpp:703-729`, `GameNi.h:1085` |
| **Estado D3D** | salvar/restaurar RT0, depth-stencil, viewport, ZFUNC (a partir de `NiDX9Renderer::m_fZClear`), stencil, ALPHAREF, POINTSIZE. Render states pelo cache da engine (`BSRenderState` do DR / `NiDX9RenderState`) para não dessincronizar. Restaurar a constante compartilhada `ShadowData` | VS `ShadowManager.cpp:2449-2484`, `:3667-3683` |
| **Shader do mapa** | VS: ramo skinned (índices × 765,01, 4 ossos), SpeedTree, morph de LOD, world×viewproj, pancake `z = max(z, 0)`. PS: `z/w`, com e sem `discard`. Cerca de 70 linhas no total, sem vento e sem tecido | VS `Shaders/Shadows/ShadowMap.vso.hlsl` (196 linhas, ~60 essenciais), `ShadowMap.pso.hlsl` |
| **Efeito de aplicação** | objeto criado com `NiNew`, construtor do jogo `ThisCall(0xBA4080, pEffect)`, vtable de 8 entradas copiada e com as posições 1 (Render), 2 (Setup), 4/5 (Borrow/ReturnTextures), 6 (IsActive) e 7 (UpdateParams) trocadas. Shaders como `ImageSpaceShader` com a mesma técnica (VPAO `ImageSpaceShaderTemplate`). No `Setup`, `SetEffectCount(3)` + `SetEffect`/`SetEffectInputs`: máscara → blur → aplicar (saída 0). Buffers próprios (máscara em G16R16F ou R8, meia ou cheia resolução, configurável) entram em `BorrowTextures`. `IsActive` desliga quando o mundo não está sendo renderizado, e não "quando há menu aberto" | VPAO `main.cpp:64-110`, `:120-160`, `:168-215`, `:421-469`; DR `internal/Game/Bethesda/ImageSpaceEffect.hpp:12-38`, `main.cpp:121-132` |
| **Shader de máscara** | 1) linearizar o INTZ como o DOF do DR: `viewZ = n·f / (d·(f−n) + n)`, depth invertido, `d < 1e-7` = céu; 2) reconstruir a posição (matriz de projeção capturada em `Render`, como o VPAO faz em `SetProjMatrix`); 3) **normal por reconstrução de 3 amostras**, escolhendo em cada eixo o vizinho de menor diferença de profundidade (evita o erro de `ddx`/`ddy` nas bordas); 4) cascata escolhida pela distância ao centro de cada esfera, com faixa de transição `max(0.1r, min(HandoverBlend, r))`; 5) PCF 3×3 com pesos B-spline, preso ao quadrante; 6) bias: normal offset de 2,5 texels × (1 − N·L) + 0,0002 | DR `shaders/DOF.hlsl:55-68`, `main.cpp:185-201`; VPAO `main.cpp:158-166`; VS `hlsl/NewVegas/Effects/SunShadows.fx.hlsl:152-274`, `Shaders/Includes/Shadow.hlsl:528+` |
| **Blur e aplicação** | blur separável (vertical + horizontal, ou um pass só) com peso por diferença de profundidade, como o `ISSAOBlur` do VPAO. Aplicar: `s = lerp(1, s, fade · força)`, **atenuada pela névoa** (`BSFogProperty` de `ShadowSceneNode::GetFogProperty(BSShaderManager::GetFogIndex())`: início, fim e potência), `lerp(1 − Darkness, 1, s)`, tingida com a cor do céu em gama 2.2. A atenuação ambiente usa as cores do Sky como constantes, não a cor da cena | VPAO `main.cpp:180-199`, `:253-266`; VS `Effects/ShadowsExteriors.fx.hlsl:55-95` |
| **Configuração ao vivo** | cada opção é um `CustomGameSetting` (`Initialize` em `0x40C150`) inicializado a partir do INI; o MCM edita o game setting e grava no INI pelo JSON. Perfis exterior/interior escolhidos por `BSShaderManager::bIsInInterior` | VPAO `internal/Misc/CustomGameSetting.hpp`, `main.cpp:36-45`, `:217-224`, `:398-418`, `MCM/VanillaPlusAO.json` |

---

## 4. Fases

### Fase 0 — Ambiente e esqueleto (3–4 dias) — ✅ concluída em 2026-12-03
- [x] Toolchain clang-cl + xwin + CMake/Ninja no Fedora; fxc no Wine.
- [x] Marco de validação: Depth Resolve recompilado e testado no jogo.
- [x] DLL vazia testada: dependências, conflito com o VS e DR desatualizado.
- Detalhes e resultados em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#fase-0--ambiente-e-esqueleto-2026-12-02--2026-12-03).

### Fase 1 — Pipeline de ponta a ponta sem sombra (1–2 dias) — ✅ concluída em 2026-12-03
- [x] `ImageSpaceEffect` no modelo do VPAO, registrado com `PrependPostDepthEffect`; modos debug (depth, posição reconstruída, blend).
- [x] Shaders pelo Shader Loader, com listener de recarga (gatilho do SL não testado).
- [x] Callback de reset do device.
- [x] Hook em `0x00870C3C`: atlas vazio + save/restore de estado + trava de 1×/frame; imagem idêntica.
- [x] Verificações: o efeito roda em todo frame de exterior; viewmodel fora do INTZ; o hook não roda no cubemap do RTR.
- [x] O efeito para fora do mundo e em interiores, e continua com o Pip-Boy e os menus (Real Time Menus).
- Detalhes, resultados e pendências (água, reset real) em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#fase-1--pipeline-de-ponta-a-ponta-sem-sombra-2026-12-03).

### Fase 2 — Primeira sombra real (5–7 dias) — ✅ concluída em 2026-12-03
- [x] Direção do sol, força pela cor real da luz, fade no horizonte e **só a cascata Near**.
- [x] Travessia das células carregadas, **só geometria estática opaca**.
- [x] Cadeia máscara → blur → aplicar, com PCF, bias e atenuação pela névoa. Modos debug que mostram o atlas e a máscara.
- Detalhes, decisões (D9–D19) e pendências (interior, névoa, noite) em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#fase-2--primeira-sombra-real-2026-12-03).

### Fase 3 — Qualidade (4–6 dias) — ✅ concluída em 2026-12-03
- [x] 4 cascatas + transição, texel snap, quantização e glide do sol, ajuste de FOV na mira, sol a pino; lua à noite.
- [x] Alpha test (folhagem e cercas) e terreno das células.
- [x] Atores skinned: NPCs, criaturas e o jogador (1ª pessoa via Enhanced Camera).
- [x] Blur separável que respeita bordas; fade por distância no fim do alcance (antecipado da Fase 4).
- Detalhes, decisões (D20–D22) e pendências (glide em degraus, custo de CPU com muitos atores, scope do B42) em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#fase-3--qualidade-2026-12-03--2026-12-03).

### Fase 4 — Mundo distante e árvores (3–5 dias) — ✅ concluída em 2026-12-03
- [x] SpeedTree (troncos e folhas).
- [x] LOD de terreno com land drop; LOD de objetos com poda nas células carregadas.
- [x] Acne de longe e das rampas (normal offset, slope bias no atlas, piso da inclinação).
- [x] Fim do alcance: fade suave da sombra perto de `Distance` (feito na Fase 3, 0.0.11).
- Detalhes, decisões (D23–D31) e pendências (LOD de objetos sem teste, parede em dois tons) em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#fase-4--mundo-distante-e-árvores-2026-12-03--2026-12-03).
- ⇒ Com a Fase 5: **v0.1 publicável (só exteriores).**

### Fase 5 — Configuração e pacote (1–2 dias) — ✅ concluída em 2026-12-05
- [x] INI de referência, `CustomGameSetting`, MCM (só inglês) e presets Low/Medium/High/Ultra; resolução do atlas ao vivo.
- [x] README (requisitos, incompatibilidades, sombras vanilla e de copa, limitações, créditos) e LICENSE (GPLv3).
- [x] Pacote zip com `fomod/info.xml` (`tools/package.sh`), sem instalador com escolhas.
- Detalhes, decisões (D32–D36, com acúmulo temporal e cascata 0 fixa fora do plano) e pendências em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#fase-5--configuração-e-pacote-2026-12-03--2026-12-05).

### Validação da v0.1 — ✅ concluída em 2026-12-05
- [x] Tempo de GPU por pass com `D3DQUERYTYPE_TIMESTAMP` no log (critério 6).
- [x] Menos draws no atlas: cascatas de longe alternadas, cascata 1 a cada 2 frames, tamanho mínimo por cascata, Alto como padrão.
- [x] Release 0.1.7 (pacote em `build/package/`), sem os critérios 5 e 6 nem os 30 min por locação (D43).
- Detalhes, decisões (D38–D43) e testes (28º a 31º) em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#validação-da-v01-2026-12-05--2026-12-05).

### Fase 6 — Interiores (opcional, 5–8 dias)
- [ ] Lâmpadas próximas (`ShadowSceneNode→lights`), cubemaps R32F por lâmpada (`length(pos)/range`), rodízio de atualização das N mais relevantes.
- [ ] Lookup em screen-space somado por luminância, no mesmo efeito.
- Referências: VS `ShadowManager.cpp:1534-1980` (render dos cubemaps), `hlsl/NewVegas/Effects/PointShadows.fx.hlsl:100-145`, `core/PointShadowSchedule.h`; headers `ShadowSceneNode`/`ShadowSceneLight` do VPAO.

### v0.2 — ✅ concluída em 2026-12-06
- [x] Passos 0 e 1: `tools/gen-mcm.py` em dia e build de diagnóstico 0.1.8 (D44, 32º teste).
- [x] Passo 2: atores mais baratos, com tamanho mínimo das peças e paleta uma vez por frame (0.1.9, D45).
- [x] Passo 3: cascatas 1–3 centradas na câmera (0.1.10, D46, `iVSCascadeCenter` 1).
- [x] Passo 4: o que é estático de verdade (0.1.11, D47, D48).
- [x] Passo 5: cache de sombra estática como opção desligada (0.1.13–0.1.14, D49, D50).
- [x] Fora dos passos: fade do fim do alcance pela distância radial (0.1.15, D51).
- [x] Passo 8: release 0.2.0, com `iVSCascadeCenter` no MCM e README em dia, sem teste no jogo nem os critérios pendentes da v0.1 (D52). Os passos 6 (arma na sombra) e 7 (máscara em meia resolução) foram removidos.
- Detalhes, decisões (D44–D52) e testes (32º a 37º) em [VegasShadows-Progresso.md](VegasShadows-Progresso.md#v02-2026-12-05--2026-12-06).

### v0.3 — MCM reorganizado e opções por cascata e por tipo
Branch `v0.3`, aberto em 2026-12-06 a partir do `master` (`dbb3f35`). Builds 0.2.x; release 0.3.0. Os testes pendentes ficam em "Testes pendentes", abaixo, sem passo próprio.

- [ ] **Passo 1 — MCM reorganizado** (`tools/gen-mcm.py`, `package/MCM/`):
  - página 0 "Vegas Shadows" (ativa), só com texto (tipo 0): descrição curta, versão (o `gen-mcm.py` já recebe a versão inteira), requisitos (xNVSE, DR ≥ 1.3, Shader Loader), uma linha por submenu dizendo o que ele tem, e créditos;
  - submenus: Geral (ativar, preset, resolução, distância, cache estático), Cascatas, Objetos, Aparência (escuridão, cor do céu, faces de costas, nitidez do blur, temporal), Sol e bias, Depuração;
  - no máximo 36 opções por página (limite do MCM Extender, `MenuReset.gek`: `SetMCMFloatMass 1 1 36`); página que passar disso se divide em duas;
  - nesta etapa só as opções que já existem; os passos 2 e 3 acrescentam as novas nas páginas Cascatas e Objetos.
- [ ] **Passo 2 — opções por cascata:**
  - **alcance:** fim de cada cascata em unidades (`fVSCascade1End`, `fVSCascade2End`; a 0 continua `fVSNearCascade`, a 3 continua `fVSDistance`); 0 = pelo λ, como hoje (`Cascades::Compute`);
  - **tamanho mínimo:** 4 valores, `fVSMinRadius0..3`, no lugar de `fVSMinRadiusTexels`/`Mid`/`Far` (`CasterWalk::Options::fMinRadiusTexels[4]`);
  - **intervalo:** `iVSInterval1..3` (1–4) no lugar de `iVSMidCascadeInterval`/`iVSFarCascadeInterval`; a cascata 0 é redesenhada todo frame; fases deslocadas para que, quando der, duas cascatas de longe não caiam no mesmo frame (o que a alternância de hoje faz, D39);
  - **migração:** sem as chaves novas no INI, o `Settings::Load` lê as antigas; presets, `ApplyPresetIfChanged` e o "opção mudou → preset 0" passam às chaves novas; INI de referência e README em dia.
- [ ] **Passo 3 — opções por tipo de objeto:**
  - **tipos:** estáticos, dinâmicos (portas, itens, MSTT), NPCs e criaturas, jogador, troncos e galhos, folhas, terreno, LOD de terreno, LOD de objetos;
  - **cascatas:** uma máscara de 4 bits por tipo (`iVS<Tipo>Cascades`, 0 = desligado), que junta o liga/desliga e a faixa; no MCM, uma lista de 16 itens, com o índice igual à máscara;
  - **substitui** `iVSActorShadows`, `iVSTreeShadows`, `iVSTerrainCascades`, `iVSLodTerrain` e `iVSLodObjects`, com migração das chaves antigas no `Settings::Load` ("N da última" vira a máscara das N últimas);
  - **tamanho mínimo:** multiplicador por tipo sobre o tamanho mínimo da cascata (`fVS<Tipo>MinRadiusScale`); `fVSActorMinRadiusTexels` vira o multiplicador dos atores (D45);
  - **filtro:** em `CasterWalk::Collect`, pela `CasterSource` e pelos bits de ator e de árvore; as máscaras dos tipos estáticos entram na assinatura do cache estático (`ShadowMaps.cpp:445`);
  - **MCM:** 9 tipos × 2 opções + cabeçalhos ≤ 36, na página Objetos (dividida se ficar grande demais).
- [ ] **Passo 4 — release 0.3.0:** versão mínima da DLL no MCM, `fomod/info.xml`, README (tabela de presets e opções novas), `tools/package.sh`.

### Testes pendentes (sem etapa)
Valem para a versão em teste no momento; o resultado vai para o Progresso.

- [ ] Teste no jogo da última build: fade radial (0.1.15, D51), `iVSCascadeCenter` no MCM (0.2.0) e o que a v0.3 trouxer.
- [ ] Critério 5: reset real do device (alt-tab, mudança de resolução; o Psycho Engine Fixes instala hooks de reset e borderless) e load a frio em interior (sol = vetor zero → NaN).
- [ ] Critério 6: ≤ 2,5 ms de GPU no Alto em exterior, 1080p (2,2–3,3 ms no 31º teste; medição por pass no log desde a D38).
- [ ] Estabilidade: 30 min por locação, com o CrashLogger ativo, na load order atual.
- [ ] CPU do pass de atores: 0,76–0,94 ms contra a meta de 0,3 ms; metade é a `ComputePalette` (34º teste).
- [ ] Matriz: Strip, Goodsprings, Vault 21, Hoover Dam × meio-dia/pôr do sol/noite × 1ª/3ª pessoa × chuva/limpo/tempestade de poeira.
- [ ] Casos difíceis:
  - mira e scope (**B42 Optics**);
  - Pip-Boy e menus abertos com o **Real Time Menus** (a sombra não pode sumir);
  - VATS/killcam, fast travel;
  - **MSAA 0 e 8** (halos nas bordas);
  - névoa e distância (Dusty Distance, Climate Control);
  - noite com lua cheia e com lua nova (MoonlightNVSE);
  - sombra dupla sob árvores com as sombras de copa ligadas (Cloud Shadows);
  - cubemap do Real Time Reflections (o atlas não pode ser redesenhado);
  - com o VPAO ligado e desligado (ordem dos efeitos);
  - Lake Mead (a sombra não pode cair na água);
  - atores com muitos ossos ou desmembrados.

---

## 5. Critérios de pronto (v0.1)
1. Carrega só com xNVSE + Depth Resolve (e as dependências dele) + Shader Loader, **sem substituir nenhum shader do jogo**.
2. Com o VS/NVR presente, se desativa e escreve isso no log.
3. Sombra do sol estável (sem swimming ao mover a câmera, sem acne visível), que não cai sobre água e transparentes e some suavemente na névoa.
4. Continua visível com o Pip-Boy e os menus abertos (Real Time Menus) e roda antes do AO do VPAO.
5. Sobrevive a alt-tab e mudança de resolução (reset do device).
6. Custo ≤ 2,5 ms/frame em exterior e nenhum crash em 30 min por locação.
7. Fonte publicado sob GPLv3.

---

## 6. Riscos

| Risco | Prob. | Impacto | Mitigação |
|---|---|---|---|
| Toolchain clang-cl/xwin | ~~média~~ resolvido | médio | marco "recompilar o DR" na Fase 0; plano B: VM com VS2022 |
| Efeito de tela via DR | baixa | médio | construtor `0xBA4080` conhecido e modelo funcionando no VPAO; seguir a mesma estrutura |
| Efeito não roda em todo frame (`bSetupWaterRefractionDepth`) | ~~baixa~~ não ocorreu na Fase 1 | alto | verificar na Fase 1; alternativa: hook próprio logo depois do depth, no estilo de `FinishAccumulating_Standard_PostResolveDepth` (DR `main.cpp:112`) |
| Reset do device (alt-tab, resolução) | média | alto | `AddResetNotificationFunc` desde a Fase 1; teste fixo na matriz |
| Offsets das classes do mundo portados errados | média | alto | `ASSERT_OFFSET`, conferir com VS e xNVSE, logar valores no modo debug |
| Conflito no sítio `0x00870C3C` com outros plugins | baixa | médio | `ReplaceCall` encadeado (chamar o destino anterior) |
| Outros mods re-renderizando a cena (RTR, scopes) | média | médio | trava de 1×/frame e só no pass principal |
| Acne, swimming, pop entre cascatas | alta | médio | soluções já conhecidas do VS: texel snap, sol quantizado, normal offset, faixa de transição |
| Halos nas bordas com MSAA | alta | baixo | normal por 3 amostras e blur com peso de profundidade |
| Viewmodel fora do depth (arma "ao sol" na sombra) | confirmado na Fase 1 | baixo | limitação documentada no README (a correção saiu da v0.2) |
| Atores: limite de ossos, desmembramento | média | médio | array único de ossos, partições respeitadas |
| Escurecer o ambiente (limitação do screen-space) | certa | baixo | atenuar pela força da luz direcional e tingir com o céu; aceito na v1 |
| Mudança na API exportada do DR | baixa | médio | checar a versão mínima via `NVSEPlugin_Query`; o DR é pequeno e GPL (dá para fazer fork) |
| Performance da travessia em CPU (muitos objetos, terreno subdividido) | média | médio | MinRadius por cascata, LOD sem atores, cascata Far com 10× MinRadius (como o VS), opção de terreno só nas cascatas de longe |

---

## 7. Cronograma estimado

| Fase | Duração |
|---|---|
| 0 — Ambiente e esqueleto | 3–4 d |
| 1 — Pipeline sem sombra | 1–2 d |
| 2 — Primeira sombra | 5–7 d |
| 3 — Qualidade | 4–6 d |
| 4 — Distante e árvores | 3–5 d |
| 5 — Config e pacote | 1–2 d |
| **v0.1 (exteriores)** | **≈ 3–5 semanas** de trabalho focado |
| 6 — Interiores (opcional) | +1–1,5 semana |

---

## 8. Próximos passos imediatos
Fases 0 a 5, validação da v0.1 e v0.2 concluídas; releases 0.1.7 e 0.2.0 empacotadas (D43, D52). A v0.3 segue no branch `v0.3` (§4, "v0.3"): MCM reorganizado e opções por cascata e por tipo; os testes pendentes ficam em §4, "Testes pendentes (sem etapa)". Próximo: **passo 1, MCM reorganizado**.
