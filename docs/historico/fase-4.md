# Fase 4 — Mundo distante e árvores (2026-12-03)

- SpeedTree (troncos e folhas), LOD de terreno com land drop, LOD de objetos, acne de longe e das rampas, face de costas para o sol.
- Decisões D23–D31.
- Testes 8º a 20º (0.0.13 a 0.0.24). A seção já abre com um resumo próprio.

Decisões em [../DECISOES.md](../DECISOES.md). Mudanças no plano em [mudancas-no-plano.md](mudancas-no-plano.md).

<!-- Abaixo: texto original do antigo VegasShadows-Progresso.md, sem alteração. -->

### Fase 4 — Mundo distante e árvores (2026-12-03 → 2026-12-03)
**Resumo (fase encerrada pelo usuário em 2026-12-03):**
- **Entregue:**
  - SpeedTree: troncos pelo caminho estático (D23), folhas com shader próprio (D24);
  - terreno das células como caster (D25);
  - acne: normal offset × sen θ (D26), slope-scaled bias no atlas (D28), piso da inclinação (D29) e offset próprio por cascata na transição;
  - LOD de terreno com morph e land drop (D30) e LOD de objetos com poda nas células carregadas (0.0.22);
  - recarga dos shaders só no tipo 0 do Shader Loader (0.0.23), que acabou com a lentidão;
  - face de costas para o sol fora da máscara (D31, 0.0.24).
- **Testes:** 8º ao 20º no jogo (Goodsprings, RuinsOfJean).
- **Em aberto (viraram pendências):**
  - LOD de objetos sem teste no jogo;
  - parede em dois tons (20º teste);
  - sombra do LOD à direita da estrada em Goodsprings (15º teste) e o corte por pixel que foi revertido.

Branch `fase-4`. Passos, um build cada:
1. SpeedTree, troncos e folhas (0.0.13);
2. LOD de terreno, com morph e land drop (0.0.14);
3. LOD de objetos, sem sombra dupla dentro das células carregadas (0.0.15).

**Passo 1 — SpeedTree (0.0.13, aguardando teste):**
- **Troncos e galhos** (`PROP_SpeedTreeBranch` = 10): passam por `TestGeometry` e são desenhados no caminho estático opaco, sem vento (D23).
- **Folhas** (`PROP_SpeedTreeLeaf` = 6):
  - viram `Caster` com `eKind = kKind_Leaf` (o `bSkinned` passou a ser o enum `CasterKind`);
  - `leafBase` (float4[48]) vem de `SpeedTreeLeafShaderProperty +0x88 → LeafData +0x08`;
  - a textura das folhas vem de `BSTreeNode` (avô da geometria) `+0xE4 TreeModel → +0x30 LeavesTexture`;
  - offsets de uma fonte só (VS `GameNi.h:1109-1120`, `Game.h:1105-1114`); leitura num helper `noinline` dentro de `__try`, com a vtable do nó e do modelo validada no `.rdata` (`World::IsGameObject`);
  - folha sem `leafBase`, nó ou textura é descartada (`kReject_TreeData`).
- **Shader** `VSShadowMapLeaf.hlsl` (~107 instruções): porte do `SpeedTreeTransform` do VS (rustle em Z, rock em X, billboard e matriz de vento pelo peso). PS: o do alpha test.
- **Constantes** (D24): c9 right, c10 up, c11 rock (`0x1200658`), c12 rustle (`0x1200668`), c13–c28 vento (`0x1200688`), c29–c76 `leafBase`. Tudo dentro da faixa c0–c128 que o `Draw` já salva.
- Eixos de billboard de frente para o sol (`right = Z × sol`, `up = sol × right`), levados ao espaço do modelo por Rᵀ em cada geometria. O VS os usa direto no espaço do modelo, o que erra com a árvore girada.
- Desenho num 4º grupo por cascata, depois dos skinned (que usam os mesmos registradores c9+). Vento por lote; eixos, `leafBase` e textura por geometria.
- `CasterWalk::Collect` passou a receber `CasterWalk::Options`.
- Opção `iVSTreeShadows` (bit 1 = troncos, bit 2 = folhas; padrão 3).
- Log:
  - uma vez: ponteiros, `leafBase[0..1]` e declaração da primeira folha; declaração do primeiro tronco;
  - na linha `[sombra]`: troncos, folhas e "árvore sem dados".
