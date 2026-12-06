# Fase 3 — Qualidade (2026-12-03)

- 4 cascatas com transição, texel snap, quantização e glide do sol, lua; alpha test e terreno das células; atores skinned; blur separável; fade no fim do alcance.
- Decisões D20–D22.
- Testes 1º a 7º (builds 0.0.6 a 0.0.12). A numeração global segue daqui: a Fase 4 começa no 8º.

Decisões em [../DECISOES.md](../DECISOES.md). Mudanças no plano em [mudancas-no-plano.md](mudancas-no-plano.md).

<!-- Abaixo: texto original do antigo VegasShadows-Progresso.md, sem alteração. -->

### Fase 3 — Qualidade (2026-12-03 → 2026-12-03)
Branch `fase-3` (12 builds de teste, 0.0.6 → 0.0.12).

**Resumo do entregue:**
- 4 cascatas (λ 0,5, alcance 10 000), transição com lerp de duas amostras, ajuste de FOV na mira, fade por distância no fim do alcance;
- sol quantizado (15°) com glide; lua à noite pelo disco, sem escrever na luz;
- blur bilateral separável (D21);
- alpha test com discard pela difusa; terreno das células;
- atores skinned (ProcessLists + jogador), com os ossos calculados na CPU (D22);
- correção dos retângulos pretos: o Apply passou a ler a profundidade da máscara (a engine não liga a 2ª entrada pelo índice 2);
- estado D3D completo: constantes de VS/PS, scissor e stream 0 salvos e restaurados.

**Pendências que ficaram:** glide em degraus de ~0,26° com o sol baixo; custo de CPU com muitos atores; scope do B42 Optics; terreno a conferir em exterior aberto.

**Passo 1 — 4 cascatas (0.0.6, commit `b8a861c`, aguardando teste):**
- Splits do VS (λ 0,9, `fVSDistance` 6000); esfera por fatia; texel snap por cascata.
- Ajuste de FOV na mira: o raio cresce por `tan(FOV padrão/2) / tan(FOV atual/2)`, limitado a 1–8. O FOV padrão vem de `0x1203160`; o atual, de `BSSceneGraph::fCurrentFOV`.
- Travessia única com máscara de cascatas por objeto; raio mínimo por cascata, ×10 nas duas de longe.
- Atlas desenhado em 4 lotes, um por quadrante, num save/restore só.
- Máscara: cascata escolhida pela esfera; faixa `max(0,1r, min(fVSHandoverBlend, r))` com lerp de duas amostras; fade no fim da última. O shader da máscara tem ~640 slots de instrução.
- Log: casters por cascata e tempo de CPU da travessia e do atlas na linha `[sombra]`; raios e texels por cascata na linha `[sol]`.
- `render-reviewer`: sem bugs confirmados. Ficaram como plausíveis:
  - as constantes de PS c0–c30 do pass manual não são salvas (o padrão já existia);
  - custo com scope (raio até ×8);
  - offset da transição no fallback.

**1º teste no jogo (0.0.6, Novac, 15 h, 2026-12-03): aprovado.**
- Modo 7: 4 faixas de tom, sem degrau visível entre elas. Modo 4: os 4 quadrantes com Novac vista de cima, cada um mais largo que o anterior.
- Zoom de arma: sombra estável. Pip-Boy e entrada/saída de interior: ok.
- **Scope (B42 Optics):** a sombra some. Compatibilidade fora do escopo por enquanto (pendência).
- Log (`Primeiro atlas`, frame 1967):
  - fatias 15–212 / 212–571 / 571–1659 / 1659–6005;
  - raios 289 / 755 / 2198 / 8009;
  - texels 0,28 / 0,74 / 2,15 / 7,82;
  - casters por cascata ≈ 21 / 52 / 245 / 425.
- CPU: travessia ≈ 1,0 ms (máx. 1,9) e atlas ≈ 0,3 ms (máx. 0,5).
- Dump: atlas ocupado 63 / 36 / 58 / 38 % por quadrante; 9 % do quadrante 0 achatado em z = 0 (casters acima da caixa, esperado); 12 % dos pixels de geometria com sombra depois do blur.
- **Observação:** com λ 0,9 e FOV ≈ 96° h, a cascata 0 cobre só ~3 m e a 3 tem texel de 7,8 u. Reavaliar o λ no passo 2 (comparar 0,9 / 0,7 / 0,5).

