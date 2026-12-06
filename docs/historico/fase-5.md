# Fase 5 — Configuração e pacote (2026-12-03 → 2026-12-05)

- INI, `CustomGameSetting`, MCM, presets e resolução ao vivo; README e LICENSE; pacote zip com `fomod/info.xml`.
- Fora do plano: acúmulo temporal e cascata 0 com alcance fixo. Decisões D32–D36. Merge `c8fbd64`.
- Testes 21º a 27º (0.0.25 a 0.1.3). A seção já abre com um resumo próprio.

Decisões em [../DECISOES.md](../DECISOES.md). Mudanças no plano em [mudancas-no-plano.md](mudancas-no-plano.md).

<!-- Abaixo: texto original do antigo VegasShadows-Progresso.md, sem alteração. -->

### Fase 5 — Configuração e pacote (2026-12-03 → 2026-12-05)
**Resumo (fase aprovada pelo usuário em 2026-12-05; merge `c8fbd64` no `master`):**
- **Entregue:**
  - resolução do atlas ao vivo em múltiplos de 1024, com fallback; presets Low/Medium/High/Ultra gravados no INI (D32); INI de referência comentado;
  - MCM (MCM Extender) com submenus Geral, Objetos, Avançado e Depuração, gerado por `tools/gen-mcm.py`, só em inglês;
  - face de costas para o sol em sombra cheia (`iVSBackFace 2`, D33);
  - `README.md`, `LICENSE` (GPLv3), `fomod/info.xml` e `tools/package.sh` → `build/package/VegasShadows-0.1.3.zip`;
  - fora do plano: acúmulo temporal da máscara com sol contínuo (D34) e cascata 0 com alcance fixo e esfera mínima (D36). O filtro tenda de longe (D35) foi descartado.
- **Testes:** 21º ao 27º no jogo (Goodsprings). O 27º instalou o zip do pacote pelo Amethyst.
- **Em aberto (viraram pendências):** cascata 0 com FOV de 75°; acúmulo temporal no reset do device e no chão rasante; riscos visuais do D33. Os critérios de pronto 5 e 6 da v0.1 (reset do device, custo de GPU, 30 min por locação) seguem sem teste.

Branch `fase-5`. Passos, um build cada:
1. Resolução do atlas ao vivo (recriação no hook, só 1024/2048/4096), presets Low/Medium/High/Ultra (`iVSPreset`, gravados no INI) e INI de referência em `VegasShadows/package/` (0.0.25);
2. MCM (`package/MCM/VegasShadows.json`), com submenus Advanced e Debug e tradução PT-BR (0.0.26);
3. README e LICENSE na raiz, FOMOD, `tools/package.sh` → v0.1.0 (versão 100).

`MaskResolution` foi adiada para a v0.2 (ver "Mudanças em relação ao plano").

**Passo 1 — Resolução ao vivo, presets e INI de referência (0.0.25, aguardando teste):**
- **Resolução do atlas ao vivo** (`ShadowMaps.cpp`, `ResizeIfNeeded`):
  - roda no começo do hook, antes de qualquer estado salvo, também em interior;
  - quando `Settings::CascadeRes()` muda: libera o atlas, recria com o tamanho novo e força o redesenho no mesmo frame;
  - se a criação falhar, volta à resolução anterior e a grava em `iVSCascadeRes`, para não tentar de novo a cada frame;
  - log: "Resolução do atlas: A -> B por cascata." e "Atlas criado".
- `CascadeRes()` aceita só 1024, 2048 ou 4096 (arredonda para baixo). Antes, qualquer valor em [512, 4096].
- **Presets** (`iVSPreset`, INI `[General] uPreset`; D32):
  - 0 = personalizado, 1–4 = Low/Medium/High/Ultra;
  - `Settings::ApplyPresetIfChanged()`, chamado no hook: quando o valor muda para 1–4, grava as opções e escreve as chaves no INI (`WritePrivateProfileStringA`);
  - na carga não reaplica: os valores já vêm do INI;
  - valores (o High repete os padrões):

    | Preset | `iVSCascadeRes` | `fVSDistance` | `iVSLodObjects` | `iVSLodTerrain` | `fVSMinRadiusTexels` | `iVSTreeShadows` |
    |---|---|---|---|---|---|---|
    | Low | 1024 | 6000 | 0 | 2 | 4 | 1 |
    | Medium | 2048 | 8000 | 2 | 4 | 3 | 3 |
    | High | 2048 | 10000 | 4 | 4 | 2 | 3 |
    | Ultra | 4096 | 14000 | 4 | 4 | 1,5 | 3 |