- `render-reviewer`: sem bugs confirmados. Plausíveis, corrigidos:
  - o `leafBase` era copiado para o device fora do `__try` → as duas pontas (float 0 e 191) são lidas dentro do `__try`;
  - o avô aceito só por `IsFadeNode` podia ser um `BSFadeNode` comum (menor que 0xE4) → exige que o nó das folhas seja o 2º filho dele e que os dados da textura sejam objeto da engine.
  - Limitação registrada (D23): a sombra dos galhos fica parada com vento forte.
- A conferir no teste: o tipo do BLENDINDICES das folhas. O shader supõe FLOAT4 com índices inteiros; se vier D3DCOLOR, os cantos saem errados.

**8º teste no jogo (0.0.13, Goodsprings, 2026-12-03): árvores ok.**
- O usuário viu as árvores de Goodsprings com sombra correta. Não achou árvore de copa cheia para conferir o recorte das folhas.
- Sonda da folha: POSITION FLOAT3, NORMAL FLOAT3, TEXCOORD0 FLOAT2 e BLENDINDICES **FLOAT4**, como o shader supõe; `leafBase[0]` = (0; 29,7; 42,8; 0), com x e w nulos, como esperado.
- Sonda do tronco: a mesma declaração, mais TANGENT e BINORMAL, com BLENDINDICES FLOAT4 (é o vento dos galhos, que não usamos).
- 0 descartes "árvore sem dados". Por intervalo, 4–64 troncos e o mesmo número de folhas (uma geometria de cada por árvore).
- `iVSTreeShadows` funcionou no log, mas sem diferença visível para o usuário:
  - com 0: troncos 0, folhas 0, descartes "shader" 49;
  - com 1: troncos 5, folhas 0, "shader" 84.
  - Leitura: as árvores do deserto têm poucas folhas e troncos finos, e a sombra que se vê é sobretudo de estáticos.
- CPU: travessia 1,6–2,3 ms, atlas 1,3–2,4 ms, sem mudança relevante sobre a 0.0.12.
- **Terreno 0 em todos os intervalos, mesmo em Goodsprings**, exterior aberto com 25 células. A linha única "Terreno: primeira geometria" não aparece no log: nenhum terreno de célula foi aceito como caster. Conferir no passo 2.

**Diagnóstico do terreno das células (0.0.14, `d155bac`, aguardando teste):** build só de log. Não muda o que é desenhado.
- Já conferido, e não é a causa: o índice `kNode_Land = 2` (igual ao `kCellNode_Land` do VS, `nvse/Game.h:422`), o flag `BSSP_LANDSCAPE = 14` (igual ao `Landscape = 0x4000`, `nvse/Game.h:1068`) e o nó da célula em `+0xC4 → +0` (igual ao `structC4->niNode`).
- Diferença a observar: no terreno, o VS aceita qualquer propriedade de lighting (`uiShaderIndex` 0x1, 0x1D ou 0xF, `RenderPass.cpp:403-409`). Nós exigimos o flag `BSSP_LANDSCAPE`.
- `CasterWalk::LandStats` (em `Stats::kLand`) conta onde o terreno se perde: célula sem raiz, raiz com ≤ 2 filhos, filho 2 nulo ou que não é nó, culled, fora das caixas. Também conta nós e geometrias dentro do terreno, filhos podados (culled, caixas ou fade) e descartes próprios do terreno.
- Linha `[terreno]` por intervalo em `FrameStats.cpp`, com as médias por frame.
- Dump estrutural (`MaybeDumpLand` → `DumpLandCellImpl` noinline dentro de `__try`):
  - até 12 células distintas, uma a cada 120 frames, enquanto nenhum terreno for aceito;
  - por célula: cabeçalho (form ID, `pRenderData`, raiz, tamanhos do array de filhos) e os filhos da raiz (RTTI, culled, bound, máscara das caixas);
  - subárvore do filho 2 até a profundidade 4, com no máximo 40 linhas. Para cada geometria: shade (RTTI, tipo, índice, flags, landscape), buffer, verts e o resultado de `TestGeometry` como terreno e como estático.