**Passo 2 — Sol estável, lua e blur separável (0.0.7, commit `f3afe3f`, aguardando teste):**
- Quantização de yaw/pitch em passos de `fVSSunStep` (15°) e glide de `fVSSunGlide` (3 s), em smoothstep. Mais de 1,5 passo salta direto; mais de 1 s sem atualizar reinicia. Desligável com `iVSQuantizeSun 0`.
- Abaixo de 10° de elevação o pitch fica livre: o arredondamento deitaria o sol a 0° com a sombra ainda visível. Nessa faixa o alvo só é atualizado, sem reiniciar o glide.
- Lua à noite (D13, sem escrever na luz): direção do disco (`Sky+0x30 → Moon+0x10/0x14`) a partir de `Sky+0x04`, com elevação mínima 0,22. Lua escondida ou com z < 0,05 cai no inverso da luz direcional. A linha `[sol]` mostra "lua" ou "sol", a direção real e a usada.
- Blur separável (substitui o D16, ver D21): máscara → H → V, 7 amostras binomiais, rejeição acima de 2 % de diferença de profundidade relativa somada ao peso exponencial. É um RT G16R16F a mais.
- Revisão:
  - comentário fora do lugar: corrigido;
  - arrancos do glide com o sol baixo: corrigido;
  - NaN com `fVSBlurSharpness` negativo: corrigido, com limite em 0;
  - observação: à noite a sombra segue a lua, mas o N·L do jogo segue a luz direcional, então conferir se há contradição.

**2º teste no jogo (0.0.7, Goodsprings e Novac, 2026-12-03):**
- Sol: com o tempo acelerado, a sombra desliza até a posição nova. Às vezes salta, o que é esperado: mais de 1,5 passo de uma vez vira salto.
- Lua à noite: ok. Fast travel e troca de local: ok.
- λ: entre 0,9, 0,7 e 0,5, o usuário preferiu **0,5** (novo padrão a partir da 0.0.8).
- **Bug: retângulos e faixas pretos alinhados à tela em Goodsprings**, em alguns ângulos (General Store), de dia e à noite.
  - Nos modos 1 e 2 a área aparece como céu, ou seja, depth 0 no INTZ.
  - O Apply devolve 1 para pixels de céu, então o depth 0 vem da cena opaca, antes do efeito.
  - Leitura: pixels em que a cena não desenhou nada. O suspeito é o desenho do atlas no hook, mas não está descartado que seja outro mod.
  - A pesquisa nas fontes não mostrou cache de VB/IB no `NiDX9Renderer`, e o VS desenha os casters como nós.
- Observação: nos modos 1 e 2 aparecem texturas da cena por baixo da saída de debug (letreiro, chão). Conferir se é decal ou transparente desenhado depois do efeito.

**Correção (0.0.8):**
- constantes de shader salvas e restauradas: VS c0–c7 no pass de casters; VS c0–c1 e PS c0..N nos passes manuais;
- chave de bisseção `iVSDebugSkip`: bit 1 = não desenha os casters, bit 2 = efeito inativo;
- λ padrão 0,5;
- pela revisão, também restaurados o retângulo de scissor (que `SetRenderTarget` reseta), no hook e nos passes manuais, e a stream 0, que `DrawPrimitiveUP` deixa em NULL;
- o passo 3 passa a ser a 0.0.9 e o passo 4 a 0.0.10.

**3º teste no jogo (0.0.8, Goodsprings, bisseção, 2026-12-03):**
- Os retângulos continuam com a 0.0.8. Cada uma de `iVSEnabled 0`, `iVSDebugSkip 1` (sem casters) e `iVSDebugSkip 2` (efeito inativo) os faz sumir, junto com as sombras.
- Conclusão: eles só existem com sombra no atlas **e** efeito ativo, ou seja, são a nossa sombra saindo errada. A leitura de "buraco na cena" estava errada.
- **Causa provável:**
  - a 2ª entrada do Apply, que a engine liga pelo índice 2, não é o INTZ: nos modos 1 e 2 apareciam texturas da cena;
  - pixels escuros da cena eram tratados como céu (depth ≤ 1e-7), e o Apply devolvia a máscara crua: 0 = preto;
  - no frame seguinte o pixel já estava preto e o erro se realimentava, o que explica as áreas retangulares que crescem, piores à noite;
  - a névoa no Apply usava esse mesmo depth, então estava quebrada desde a 0.0.4.