- **Bias em `[Bias]`:** `fDepthBias`, `fNormalOffset`, `uSlopeMode`, `fSlopeBias` e `fSlopeMin` saíram de `[Shadows]`. O INI do mod DEV só tinha `[Shadows] uCascadeResolution`.
- **INI de referência** `VegasShadows/package/NVSE/Plugins/VegasShadows.ini`: todas as chaves, com os padrões e comentários em inglês, e o nome do GMST de cada uma. Ainda não entra no `deploy.sh`.
- **`render-reviewer`:** nenhum achado confirmado. Três plausíveis, dois corrigidos:
  - se a resolução nova falhasse, o fallback voltava só na opção, e o INI ficava com o valor que falhou. No boot seguinte o `Init` falhava e o mod não subia. Agora `CreateWithFallback` tenta a resolução pedida e depois as metades, até 1024, no `Init` e no resize, e grava a resolução obtida no INI (`Settings::WriteCascadeRes`);
  - escolher de novo o mesmo preset não fazia nada. Agora, quando uma das seis opções do preset muda à parte (SetGS, MCM ou fallback), `iVSPreset` passa a 0 e é gravado no INI;
  - não corrigido: um segundo valor inválido de `iVSPreset` não é logado (o aviso sai uma vez só).

**21º teste no jogo (0.0.25, Goodsprings, 17h, 2026-12-04): resolução ao vivo e presets ok.**
- Log: atlas 8192² na carga (INI com 4096); "Resolução do atlas" e "Atlas criado" a cada troca (4096 → 1024 → 4096 → 1024 → 4096). Presets 1 e 4 aplicados e gravados no INI.
- "Preset: uma opção mudou à parte; agora personalizado" depois do `SetGS fVSDistance`; o Ultra reaplicado em seguida.
- O usuário confirmou os passos do roteiro.
- **Relato novo:** paredes e encostas acima de certo ângulo ficam sem sombra; em versões anteriores ficavam.
  - Sol usado (−0.93, −0.25, 0.26), baixo a oeste. Real (−0.96, −0.15, 0.24), ~6° de diferença pela quantização.
  - Leitura: é o D31 (0.0.24). Toda face com N·L < −0,02 sai da máscara (luz = 1). A premissa era que o jogo deixa essa face no nível da sombra, mas o ambiente do jogo, os normal maps e a calibração do apply (`fDarkness`, tinta do céu) a deixam mais clara que o chão em sombra. É também a explicação provável da parede em dois tons (20º teste).
  - Até a 0.0.23, o atlas escurecia essas faces quase sempre (o normal offset empurra a amostra para dentro do próprio objeto), mas com resultado dependente da câmera (19º teste).

**Face de costas para o sol em sombra (0.0.26, D33, aguardando teste):**
- Opção `iVSBackFace` (INI `[Shadows] uBackFace`), na máscara em c1.w:
  - 0 = o atlas decide, como até a 0.0.23;
  - 1 = luz (D31);
  - 2 = sombra cheia (padrão).
- `VSMask.hlsl`, `SunLight`: `lerp(backLight, X, facing)`, com a mesma rampa `smoothstep(-0.1, -0.02, N·L)` do D31. Fora das cascatas, nada muda.
- O MCM passa a ser a 0.0.27.
- `render-reviewer`: nenhum achado confirmado (c1.w livre; céu, fora das cascatas e fim do alcance continuam em 1). Riscos visuais a conferir no jogo:
  - cartões de folhagem e grama vistos contra o sol: a normal reconstruída fica de costas para ele e o cartão vai a sombra cheia;
  - pontos escuros em geometria de 1–2 px (fios, alambrado), por normal arbitrária;
  - terreno low-poly facetado perto do terminador com sol baixo. Se aparecer, alargar a rampa (por exemplo −0,25..−0,02);
  - sol quantizado diferente do sol do jogo (até ~7,5°): parede que o jogo ainda ilumina de leve pode ir a sombra;
  - face de costas mais escura que o chão em sombra (o inverso da queixa).