- `render-reviewer`: sem achados. Atendido um detalhe: a soma de `LandStats` em `FrameStats` passou a copiar com `memcpy` em vez de indexar a struct como array.

**9º teste no jogo (0.0.14, Goodsprings e estrada ao sul, 2026-12-03): causa do terreno achada.**
- Linha `[terreno]`: 25 células por frame, todas em "fora das caixas"; 0 percorridas.
- Dump: a raiz da célula é um `NiNode` com 9 filhos, todos `NiNode` com bound de mundo **centro (0, 0, 0) e raio 1**. O bound desses nós de categoria não é atualizado pela engine, e o teste de caixa no filho 2 descartava a célula inteira.
- Embaixo do filho 2 está tudo certo: 4 `BSMultiBoundNode` (raio 1449–1603), cada um com um `NiTriStrips` de 289 verts. Shade `BSShaderPPLightingProperty`, tipo 8, índice 1, flags `00004001 00000020`, landscape sim. `TestGeometry` aceita como terreno e como estático.
- O VS passa a máscara direto aos filhos do nó do terreno, sem testar o bound dele (`ShadowSunCascades.cpp:116`).
- **Bug novo, visto pelo usuário:** ao meio-dia (sol usado (-0,07; -0,25; 0,97)), a estrada fica escura a partir de certa distância. O terreno em volta não escurece. Hipótese: acne nas cascatas de longe. A estrada é estática e sombreia a si mesma; o terreno ainda não era caster.
  - Bias constante 0,0002 em clip z ≈ 5 unidades na cascata 3 (2R = 26 220). Texel 12,8 unidades; o PCF 3×3 cobre ±19.
  - Normal offset 2,5 texels × `1 − N·L`. Numa rampa de 10° isso dá 0,015, contra 0,17 de sen θ.

**Correção do terreno e bias ao vivo (0.0.15, aguardando teste):**
- `WalkLand` não testa mais o bound do nó de categoria do terreno: passa `uiLandMask` direto ao `WalkTree`, e os `BSMultiBoundNode` são podados em `ChildMask`.
- Opções novas, ao vivo, com os padrões que mantêm a imagem da 0.0.14:
  - `fVSDepthBias` (0,0002, c28.z);
  - `fVSNormalOffset` (2,5 texels, c29);
  - `iVSSlopeMode` (0 = `1 − N·L`; 1 = sen θ; c1.y).
- O padrão só muda depois do teste.

**10º teste no jogo (0.0.15, estrada ao sul de Goodsprings, 2026-12-03): terreno ok, acne resolvida por opção.**
- O terreno entra como caster: "Terreno: primeira geometria … tipo 8, 289 verts" e linha `[terreno]` com 25 células percorridas, 87–89 geometrias por frame, 11–13 quadrantes podados pelas caixas e 0 descartes. Às 17h o relevo projeta sombra (modos 5 e 7).
- CPU: travessia 1,5–1,75 ms, atlas 2,0–2,7 ms, sem mudança relevante. Terreno 84–87 por frame na linha `[sombra]`.
- Ao meio-dia, o modo 5 mostra moiré no relevo distante e a estrada escura, na cascata mais longe (modo 7): acne.
  - `fVSDepthBias 0.0006`: resolve;
  - `iVSSlopeMode 1` (sen θ): resolve;
  - `fVSNormalOffset 4`: não resolve o terreno, mas parece melhorar superfícies verticais.

**Padrão fixado (0.0.16):** `iVSSlopeMode = 1` por padrão (D26); bias e normal offset seguem 0,0002 e 2,5. O dump estrutural do terreno saiu; os contadores `LandStats` e a linha `[terreno]` ficam.