**Correção (0.0.9):**
- o Apply usa a profundidade linear do G da máscara, que vem do INTZ pelo pass manual e é preservada pelo blur;
- céu (G > 0,999) recebe fator 1 e nunca escurece;
- os modos 1 e 2 reconstroem a partir dessa profundidade;
- modo 8 de diagnóstico: mostra a 2ª entrada da engine crua;
- renumeração: passo 3 = 0.0.10, passo 4 = 0.0.11.

**4º teste no jogo (0.0.9, Goodsprings, 2026-12-03): corrigido.**
- Os retângulos sumiram, de dia e à noite, e as sombras continuam.
- Os modos 1 e 2 estão normais: depth liso e grade de 1 m.
- O **modo 8 confirma a causa**: a 2ª entrada do Apply mostra normal maps de pedra/terreno, ou seja, a textura que já estava no sampler s1. A engine não liga nada pelo índice 2. As áreas pretas dessa textura formavam o desenho exato dos retângulos.

**Passo 3 — Alpha test e terreno (0.0.10, aguardando teste):**
- **Alpha test** (muda o D12):
  - geometria com `NiAlphaProperty` de alpha test é desenhada com `ISVSShadowMapAlpha`: a difusa `ppTextures[0]` vai em s0 (WRAP/POINT) e o PS descarta com alpha < 0,5;
  - a difusa só é lida se a propriedade for `BSShaderPPLightingProperty` (RTTI 0x11FA010); sem difusa, a geometria vai opaca;
  - blend puro (vidro, poeira) continua de fora;
  - por cascata, opacos primeiro e alpha depois; textura 0 e samplers de s0 salvos e restaurados.
- **Terreno das células:** filho `kNode_Land` do nó raiz, aceito pelo flag `BSSP_LANDSCAPE`, sem raio mínimo e sem teste de explodidos. `iVSTerrainCascades` (padrão 4 = todas; 2 = só as duas de longe). Refs do tipo Land (0x42) puladas. Log único com tipo e índice do shader do primeiro terreno.
- Limiar do fade node passa de 0,5 para 0,25 (VS `CasterFadeMin`).
- Linha `[sombra]` com as médias de alpha test e terreno.
- Revisão:
  - leitura de +0xAC num `BSShaderLightingProperty` (risco de crash): corrigido com RTTI;
  - declaração sem TEXCOORD0: o DXVK dá uv (0,0), sem crash, aceito;
  - textura antiga lida do cache: mesmo padrão do FullscreenPass, aceito.

**5º teste no jogo (0.0.10, 2026-12-03):**
- Alpha test (cercas, folhagem) e terreno das células: aprovados.
- **Montanhas distantes:** a sombra na encosta tem pop-in e não some na névoa.
  - Causa: a sombra ia até a borda da esfera da última cascata (~12 000 unidades à frente), que anda com a câmera, além do alcance de 6000 e da área com casters.
- **O deslize do sol sumiu:**
  - à tarde a direção usada ficou parada em 15° de elevação por mais de 100 s;
  - ao cruzar 10° (pitch livre) ela saltou 5° num frame (z 0,259 → 0,174);
  - causa: o caminho de deriva do pitch livre também era tomado na entrada da zona livre, e o lerp usava um `kFrom` velho com t = 1.
- Risco anotado: com passos de 15°, a sombra do sol baixo erra até 7,5° de elevação (comprimento até ~40 % diferente perto de 15–20°).

**Ajustes (0.0.11):**
- a deriva só vale entre dois alvos de pitch livre; na entrada e na saída há glide normal;
- log das 20 primeiras transições (`[sol] passo:`);
- fade pela distância à câmera nos últimos 20 % do alcance (antecipado da Fase 4, "Fim do alcance"), além do fade da borda da esfera;
- `fVSDistance` padrão 10 000, escolha do usuário;
- névoa do `BSFogProperty` (início, fim, potência) na linha `[sol]`;
- o passo 4 (atores) passa a ser a 0.0.12.