**22º teste no jogo (0.0.26, Goodsprings, fim de tarde, 2026-12-04): `iVSBackFace 2` é o melhor dos três.**
- O usuário comparou 0, 1 e 2 e escolheu o 2 (padrão). O D33 fica.
- Log: 0.0.26, preset 4 (Ultra) vindo do INI (`iVSCascadeRes=4096`, atlas 8192², `fVSDistance=14000`), `iVSBackFace=2`. Nenhum ERRO e nenhum crash log.
- O `SetGS` do A/B não aparece no log: a opção não loga mudanças.
- Sol usado (−0.93, −0.25, 0.26) até (−0.95, −0.26, 0.15), real (−0.97…−0.98, −0.14, 0.14…0.22).
- `[stats]`: hook = efeito em todos os intervalos (579–589 de 600), trava 0.
- CPU com o Ultra: travessia 2,3–2,7 ms (máx 5,8), atlas 3,5–4,2 ms (máx 13,5, num pico isolado). Por cascata: 809 / 1438 / 1779 / 1143 desenhos.
- Sem retorno específico dos riscos visuais (folhagem contra o sol, fios, terreno facetado, parede quase paralela ao meio-dia): ficam como pendência.

**Passo 2 — MCM (0.0.27, aguardando teste):**
- **Formato:** o MCM do perfil é o MCM Extender (scripts em `NVSE/user_defined_functions/MCMExtender/`):
  - controle com `gameSetting` lê e grava o GMST pelo `Get/SetNumericGameSetting` e, com `configINI`, grava o INI (`SetINIInt`/`SetINIVal`, conforme o valor seja inteiro);
  - tipo 1 = lista (`strings`, valor = índice), 2 = inteiro, 2,5 = float, 5 = liga/desliga, 0 = cabeçalho; chaves ímpares na coluna da esquerda, pares na da direita;
  - **tradução: um arquivo só,** `MCM/Translations/<modName>.ini`, sem escolha por idioma (`OnRestart.gek:71`).
- **`VegasShadows/package/MCM/VegasShadows.json`,** gerado por `tools/gen-mcm.py` (versão mínima da DLL = 27):
  - Geral: ativar, predefinição, resolução (slider 1024–4096, passo 1024), distância, escuridão, cor do céu, faces de costas;
  - Objetos: atores, árvores, tamanho mínimo, cascatas do terreno, do LOD de terreno e do LOD de objetos;
  - Avançado: divisão e transição das cascatas, nitidez do blur, sol (estabilizar, passo, deslize) e os cinco valores de bias;
  - Depuração: modo de visualização (11 itens) e estatísticas no log.
- **Traduções:**
  - inglês em `package/MCM/Translations/VegasShadows.ini`;
  - PT-BR em `package/optional/pt-BR/MCM/Translations/VegasShadows.ini`, em Windows-1252 (o jogo não lê UTF-8). O FOMOD do passo 3 escolhe o idioma.
- `CascadeRes()` aceita qualquer múltiplo de 1024 entre 1024 e 4096, para bater com o slider; 3072 dá um atlas de 6144².
- **`tools/deploy.sh`:**
  - copia o JSON e a tradução (`VS_MCM_LANG=pt-BR` para o PT);
  - o INI de referência só entra se o mod não tiver um.
- `render-reviewer`: nada no caminho do atlas supõe potência de 2 (viewports, texel snap, slope bias por quadrante, c28, PCF, dump). O DXVK aceita 6144². Um achado confirmado, corrigido: o fallback de `CreateWithFallback` cortava pela metade e, de 3072, iria a 1536, fora do passo do slider. Agora desce de 1024 em 1024.

**23º teste no jogo (0.0.27, MCM em PT-BR, 2026-12-04): o usuário aprovou o MCM.**
- Log: 0.0.27, configuração vinda do INI com o Ultra (`iVSPreset=4`). Nenhum ERRO e nenhum crash log.
- O MCM chega ao jogo:
  - "agora personalizado" ao mudar a distância;
  - o Ultra reaplicado pelo menu (`Preset 4 … gravado no INI`);
  - "personalizado" de novo com a distância em 30 000;
  - os raios das cascatas passaram de 2464…18366 para 5229…39399.
