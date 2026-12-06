# Vegas Shadows — plano

Só o que falta fazer. Uma DLL xNVSE que põe sombras do sol em tempo real no Fallout: New Vegas, sobre o Depth Resolve (dependências e arquitetura em [REFERENCIA.md](REFERENCIA.md)).

- Estado e próximo passo: [ESTADO.md](ESTADO.md).
- Testes pendentes: [TESTES.md](TESTES.md).
- O plano rev. 4 completo, com as fases concluídas, está congelado em [historico/plano-arquivo.md](historico/plano-arquivo.md).

**Regra:** este arquivo muda quando o plano muda. Resultado, teste e decisão vão para o histórico, o TESTES e o DECISOES (skill `registrar-progresso`). Etapa concluída vira uma linha na tabela abaixo.

## Etapas concluídas

| Etapa | Concluída | Versões | Histórico |
|---|---|---|---|
| Fase 0 — Ambiente e esqueleto | 2026-12-03 | — | [fase-0](historico/fase-0.md) |
| Fase 1 — Pipeline sem sombra | 2026-12-03 | — | [fase-1](historico/fase-1.md) |
| Fase 2 — Primeira sombra real | 2026-12-03 | 0.0.3–0.0.5 | [fase-2](historico/fase-2.md) |
| Fase 3 — Qualidade | 2026-12-03 | 0.0.6–0.0.12 | [fase-3](historico/fase-3.md) |
| Fase 4 — Mundo distante e árvores | 2026-12-03 | 0.0.13–0.0.24 | [fase-4](historico/fase-4.md) |
| Fase 5 — Configuração e pacote | 2026-12-05 | 0.0.25–0.1.3 | [fase-5](historico/fase-5.md) |
| Validação da v0.1 (release 0.1.7) | 2026-12-05 | 0.1.4–0.1.7 | [v0.1-validacao](historico/v0.1-validacao.md) |
| v0.2 (release 0.2.0) | 2026-12-06 | 0.1.8–0.2.0 | [v0.2](historico/v0.2.md) |

---

## Etapa atual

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

Histórico da etapa: [historico/v0.3.md](historico/v0.3.md).

---

## Depois

### Fase 6 — Interiores (opcional, 5–8 dias)
- [ ] Lâmpadas próximas (`ShadowSceneNode→lights`), cubemaps R32F por lâmpada (`length(pos)/range`), rodízio de atualização das N mais relevantes.
- [ ] Lookup em screen-space somado por luminância, no mesmo efeito.
- Referências: VS `ShadowManager.cpp:1534-1980` (render dos cubemaps), `hlsl/NewVegas/Effects/PointShadows.fx.hlsl:100-145`, `core/PointShadowSchedule.h`; headers `ShadowSceneNode`/`ShadowSceneLight` do VPAO.

### Ideias sem etapa
Nada aqui está decidido. Quando uma ideia entrar numa etapa, ela sai desta lista.
- **Encolher as esferas das cascatas para o alcance** (D51).
- **Máscara em meia resolução**, com upsample bilateral no apply. Foi removida da v0.2, com ganho estimado ≤ 0,25 ms.
- **Arma na sombra:** o viewmodel fica fora do INTZ. A forma antiga, escurecer a luz do jogo, fere o invariante 1 (D13), então isto começa por pesquisa. Hoje é uma limitação no README.
- **CPU dos atores:** limitar os atores por distância, usar só as cascatas perto para eles ou instanciar menos draw calls (ideias da 0.0.12; a paleta por frame já entrou na 0.1.9, D45).
- **Cache estático sem saltos:** limite do sol menor ou as 3 camadas juntas (alternativas do D50).
- **Corte do LOD de terreno dentro da área carregada:** reaplicar o `333bcba` e medir. O teste está em [TESTES.md](TESTES.md), "Não confirmados".

---

## Critérios de pronto em aberto
Herdados da v0.1 (critérios completos em [historico/plano-arquivo.md](historico/plano-arquivo.md), §5). Os critérios 1–4 e 7 foram cumpridos.
- **5.** Sobrevive a alt-tab e mudança de resolução (reset do device). Não testado (D43, D52).
- **6.** Custo ≤ 2,5 ms/frame em exterior e nenhum crash em 30 min por locação. Medido 2,2–3,3 ms no Alto (31º teste); a sessão de 30 min não foi feita.

## Riscos em aberto

| Risco | Prob. | Impacto | Mitigação |
|---|---|---|---|
| Efeito de tela via DR | baixa | médio | construtor `0xBA4080` conhecido e modelo funcionando no VPAO; seguir a mesma estrutura |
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