**Crash no load com o Vegas Shadows ativo: a causa é do JIP (2026-12-03).**
- Sintoma: desde 12:53 todo save caía no load (antes, de forma intermitente às 00:49, 04:48 e 11:27). `EXCEPTION_ACCESS_VIOLATION` em `jip_nvse!AppendNameSuffix+0x11` ← `RegisterInsertObject` ← `Cmd_AttachModel_Execute`, por script do B42 BnB no `DoFinishLoadGame`. Sem o mod DEV o jogo carregava. O Vegas Shadows não aparece no calltrace.
- Causa: `AppendNameSuffix` (JIP LN 57.30, RVA `0x9F80`) copia o nome do nó com `movups xmm1,[eax]` e `movups xmm2,[eax+0x10]`, ou seja, **lê sempre 32 bytes**, qualquer que seja o tamanho do nome. O crash é na 2ª leitura (RVA `0x9F91`).
- Prova: nos 12 crash logs, `eax` (o nome) termina em `…FE4` ou `…FE8` e `edx` (o tamanho) vale 8–15. O nome fica a 0x18–0x1C bytes do fim de uma página comprometida da pool, e a leitura invade a página seguinte, que não está mapeada.
- Memória: 914 MiB de 4 GiB virtuais, sem pressão. As hipóteses de memória e de recursos do DeferredInit caem. O Vegas Shadows só desloca o layout das alocações da engine; com ele, as strings desse save caem na borda da página.
- O JIP não recebe atualização desde maio de 2024 (57.30 é a última versão). Correção: plugin separado `JIPNameSuffixFix` (D27).
- **Teste no jogo (JIPNameSuffixFix 1 + Vegas Shadows 0.0.16, 2026-12-03): o save abriu sem crash.**
  - `JIPNameSuffixFix.log`: JIP em `09AA0000`, "Assinatura ok (JIP 57.30). Patch aplicado". O xNVSE carregou o plugin.
  - Nenhum crash log novo desde 13:29. O Vegas Shadows rodou normalmente: 8 intervalos `[stats]`, hook = efeito = 586/600, travessia 1,45 ms, atlas 1,78 ms.
  - As peças do BnB (cartuchos, cilindro, coldre) aparecem normalmente nas armas.
- **Revisão dos crash logs restantes (2026-12-05):** nenhum crash log depois de 2026-12-03 13:29. Fora os 12 do JIP, há 6 de outras causas, e o Vegas Shadows não está no calltrace de nenhum deles:
  - 2026-12-02 21:29, 21:30, 21:34 e 21:46: `falloutnv 0x00834BE8` ← `psycho_engine_fixes 0x1008D00B` ← `0x008341B9` (às 21:30, exceção C++ `E06D7363` em `0x008343D1`, no mesmo caminho); 21:45: `0x00545CB0` com um NiNode do `ObjectLODRoot` em `eax`. Nos cinco, o `VegasShadows.dll` nem está na lista de módulos: só o DR 131 estava carregado.
  - 2026-12-03 02:35 (Vegas Shadows 0.0.5 carregado): access violation em `0x00C4B39A`, com `eax`, `ecx` e `esi` nulos, durante o update de um ator (`0x0086F7B0` → `0x0087C751` → `0x0091E262` → `0x008D6AA7`). Na pilha estão o "Traveling Merchant" (`MiddleHighProcess`, pacote `VCaravanFreesideToNovacStartAny5am`, editado pelo Trooper Uncut), o `NiControllerManager` dele e um cachorro do TLD_Travelers. É o update de jogo/animação, não o render: não passa pelo `0x00870C3C`. Não se repetiu.

**11º teste no jogo (0.0.16, RuinsOfJean −14 −5, meio-dia, 2026-12-03): acne nas rampas da cascata 1.**
- Sol usado (−0,13; −0,22; 0,97); raios 1771 / 3506 / 6094 / 13112; texels 0,86 / 1,71 / 2,98 / 6,40.
- Modo 7, na estrada que desce e na encosta à direita:
  - `fVSDepthBias 0.0002` + `iVSSlopeMode 1` (padrão): faixa escura na estrada e riscos na encosta. O slope 1 corrige só em parte;
  - `fVSDepthBias 0.0002` + `iVSSlopeMode 0`: bem pior;
  - `fVSDepthBias 0.0006`, com slope 0 ou 1: limpo. Mas esse bias descola a sombra na cascata 0 (D26).
- Leitura: acne de poucas unidades nas superfícies inclinadas em relação ao sol. Toda a compensação de inclinação vinha do normal offset, que depende da normal reconstruída do depth.