- **O INI é reescrito pelo JIP** (`SetINIInt`/`SetINIVal` do MCM Extender): formato `chave = valor`, com espaços, seções reordenadas e linhas em branco duplas. O `GetPrivateProfile` lê o resultado sem problema. **A conferir no passo 3:** se os comentários do INI de referência sobrevivem a uma gravação do MCM.
- **Não aparece no log,** então não foi provado pelo log: a troca de resolução para 3072 e a predefinição Baixo (passos 5 e 6). Não há linha "Resolução do atlas" nem "Preset 1".
- CPU com a distância em 30 000 (texel da última cascata 19,2): travessia 3,6–3,7 ms (máx 7,6), atlas 6,7–7,5 ms (máx 14,4). É quase o dobro dos 14 000 do Ultra.

**Passo 3 — Pacote v0.1.0 (0.1.0 = 100, aguardando teste):**
- **Só inglês,** por decisão do usuário (2026-12-04): saiu a tradução PT-BR (`package/optional/`) e o `VS_MCM_LANG` do `deploy.sh`.
- `LICENSE` na raiz: o GPLv3 copiado do Depth Resolve.
- **`README.md` na raiz, em inglês:**
  - o que o mod faz;
  - requisitos: xNVSE, DR ≥ 1.3 com LOD Flicker Fix, Shader Loader ≥ 1.31, MCM opcional;
  - instalação e configuração (MCM, INI, `SetGS`), com a tabela de presets;
  - compatibilidade: VS/NVR e ENB incompatíveis; sombras vanilla de atores e de copa;
  - limitações conhecidas, como compilar, créditos e licença.
- `VegasShadows/package/fomod/info.xml`: nome, autor (korsarts, do remote), versão, site e grupo. Sem `ModuleConfig.xml`, porque sem escolha de idioma não há o que perguntar.
- **`tools/package.sh`:**
  - confere a versão do `Version.hpp` contra o `requirements` do MCM e o `info.xml`, e exige a DLL e os 16 shaders;
  - gera `build/package/VegasShadows-0.1.0.zip` (31 entradas: DLL, INI de referência, shaders, MCM, fomod, README, LICENSE) e o `-pdb.zip` à parte.
- `tools/gen-mcm.py … 100`: o MCM pede a DLL 100.

**Passo 4 — Acúmulo temporal da máscara e sol contínuo (0.1.1 = 101, branch `temporal`, aguardando teste, D34):**
- Motivo, segundo o usuário: a estabilização do sol distraía. O sol contínuo cintila, e o passo de 15° com glide de 3 s varre a sombra a ~5°/s (uns 40× o sol real com timescale 30) a cada ~2 min.
- **Cadeia:** máscara → **temporal** → blur H → blur V → apply. O acúmulo fica antes do blur, para o histórico não ser borrado de novo a cada frame.
- **`src/Shaders/VSTemporal.hlsl`** (pass manual, 11 registradores c0–c10):
  - posição a partir do G da máscara (viewZ / far), pelo inverso de `LinearizeDepth`, como o modo 2 do Apply;
  - reprojeção pela viewproj do frame anterior × translação (câmera atual − anterior);
  - histórico com bilinear manual de 4 taps; cada tap só conta se a profundidade bater com a esperada (3 % relativos);
  - clamp do histórico entre o mínimo e o máximo 3×3 da máscara atual;
  - `R = lerp(atual, histórico, α)`.
- **`ApplyEffect.cpp`:**
  - 2 RTs G16R16F de histórico em ping-pong, criados e liberados com os outros RTs no reset;
  - α = `fVSTemporal`^(dt·60), com dt pelo `QueryPerformanceCounter`, limitado a 1 ms–0,1 s;
  - o histórico vale como inválido nestes casos: RTs recriados, mais de 250 ms sem frame, câmera saltando mais de 300 u, near/far diferentes, `bValid` da sombra trocando, ou pass pulado (`fVSTemporal 0`, modo debug que não é de sombra, shader faltando). Com o histórico inválido o pass só copia a máscara;
  - o dump (`iVSDump`) salva também `VegasShadows_temporal.dds`.
- **Opções:**
  - `fVSTemporal` (INI `[Shadows] fTemporal`, padrão 0,9, peso a 60 fps, teto 0,98);
  - `iVSQuantizeSun` passa a 0 por padrão;
  - modo debug 11: 1 = histórico aceito, 0,5 = cortado pelo clamp, 0 = rejeitado.
- **Pacote:**
  - no MCM, o slider "Temporal Smoothing" e "Sun in Steps" (antes "Stabilize Sun"), mais o item de debug; versão mínima 101;
  - INI de referência e README atualizados;
  - `info.xml` em 0.1.1;
  - `package.sh` espera 18 shaders.