**6º teste no jogo (0.0.11, 2026-12-03): passo 3 encerrado.**
- Montanhas: o fade pela distância resolveu por ora. Alcance 10 000 e nitidez: ok por ora.
- `fVSSunStep` 5 × 15: sem preferência, fica 15.
- **Glide:** a sombra ainda salta em pequenos incrementos em vez de deslizar. Fica em aberto (pendência).
  - O log mostra glides de 3,9° e 5°, e só um salto de 81° (ao pular o tempo).
  - Causa provável: com o sol baixo (pitch livre), o alvo só é atualizado quando muda mais de ~0,26° (limiar do `Dot` 0,99999). Com t = 1, a direção vai direto ao alvo, ou seja, anda em degraus de ~0,26°, que numa sombra longa aparecem.
  - Correção candidata: na deriva, seguir o alvo a cada frame sem o limiar, ou suavizar com média exponencial.
- Névoa lida do jogo: início −10, fim ~51 400, potência 0,54. A névoa do perfil passa pelo `BSFogProperty`, então a atenuação usa os valores certos.

**Passo 4 — Atores skinned (0.0.12, aguardando teste):**
- **Coleta:**
  - NPCs e criaturas vêm das ProcessLists (0x11E0E80, níveis high e middle-high), lidas dentro de `__try`. Os atores persistentes não estão nas listas das células.
  - O jogador entra à parte: raiz culled = sem sombra. Em 1ª pessoa, quem mostra o corpo é o Enhanced Camera, sem contorno nosso.
  - Opção `iVSActorShadows`: bit 1 = NPCs e criaturas, bit 2 = jogador; padrão 3.
- **Travessia do ator:**
  - culling só pela raiz, porque o bound da geometria skinned fica velho; os filhos herdam a máscara;
  - a geometria skinned vai por `TestSkinned`, que aceita cabelo e descarta refração, decal, 1ª pessoa e desmembrado sem partição visível;
  - a geometria rígida presa a ossos (armas) vai pelo caminho estático.
- **Desenho:**
  - por partição, com a paleta de ossos **calculada na CPU** (D22) e enviada a c9 (até 40 ossos);
  - streams, IB e declaração da partição, e a função do jogo `0xE6D310`;
  - partições desligadas pelo `BSDismemberSkinInstance` ficam de fora;
  - shader `ISVSShadowMapSkinned`, com o PS opaco ou o do alpha test (cabelo);
  - constantes de VS c0–c128 salvas e restauradas.
- **Log:** sonda skinned única (elementos da declaração e estado do device), linha do jogador e atores/skinned na linha `[sombra]`.
- **Revisão:**
  - **os `__try` não protegiam nada sob o clang-cl (/EHsc):** o LLVM só protege as chamadas feitas dentro do `__try`, não os acessos do próprio corpo (confirmado na desmontagem). As leituras foram para helpers `noinline` chamados de dentro do `__try`; a desmontagem confirma o estado do SEH ativo na chamada. Vale para todo `__try` futuro;
  - slot de osso podre: a vtable precisa estar no `.rdata` do jogo (0x00FDF000–0x01183000), como o `SkinBones::Live` do VS;
  - ator em fade (raiz com `fFadeAlpha` < 0,25) fica sem sombra;
  - partição com mais de 40 ossos: log único.

**7º teste no jogo (0.0.12, 2026-12-03): atores aprovados.**
- Sombras dos NPCs, criaturas e do jogador funcionando.
- Sonda skinned:
  - declaração com posição FLOAT3, BLENDWEIGHT FLOAT3 e BLENDINDICES D3DCOLOR, como o shader supõe;
  - a função `0xE6D310` não troca VS, PS, declaração, RT, VB0, cull nem zfunc;
  - partição de 15 ossos.
- Jogador: raiz não culled, 19 geometrias skinned.
- **Custo de CPU** em área com muitos atores (~27 atores, ~166 geometrias skinned, ~1200 casters por cascata): travessia ~2,4 ms (máx. 4,3) e atlas ~3,7 ms (máx. 6,5) por frame. Pendência de desempenho.
- "terreno 0" nesses intervalos: provável worldspace sem terreno de células (Strip/Freeside); conferir em exterior aberto.