**Slope-scaled bias no atlas (0.0.17, `c10e46f`):**
- PS do atlas (`VSShadowMap.hlsl`, `VSShadowMapAlpha.hlsl`; o skinned e as folhas usam esses PS): z gravado + `k · min(max(|ddx z|, |ddy z|), teto)`. O hardware não aplica `D3DRS_SLOPESCALEDEPTHBIAS` ao R32F, porque o valor vem do PS. No alpha, as derivadas são calculadas antes do `discard`.
- PS c0 = (`fVSSlopeBias`, 8 / res). Ortho de 2R em xy e em z: 1 texel numa rampa de 45° varia 1/res em clip z, e o teto fica em tan θ = 8. `CasterDraw.cpp` salva c0 do PS, define por batch e restaura no fim.
- Opção `fVSSlopeBias` (texels, padrão 0 nessa versão).
- Modos debug: `9` = N·L da normal reconstruída; `10` = tom por cascata sem a sombra, com branco na faixa de transição. Passam crus pelo blur.
- `render-reviewer`: sem achados. Observação: no teto, o bias chega a k × 8 texels em paredes de raspão.

**12º teste no jogo (0.0.17, RuinsOfJean, meio-dia, 2026-12-03): slope bias 3 resolve quase tudo.**
- `fVSSlopeBias 3` tira quase todas as manchas; 1 e 2 tiram menos. Nenhuma sombra descolada.
- Modo 9: faces do terreno limpas, chapadas por triângulo (a geometria real). A normal reconstruída não é ruidosa perto. A estrada distante mostra degraus horizontais.
- Modo 10: a estrada que desce está na cascata 1. **O resto da acne com slope 3 cai na faixa de transição 0→1.**
- Causa provável: na transição, as duas cascatas eram amostradas com `lerp(offset0, offset1, blend)`. No começo da faixa, a cascata 1 recebia ≈ metade do normal offset de que precisa (texel 1,71 contra 0,86).

**0.0.18 (`c884b1f`):** `fVSSlopeBias = 3` por padrão (D28). Na faixa de transição, cada cascata é amostrada com o próprio normal offset (`VSMask.hlsl`, `SunLight`).

**13º teste no jogo (0.0.18, RuinsOfJean, 2026-12-03): sobra acne sutil no asfalto, só das 11h às 13h.**
- Nenhum outro problema nos itens do roteiro (sombra dupla ou vão na transição entre cascatas, paredes às 17h).
- Leitura: com o sol a pino, o asfalto tem inclinação ≈ 0 em relação ao sol. O normal offset (× sen θ) e o slope bias do atlas ficam ≈ 0, e sobra só o bias constante de 0,0002.

**Piso da inclinação (0.0.19):** opção `fVSSlopeMin` (0..1, c1.z da máscara). Em `SunLight`, `slope = max(slope, fVSSlopeMin)` antes do normal offset. No plano voltado para o sol, a normal ≈ direção do sol, então o piso age como bias de profundidade sem deslocar a sombra de lado.

**14º teste no jogo (0.0.19 com padrão 0, RuinsOfJean, meio-dia, 2026-12-03): piso 1 limpa o asfalto.**
- `fVSSlopeMin 0.6`: acne imperceptível; `1`: limpo. Nenhuma sombra descolada.
- Padrão fixado em 1 na própria 0.0.19 (D29): normal offset cheio, de 2,5 texels, em qualquer ângulo. Com esse padrão, o `iVSSlopeMode` não tem efeito.

**Passo 2 — LOD de terreno (0.0.20, `1a6052c`, aguardando teste):**
- **Travessia** (`CasterWalk.cpp`, `WalkLodLand`):
  - raiz `*(NiNode**)0x11D86A8` (`BGSTerrainManager::GetRootLandLODNode`, VS `Game.h:1138`), aceita só se `IsGameObject` e `IsNode`;
  - percorrida depois dos atores e antes das células, só com a célula do jogador num worldspace (na troca de worldspace ou no load, a raiz estática pode ser velha);
  - `APP_CULLED` respeitado; sem raio mínimo e sem o teste de explodidos, só bound finito;
  - bound degenerado (centro na origem, raio ≤ 1, como os nós de categoria do 9º teste) passa a máscara sem teste de caixa; os outros nós passam por `ChildMask`.