- `render-reviewer`: nada grave em reset, ping-pong, matrizes, NaN, precisão do G16F ou estado D3D. Dois achados, corrigidos:
  - o modo 11 gravava a classificação no histórico. Agora o pass que grava o histórico roda sempre como modo 0, e o modo 11 tem um segundo pass que escreve direto na entrada do blur V;
  - trocar de modo debug não invalidava o histórico. Agora o modo entra na validade.
  - Ponto a ver no teste: a rejeição de 3 % pode descartar o histórico no chão rasante e distante, onde a cintilação é maior.

**24º teste no jogo (0.1.1, Goodsprings, 2026-12-04): o usuário aprovou o acúmulo temporal ("bom o suficiente").**
- Log: 0.1.1, `iVSQuantizeSun=0`, `fVSTemporal=0.90`. Histórico criado (2 × 1920×1080 G16R16F) e os três passes manuais "ok, ok, ok". Nenhum ERRO e nenhum crash log.
- Sol contínuo no começo: "real" = "usada" em todas as linhas `[sol]`, com a elevação caindo de 0,441 a 0,201 (tempo acelerado).
- `iVSQuantizeSun 1` ligado no meio da sessão: "usada" volta aos passos ((0.129, −0.224, 0.966), (0.067, −0.250, 0.966)…), com glide no log. No fim da sessão, contínuo de novo.
- Intervalos com o hook abaixo dos frames (190, 51 e 129 de 600–800): loads, menus ou interior. Não houve linha de reset do device.
- O MCM também passou no teste: predefinição Baixo (`Resolução do atlas: 4096 -> 1024`, atlas 2048²) e Ultra (de volta a 8192²). Isso fecha a pendência do 23º teste, menos a resolução 3072.
- CPU com o Ultra e a distância em 30 000: travessia 2,5–3,1 ms e atlas 3,2–5,5 ms.

**Passo 5 — Filtro tenda nas cascatas de longe (0.1.2, branch `filtro-longe`, descartado, D35):**
- Nas cascatas 2–3, PCF com tenda separável de raio `fVSFarFilter` (padrão 2,5 texels, 6×6 taps, σ ≈ 1 texel contra 0,5 do B-spline 3×3), com o normal offset × max(1, r/1,5).
- Commits `1a71c0c` e `03e1e3f`, no branch `filtro-longe`, apagado sem merge.

**25º teste no jogo (0.1.2, 2026-12-04): `fVSFarFilter` sem efeito positivo; o usuário pediu para descartar.**
- Segundo o usuário, a cintilação que incomoda está nas **sombras de objetos próximos**, por falta de resolução, e não nas cascatas de longe.
- Causa, pelos splits: o fim da cascata 0 é λ·(log − uniforme) + uniforme sobre o alcance inteiro, então cresce com a distância. Com 30 000 vai a 3806 u, com texel de 2,56 u em 4096 (log do 24º teste: raios 5229 / 10215 / 17392 / 39399, texels 2,55 / 4,99 / 8,49 / 19,24).

**Passo 6 — Cascata 0 com alcance fixo e esfera mínima (0.1.3 = 103, branch `cascata-perto`, aguardando teste, D36):**
- **Splits (`Cascades.cpp`):** com `fVSNearCascade` > 0, a cascata 0 termina nesse valor, preso entre 2·(near + 10) e ¼ do alcance, e as cascatas 1–3 dividem o resto pelo λ (share = i/3). Com 0, o split antigo.
- **Esfera mínima da fatia:** z* = (n + f)(1 + k²)/2, com k² = tx² + ty²; se z* ≥ f, centro no plano de longe e raio f·k. Com o FOV do perfil (96,4° × 64,4°) é o segundo caso, com ~6 % menos raio que a média dos 8 cantos. Com 75° h, a cascata 0 cai no primeiro (~12 % menos). Frustum assimétrico cai na média.
- **Faixa de transição só do lado de longe da esfera (`VSMask.hlsl`):** a mistura com a cascata seguinte é multiplicada por uma rampa que vai de 0, uma banda antes do plano do centro, a 1 nele. Com a esfera mínima, o lado de perto passa rente ao near.
- **Proteções dos splits:** o fim da cascata 0 tem piso de 300 u (`kMinNearCascade`); abaixo disso a faixa de transição tomaria quase toda a cascata. O split fixo só vale com o alcance ≥ 8·(near + 10); com menos, vale o split antigo.
- `render-reviewer`: a conta da esfera, o culling do `CasterWalk` (só corta o lado de longe em z, então os casters entre o sol e a esfera continuam), o texel snap, o fator de FOV, NaN e o fade de alcance foram conferidos, sem problema. Achados, todos corrigidos:
  - **regressão:** com FOV abaixo de ~95° h, os pixels a menos de ~1,4 m da câmera caíam na faixa de transição da cascata 0 e misturavam com a 1. A sombra borrava e, com o sol pelas costas, sumia (o ponto fica com clip z < 0 na cascata 1). Corrigido com a faixa só do lado de longe;
  - splits decrescentes com o alcance ≤ 2·fMin (só pelo INI ou pelo console);
  - `fVSNearCascade 100` (primeiro passo do slider) anulava a cascata 0; corrigido com o piso de 300;
  - comentário com os números da esfera só para o FOV largo.

