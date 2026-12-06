# Vegas Shadows — testes pendentes

Lista única do que falta testar no jogo. Ela junta a seção "Testes pendentes (sem etapa)" do plano e as "Pendências de teste" do Progresso, como estavam em 2026-12-06. Claude não roda o jogo: o roteiro sai daqui (skill `teste-no-jogo`) e o resultado vai para `historico/<etapa>.md` (skill `registrar-progresso`).

**Regras:**
- item testado: marque `[x]` com o número do teste ("38º teste") ou mova para "Arquivadas" com o motivo;
- item novo entra na seção da área certa, com a versão que o trouxe.

Os testes no jogo são numerados em sequência global. O último foi o 37º (0.1.13); o próximo é o 38º.

---

## 1. Release e build em teste
- [ ] **0.2.0 no jogo** (release sem teste, D52): o log diz 0.2.0, o MCM abre sem aviso de versão (pede a 200), e a opção "Far Cascades Center" da aba Advanced troca o `iVSCascadeCenter` ao vivo. Substitui o teste da 0.1.7 (D43), que não foi feito. Vale também para o que a v0.3 trouxer.
- [ ] **Fade do alcance radial (0.1.15, D51):** encosta de costas para o sol perto do alcance. Girar parado: a sombra não pode acender nos cantos e apagar no centro, e o fim do alcance deve ser um anel estável em volta da câmera. Conferir no modo 7 e sem mudança perto.

## 2. Critérios de pronto em aberto e estabilidade
- [ ] **Critério 5, reset real do device:** alt-tab e mudança de resolução. O Psycho Engine Fixes instala hooks de reset e borderless. O alt-tab no DXVK em janela sem borda não gera reset: testar com troca de modo de janela ou de resolução. Inclui o histórico do acúmulo temporal (0.1.1) passando pelo reset.
- [ ] **Critério 5, load a frio em interior:** sol = vetor zero → NaN.
- [ ] **Critério 6, custo:** ≤ 2,5 ms de GPU no Alto em exterior, 1080p. O 31º teste mediu 2,2–3,3 ms; a medição por pass está no log desde o D38.
- [ ] **Estabilidade:** 30 min por locação, com o CrashLogger ativo, na load order atual (critério 6, dispensado na v0.1).
- [ ] **Crash da troca de célula (35º teste), não reproduzido no 36º.** A 0.1.12 deixa a captura ligada. Repetir com o mesmo save de Novac e o mesmo caminho. Se estourar, o processo termina sozinho e deixa `logs\VegasShadows_pilha.log`: o histograma e o topo dizem quem recursa. Sem `VegasShadows.dll` na pilha: confirmar com o mod desligado. Com ele: A/B com `SetGS iVSFrameStats 0` (sonda).

## 3. Desempenho
- [ ] **CPU do pass de atores** (0.1.9, 33º teste): 0,76–0,94 ms contra a meta de 0,3. No 34º teste, a `ComputePalette` deu 0,46–0,50 ms de 0,96–1,07 (~1,3 µs por paleta, ~370 paletas): metade do pass é a paleta.

## 4. Casos difíceis e matriz
- [ ] **Matriz:** Strip, Goodsprings, Vault 21, Hoover Dam × meio-dia/pôr do sol/noite × 1ª/3ª pessoa × chuva/limpo/tempestade de poeira.
- [ ] **Casos difíceis:**
  - mira e scope (**B42 Optics**): a sombra some na mira com scope (0.0.6). Sem compatibilidade por enquanto;
  - Pip-Boy e menus abertos com o **Real Time Menus** (a sombra não pode sumir);
  - VATS/killcam, fast travel;
  - **MSAA 0 e 8** (halos nas bordas);
  - névoa e distância (Dusty Distance, Climate Control);
  - noite com lua cheia e com lua nova (MoonlightNVSE);
  - sombra dupla sob árvores com as sombras de copa ligadas (Cloud Shadows);
  - cubemap do Real Time Reflections (o atlas não pode ser redesenhado);
  - com o VPAO ligado e desligado (ordem dos efeitos);
  - Lake Mead: a sombra não pode cair na água; olhar também o xadrez do modo 3 por baixo da água;
  - atores com muitos ossos ou desmembrados;
  - entrar e sair de interior.

## 5. Não confirmados de builds anteriores
As funções continuam no código, mas faltou o retorno específico. Os passos 2 e 3 da v0.3 trocam as opções de intervalo, de tamanho mínimo e de LOD, então vale reaproveitar estes itens no teste deles.
- [ ] **Cascatas de longe alternadas (0.1.5):**
  - `[gpu]`, CPU e FPS com `iVSFarCascadeInterval` 1, 2 e 4;
  - giro rápido e corrida/veículo: sombra de longe sem escorregar nem piscar;
  - modo 7 sem buracos;
  - `wait` (redesenho completo);
  - limites de `fVSMidMinRadiusTexels` e `fVSFarMinRadiusTexels`;
  - troca de preset pelo MCM.
- [ ] **0.1.6:**
  - FPS e `[gpu]` com `iVSMidCascadeInterval` 1 × 2;
  - binds pulados na linha `[sombra]`;
  - sombra de NPC/veículo a 15–70 m sem atraso nem fantasma;
  - refazer o teste do tamanho mínimo, que não ficou no log da 0.1.5.
- [ ] **LOD de terreno (0.0.20+):** sem retorno ainda (15º teste): borda da área carregada com `fVSDistance 20000`, encosta íngreme com `iVSLodTerrain 4` × `1`, acne ao meio-dia.
- [ ] **Reavaliar o corte do LOD de terreno na área carregada** (0.0.21, `333bcba`, revertido em `f4a7824`). O corte foi descartado por uma lentidão que, depois se viu, vinha da recarga contínua dos shaders (17º teste), não dele.
  - Reaplicar o `333bcba` (PS com `clip` e `iVSLodClip`).
  - Medir FPS e "atlas ms" contra o drop (`iVSLodClip 0`).
  - Em Goodsprings às 17h30, ver se a sombra à direita da estrada (15º teste) some com o corte.
  - Se o custo for baixo, rever o D30.