- `TestLodLand`: buffer, `BSShaderPPLightingProperty` por RTTI e `uiShaderIndex` 0x1, 0x1D ou 0xF (`IsLightingProperty` do VS, `RenderPass.cpp:690-697`). `fMorphDistance` (+0x80, `static_assert`) é limitado a [0, 1] e guardado no `Caster` (`fMorph`, `kKind_LodLand = 3`).
- **Shader** `VSShadowMapLodLand.hlsl` (21 instruções), porte do ramo "Terrain LOD" de `ShadowMap.vso.hlsl`:
  - `z = lerp(TEXCOORD1.x, z, morph)`;
  - dentro da área carregada, `z −= fLODLandDrop` no espaço do modelo;
  - pancaking.
- **Constantes:** c8 = área carregada relativa a `kCamPos`, com a meia-extensão − 15 (por lote); c9 = (morph, drop) (por geometria). Ambas dentro da faixa c0–c128 que o `Draw` salva.
- **Desenho:** 5º grupo por lote em `CasterDraw.cpp`, com o PS opaco (slope bias). `Draw` passou a receber `const ShadowFrame&`.
- `ShadowMaps.cpp::ReadLodLand`: lê `kLoadedRange` (`0x11F95F4`) e `fLODLandDrop` (`0x11AD808`) a cada frame. Valor não finito ou extensão ≤ 0 = sem drop.
- **Opção** `iVSLodTerrain`: número de cascatas, contando da última, em que o LOD faz sombra. Padrão 4, 0 desliga, muda ao vivo.
- **Log:**
  - uma vez: primeira geometria aceita, com a declaração (confere TEXCOORD1), morph, drop e área;
  - dump `[lod]` da estrutura (até 48 linhas, 6 filhos por nó, profundidade 4) quando a raiz aparece, e de novo se em 300 frames nenhuma geometria for aceita;
  - linha `[lod]` por intervalo (raiz nula/inválida/culled/percorrida, nós, geometrias, aceitas, bound degenerado, podados, descartes, drop e área);
  - "LOD terreno" na linha `[sombra]`.
- **`render-reviewer`:** corrigidos dois achados confirmados de diagnóstico (`kLod.uiNodes` não era contado; raiz culled caía no contador dos filhos podados, e agora tem `uiRootCulled` próprio) e um plausível (ponteiro velho da raiz com a célula do jogador nula).
  - Observação a conferir no teste: com padrão 4, o LOD rebaixado entra na Near e na Middle. Em encosta íngreme, o erro de altura do LOD pode passar do drop e projetar sombra falsa perto do jogador. Comparar `iVSLodTerrain 4` com `1`.

**15º teste no jogo (0.0.20, Goodsprings, 17h30, 2026-12-03): o LOD entra no atlas; sombra grande dentro da área carregada a esclarecer.**
- Travessia ok:
  - raiz `1A2E0984` válida, com 103 filhos (`BSMultiBoundNode` → `NiTriShape`);
  - 10–18 geometrias aceitas por frame, nenhum descarte, nenhum bound degenerado;
  - ~81–91 filhos podados pelas caixas e 3–4 por `APP_CULLED`.
- Declaração do LOD: POSITION (FLOAT3), TEXCOORD0 (FLOAT2), **TEXCOORD1 (FLOAT1, offset 20)**. O morph lê o x certo.
- `fMorphDistance` vem 0 ou 1 exatos (o dump mostra o valor cru); os pedaços ativos têm, na maioria, 0, ou seja, a altura do nível pai. `fLODLandDrop` = 230. Área carregada: centro (−55296, −18432), meia-extensão 10240 (uGridsToLoad 5).
- CPU sem mudança perceptível: travessia 1,4–1,8 ms, atlas 1,7–2,4 ms, contra 1,5–2,7 da 0.0.19. Fast travel e interior sem erro nem crash.
- Visual (modo 7 e modo 0, sol usado (−0,84, −0,22, 0,50)): com `iVSLodTerrain 4`, todo o chão à direita da estrada, dentro da área carregada, fica em sombra; com 0, iluminado. A borda é paralela à direção do sol, como a sombra lateral de um relevo a sudoeste. Duas leituras possíveis:
  1. sombra real de relevo fora da área carregada (correta);
  2. LOD rebaixado 230 que ainda fica acima do terreno das células. O LOD é grosso e, com morph 0, usa a altura do nível pai.

