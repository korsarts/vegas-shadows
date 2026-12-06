# Vegas Shadows — referência técnica

Conhecimento estável sobre a engine, as dependências e o porte. A §2 descreve o código atual. As §1 e §3 vêm do plano rev. 4, sem alteração; onde a implementação mudou depois, vale a decisão citada em [DECISOES.md](DECISOES.md).

Referências `arquivo:linha`: **DR** = Depth Resolve (relativas a `third_party/fnv-depth-resolve/`; `main.cpp` = `DepthResolve/main.cpp`), **VPAO** = Vanilla Plus AO (relativas a `third_party/fnv-vanilla-plus-ao/VanillaPlusAO/`), **VS** = Vegas Shaders (relativas a `third_party/VegasShaders/src/`). Commits fixados: DR `2140d27` (v1.3.1), VPAO `b1e4a88` (v1.0.3), VS `4d06d96`.

Para um endereço, offset ou slot de vtable que não esteja aqui, use o agente `referencia-engine`. Endereço novo confirmado entra na §4.

---

## 1. Dependências, base de código e incompatibilidades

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

## 2. Arquitetura atual (`VegasShadows/src/`, 2026-12-06)

```
VegasShadows/
├─ CMakeLists.txt, cmake/clang-cl-xwin.cmake   build no Fedora (clang-cl + lld-link + xwin, D3)
├─ external/            código vendorizado do DR/VPAO (não editar; árvore única de headers = a do VPAO, D4)
├─ package/             NVSE/Plugins (INI de referência), MCM/VegasShadows.json (+ Translations), fomod/info.xml
├─ tests/               local (fora do git): fake_vs
└─ src/
   ├─ Main.cpp              NVSEPlugin_Query/Load; exige DR e Shader Loader, recusa VS/NVR; DeferredInit cria o efeito e o hook
   ├─ Version.hpp           versão inteira major*10000 + minor*100 + patch (D20)
   ├─ Settings.cpp/.hpp     CustomGameSetting iVS*/fVS* lidos do VegasShadows.ini; presets (D32); migração de chaves
   ├─ Game/World.hpp        TES, Sky, SkyObject, células, refs, GridCellArray, TimeGlobals, BSFadeNode… (ASSERT_OFFSET)
   ├─ ShadowFrame.hpp       estado do frame (sol, cascatas, kCamPos) calculado no hook e lido pelo efeito
   ├─ Sun.cpp               direção/força do sol ou da lua, quantização e glide opcionais (D13, D34)
   ├─ Cascades.cpp          4 cascatas: splits, cascata 0 fixa (D36), 1–3 centradas na câmera (D46), texel snap
   ├─ CasterWalk.cpp        travessia (células, atores, SpeedTree, LOD) com máscara de cascatas e origem do caster
   ├─ CasterDraw.cpp        desenho no atlas: estático, alpha, skinned, folhas, LOD de terreno (0xE745A0/0xE74840)
   ├─ ShadowMaps.cpp        hook 0x00870C3C (D7), atlas R32F + D24S8, agenda de redesenho (D39, D41), reset do device
   ├─ StaticCache.cpp       cache da camada estática das cascatas 1–3, opcional e desligado (iVSStaticCache, D48–D50)
   ├─ StaticProbe.cpp       sonda de diagnóstico da camada estática (iVSFrameStats, v0.2 passo 4)
   ├─ ApplyEffect.cpp       ImageSpaceEffect registrado com PrependPostDepthEffect (D2); orquestra a cadeia de tela
   ├─ FullscreenPass.cpp    passes de tela pelo device (máscara, temporal, blur), fora do ImageSpaceEffect (D17)
   ├─ ImageSpaceShaderEx.hpp ImageSpaceShader próprio (modelo VPAO) com o blend multiplicativo do Apply (D5)
   ├─ GpuTimer.cpp          timestamps D3D por pass, sem stall (D38)
   ├─ FrameStats.cpp        linhas [stats], [sol], [sombra], [gpu], [origem], [stale]… por intervalo (iVSFrameStats)
   ├─ StackGuard.cpp        captura de estouro de pilha → logs\VegasShadows_pilha.log (0.1.12)
   └─ Shaders/              Common.hlsli; VSMask, VSTemporal, VSBlur, VSApply; VSShadowMap(+Alpha, Skinned, Leaf, LodLand);
                            VSCacheCopy. Cada um vira IS<nome>.vso/.pso
```

`tools/`: `build.sh`, `fxc.sh` + `fxcw`, `fetch-deps.sh`, `gen-mcm.py` (gera o JSON do MCM), `package.sh`, `deploy.sh` (local), `build-dr/` (rebuild do DR + patches).

**Cadeia do efeito hoje:** máscara (G16R16F: R = luz, G = depth linear) → temporal (D34) → blur bilateral separável H+V (D21) → apply pela engine com blend multiplicativo (D5). Máscara, temporal e blur são passes manuais (D17).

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

## 4. Endereços e offsets confirmados depois do plano

Registre aqui: endereço/offset, o que é, fonte e como foi validado (D9). A §3 e as decisões já trazem os do porte inicial.

- `0x00871290` = `TESMain::DrawWorld_UpdateOffscreenBuffers`, que chama a renderização vanilla em `0x871A50` (descoberto na Fase 1; ver [historico/mudancas-no-plano.md](historico/mudancas-no-plano.md)).
- `NiTimeController`: alvo `+0x2C`, próximo `+0x30`, sem fonte; validado em runtime (D47).