- [ ] **LOD de objetos (0.0.22, testar na 0.0.23):**
  - geometrias aceitas e podadas por "carregadas" na linha `[lod obj]`;
  - sombra de prédios e rochas distantes ao sol baixo;
  - nenhuma sombra dupla dentro da área carregada (`iVSLodObjects 4` × `0`);
  - custo (FPS e `[stats]`) com 4, 2 e 0.
- [ ] **Face de costas para o sol (0.0.24):**
  - no lugar do 19º teste, girar a câmera ao redor da parede: o brilho não muda;
  - a parede de costas com o mesmo tom do chão em sombra à frente dela;
  - linha onde o N·L muda de sinal sem degrau;
  - grama e árvores na sombra de um prédio, olhando contra o sol: não podem acender;
  - chão distante ao entardecer sem cintilar.
- [ ] **Riscos visuais do D33 (0.0.26)**, sem retorno específico no 22º teste: cartões de folhagem e grama vistos contra o sol; pontos escuros em fios e alambrados; terreno facetado com sol baixo (alargar a rampa se aparecer); parede quase paralela ao sol ao meio-dia.
- [ ] **Parede em dois tons** (20º teste, 0.0.24; conferir na 0.0.26, com `iVSBackFace 2`): parede de costas para o sol, com N·L < 0, ainda escura à esquerda e clara à direita, com uma divisa reta. No mesmo lugar, comparar `iVSEnabled 0` com `iVSDebugMode 5` e `9` para separar a nossa máscara da iluminação do jogo e dos outros mods.
- [ ] **Cascata 0 com alcance fixo (0.1.3):** aprovada no 26º teste. Fica sem confirmação a correção da faixa perto da câmera com FOV de 75° (o perfil usa 96°).
- [ ] **Acúmulo temporal (0.1.1):** aprovado no 24º teste sem detalhe por caso. Fica em aberto o chão rasante distante no modo 11 (rejeição de 3 %). O reset do device com o histórico está no critério 5.
- [ ] Recorte da sombra das folhas numa árvore de copa cheia (0.0.13): Goodsprings só tem árvores ralas.
- [ ] Conferir na 0.0.16 (padrão `iVSSlopeMode 1`) que as sombras perto continuam presas na base dos objetos.
- [ ] Meio texel de deslocamento entre o desenho no atlas e a amostragem (convenção do D3D9): não apareceu no 4º teste; rever com 4 cascatas.
- [ ] Gatilho de recarga dos shaders do Shader Loader.

## 6. Só se o cache estático voltar a ser padrão
O `iVSStaticCache` está desligado por padrão (D50).
- [ ] **Cache estático (0.1.14, opção, D50):** não testados no 37º teste: eventos (`disable`/`enable`, `setpos`), alt-tab e interior com o cache ligado.
- [ ] **Passo 4, o que faltou no 36º teste:** `disable`/`enable` no console numa estática (`[refs]` Enable/Disable > 0; com a proposta do passo 5, é o evento que invalida a camada); bandeiras ou moinhos à vista (`[controlador]` "moveram" > 0 na classe move).
- [ ] **Custo do `iVSCascadeCenter 1` com o cache** (passo 5): ~+0,7 ms de CPU na 0.1.10 (34º teste). O padrão 1 foi mantido na release 0.2.0 sem medir de novo (D52).
  - `[stale]` girando: "forçou" ≈ 0;
  - `[sol]`: raios e texels das 1–3 ~1,26×;
  - modo 7: faixas concêntricas, sem borda dura depois de andar;
  - nitidez a 15–70 m;
  - mira com luneta: raio estável, sem redesenho por raio;
  - custo em `[sombra] por cascata`, `[gpu atlas]` e `[atlas cpu]`;
  - tempo das paletas.

---

## Arquivadas
Itens que saíram da lista sem teste próprio, com o motivo. O texto original está no backup `../vegas-shadows-docs-backup-2026-12-06/VegasShadows-Progresso.md`.
- **Fase 2 no jogo** (Goodsprings/Novac, meio-dia: "TES validado", `[sol]`/`[sombra]`, modos 4–6, modo 0 alinhado, pôr do sol, noite, load a frio, Pip-Boy, VPAO, RTR, névoa): superado pelos testes da Fase 2 em diante. O que sobrou está em "Casos difíceis" e no critério 5.
- **Casos de borda da Fase 2** (interior com load a frio, névoa, noite com lua cheia e nova, VPAO ligado e desligado, cubemap do RTR): todos estão em "Casos difíceis" e no critério 5.
- **Tempo de GPU (0.1.4):** era resultado, não pendência (28º teste: medição validada, 6–9 ms com 8192², ~90 % no atlas; 29º teste: ~1 µs por draw em qualquer resolução, 3,3–3,9 ms com 2048², FPS 75 desligado contra < 60 ligado). Já está em [historico/v0.1-validacao.md](historico/v0.1-validacao.md).
- **Desempenho de CPU com muitos atores (0.0.12):** travessia ~2,4 ms + atlas ~3,7 ms. Superado pelo item "CPU do pass de atores" (0.1.9+); as ideias foram para "Ideias sem etapa" no [PLANO.md](PLANO.md).
- **Glide do sol em degraus de ~0,26°** com o sol baixo (0.0.11): só vale com `iVSQuantizeSun 1`, que não é mais o padrão (D34).