**Corte do LOD na área carregada (0.0.21):** o shader de desenho do LOD não precisa imitar o do jogo. Dentro da área carregada quem faz sombra é o terreno das células, e o LOD lá só atrapalha.
- **PS próprio** em `VSShadowMapLodLand.hlsl`: TEXCOORD1 = xy do mundo relativo ao centro da área (linear na ortográfica, logo corte exato por pixel). `clip` quando os dois |xy| ficam abaixo da meia-extensão − 15.
- **Opção** `iVSLodClip` (INI `[Shadows] bLodClipLoaded`): 1 = corte (padrão; o C++ manda drop 0 ao VS); 0 = drop do jogo, como no VS. Muda ao vivo, para o A/B no mesmo lugar.
- `CasterDraw` salva e restaura PS c0–c1 (c1 = meia-extensão e liga, por lote). A linha `[lod]` mostra "corte" ou "drop".
- **`render-reviewer`:** nenhum achado confirmado. Plausíveis, de comportamento:
  - buraco na área carregada se `iVSTerrainCascades` < `iVSLodTerrain`, porque o terreno das células não cobre o que o LOD cortado deixou (com os padrões 4/4, não acontece);
  - a faixa de 15 unidades na borda fica com o LOD sem corte e sem drop;
  - sem o `.pso`, o LOD fica sem sombra também com `iVSLodClip 0`.

**16º teste no jogo (0.0.21, 2026-12-03): muito pesado, revertido.**
- O usuário relatou o jogo "extremamente pesado" com a 0.0.21. Hipótese da época, não medida: o `texkill` do PS do LOD desliga o early-Z nos triângulos enormes do LOD, que cobrem as 4 cascatas de 4096².
  - **Provavelmente errada.** A lentidão continuou na 0.0.22 (sem o corte), e a causa achada foi a recarga contínua dos shaders do atlas (17º teste, 0.0.23).
- A 0.0.20 ficou aceita como boa o bastante (D30). A dúvida da sombra à direita da estrada fica em aberto, sem bloquear.
- Revertido em `f4a7824` (reverte o `333bcba`). Os passos 5 a 7 do roteiro do 15º teste ficam sem retorno.

**Passo 3 — LOD de objetos (0.0.22, aguardando teste):**
- **Raiz:** `*(NiNode**)0x11D8690` (`World::LodObjectRoot`, VS `Game.h:1139`), validada como a do terreno.
- **Travessia:** `Walker::WalkLodRoot` passou a ser comum ao LOD de terreno e ao de objetos (contadores e estado do dump por raiz, `LodDumpState`). O de objetos roda logo depois do de terreno, só com a célula do jogador num worldspace.
- **Poda dentro das células carregadas** (VS `LodSkipLoaded`, `IsLodInLoadedCells` em `ShadowManagerInternal.h:62-69`):
  - `kLoadedRange` cru é lido uma vez por frame (`LoadedArea`); valor não finito ou extensão ≤ 0 desliga a poda;
  - geometria: pelo centro; nó: pelo bound inteiro;
  - vale no laço de filhos e no filho ativo do `NiSwitchNode`; bound degenerado não é testado.
- **Teste de tamanho** (raio mínimo em texels, ×10 nas duas últimas cascatas, como o `bigEnough` do VS). O desvio do bound degenerado fica só no LOD de terreno; os objetos passam pelo teste de caixa, como no VS.
- **Geometria** pelo `TestGeometry` normal (`kKind_Static`), desenhada pelos grupos opaco e alpha test já existentes. Sem shader novo.
- **Opção** `iVSLodObjects` (INI `[Shadows] uLodObjectCascades`): número de cascatas, contando da última. Padrão 4; 0 desliga; muda ao vivo.
- **Log:**
  - dump `[lod obj]` da raiz (com o motivo de descarte do `TestGeometry` em cada geometria);
  - primeira geometria aceita, com o shader e a declaração;
  - linha `[lod obj]` por intervalo, com o contador "podados: carregadas";
  - "LOD objetos" na linha `[sombra]`.