**26º teste no jogo (0.1.3, 2026-12-04): o usuário aprovou ("ficou ótimo").**
- Log: 0.1.3, `fVSDistance=30000`, `fVSNearCascade=1000`. Nenhum ERRO e nenhum crash log.
- Linha `[sol]`: raios 1284 / 8841 / 19248 / 38512 e texels 0,63 / 4,32 / 9,40 / 18,80, iguais ao previsto. Na 0.1.1, com a mesma configuração: 2,55 / 4,99 / 8,49 / 19,24.
- Uma linha com 1352 / 9000 (texels 0,66 / 4,39), provavelmente com outro FOV (zoom ou troca de câmera).
- Casters por cascata: 371–438 / 2136–2532 / 985–1014 / 799–827. CPU: travessia 2,5–2,6 ms (máx 6,1), atlas 3,5–3,7 ms (máx 6,4), na mesma faixa da 0.1.1.
- Texels previstos com 4096 por cascata e `fVSNearCascade 1000`:
  - distância 6000: 0,63 / 1,41 / 2,39 / 3,76;
  - distância 10 000: 0,63 / 1,93 / 3,65 / 6,27;
  - distância 30 000: 0,63 / 4,32 / 9,40 / 18,81 (antes 2,56 / 5,01 / 8,57 / 19,23).
- **Opção:** `fVSNearCascade` (INI `[Shadows] fNearCascade`, padrão 1000 ≈ 14 m, 0 = só pelo λ). No MCM fica no Avançado, como "Near Cascade Range" (0–3000). Fora dos presets. O λ passa a valer para as cascatas 1–3.

**27º teste no jogo (pacote `VegasShadows-0.1.3.zip` instalado pelo Amethyst, Goodsprings, 2026-12-05): instalação aprovada.**
- O zip foi instalado como o mod `VegasShadows-0.1.3`, com o "Vegas Shadows - DEV" desativado. `Data/NVSE/Plugins/VegasShadows.ini` aponta para o INI do pacote.
- Log: 0.1.3 (build de 2026-12-04 23:36), Shader Loader 140, DR 131. Configuração vinda do INI de referência: `iVSPreset=0`, `iVSCascadeRes=2048` (atlas 4096²), `fVSDistance=10000`, `fVSNearCascade=1000`. Nenhum ERRO e nenhum crash log.
- O MCM abriu sem aviso de versão da DLL (o pacote pede a 103).
- **Resolução 3072 pelo menu:** "Resolução do atlas: 2048 -> 3072" e atlas de 6144². Fecha a pendência do 23º teste.
- Predefinição Ultra pelo menu: "Preset 4 (Ultra) aplicado e gravado no INI", com resolução 3072 → 4096 (atlas 8192²) e raios 1284 / 4970 / 9934 / 17974.
- **Os comentários do INI sobrevivem à gravação do MCM:** 38 linhas `;` depois do teste, com `uPreset=4`, `uCascadeResolution=4096` e `fDistance=14000`. Diferenças cosméticas: as linhas em branco entre as seções somem, e uma linha de comentário com `=` perdeu os espaços (`1000=about 14 m`).
- O Pip-Boy e a ida a um interior passaram, segundo o usuário. No log, um intervalo com `IsActive` em 172 de 394, trava 2 e "frames com >1 chamada" em 1–2, ou seja, o load.
- CPU com o Ultra: travessia 1,7–2,6 ms e atlas 2,5–3,9 ms. Hook = efeito em exterior (600/600).