- **`render-reviewer`:**
  - corrigido um achado confirmado: o bound degenerado passava sem teste também nos objetos, e o VS não faz isso;
  - corrigidos três menores: culled antes da poda "carregadas"; "pequenos" do `[sombra]` sem o LOD; o dump testa troncos como a travessia;
  - observação: sem `__try` na travessia, como no LOD de terreno. Conferir "travessia ms" e "nós" do `[lod obj]`.


**17º teste no jogo (0.0.22, 2026-12-03): o jogo continua muito lento. Causa: os shaders do atlas eram recarregados quase todo frame.**
- `logs/ShaderLoader.log`: 1,1 MB, 27 188 linhas em ~3 min. Cada um dos 7 shaders do atlas foi carregado 3833 vezes (~20/s); VPAO e o nosso Apply, 1 vez.
- Causa: `if` sem chaves em `Main.cpp`, `ShaderLoaderHandler`, desde o `e5b5930` (Fase 1). `ShadowMaps::ReloadShaders()` ficava fora do `if (type == 0)` e rodava em toda mensagem do Shader Loader. Os tipos ≠ 0 chegam o tempo todo. A cada uma, `CasterDraw::LoadShaders()` lia 7 arquivos e criava shaders D3D9 novos, que o DXVK compila.
- Por que só apareceu na 0.0.21: não comprovado (o `ShaderLoader.log` é sobrescrito a cada sessão). A 0.0.20 já tinha o bug com 7 shaders.
- CPU do hook no 17º teste (0.0.22, com o LOD de objetos): travessia 2,3–2,9 ms, atlas 3,1–3,6 ms. É mais que na 0.0.20, mas essa medida não inclui a recarga, que roda no handler do Shader Loader.
- **Correção (0.0.23):**
  - só o tipo 0 recarrega o Apply e o atlas;
  - cada tipo ≠ 0 é logado uma vez (até 8);
  - `LoadShaders` loga cada chamada ("Shaders do atlas (re)carregados").
- O D30 continua, mas o corte por pixel (0.0.21) não foi descartado por custo medido. Fica sem reabrir até pedido do usuário.

**18º teste no jogo (0.0.23, 2026-12-03): desempenho resolvido.** O usuário confirmou que a lentidão acabou.

**19º teste no jogo (0.0.23, 2026-12-03): parede de costas para o sol clareia conforme o ângulo da câmera.** Com o sol baixo atrás de um prédio, a parede na sombra escurecia de um ângulo e clareava de outro.
- Leitura: o jogo já deixa a face só com a luz ambiente, e o apply escurece de novo onde a máscara diz "sombra". Ali o resultado do atlas dependia da câmera: a cascata muda com o frustum, o normal offset está no máximo (`slope` = 1), e um ponto que sai do quadrante devolve -1, que vira luz = 1. Não confirmado pelos modos de debug.
- **Correção (0.0.24, D31):** em `SunLight` (`VSMask.hlsl`), `light = lerp(1, light, smoothstep(-0.1, -0.02, N·L))`, com o N·L da normal reconstruída sem saturar. Fora das cascatas e sem atlas nada muda.
- `render-reviewer`: a primeira versão (`light × smoothstep(0, 0.05, N·L)`) escurecia a face duas vezes. O apply é calibrado por `fStrength = dir/(dir+amb)` (`Sun.cpp:226`) para levar a face acesa ao nível do ambiente, então a face de costas, que já só tem ambiente, pede luz = 1. A rampa desceu para abaixo de zero por causa do ruído da normal no chão com sol baixo. Risco aberto: cards de folhagem de duas faces vistos contra o sol têm a normal reconstruída de costas para ele e perdem a sombra de outros objetos.

**20º teste no jogo (0.0.24, 2026-12-03): parede ainda com dois tons.** O log confirma a 0.0.24, sem erros, com `iVSDebugMode 0` a sessão inteira. O tempo estava nublado, com sol alto a leste (real (0.36, -0.16, 0.92), usado (0.22, -0.13, 0.97), força 0.53–0.63). A parede voltada para oeste tem N·L ≈ −0,2 a −0,36, e pelo D31 a máscara deveria deixá-la em 1. Mesmo assim, a parte esquerda aparece mais escura que a direita, com uma divisa reta numa coluna. Falta separar a nossa máscara da iluminação do jogo e dos outros mods: `iVSEnabled 0` e `iVSDebugMode 5`/`9` no mesmo lugar.
