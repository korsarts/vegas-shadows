#pragma once
// Opções do Vegas Shadows. Cada uma é um CustomGameSetting: lida do INI na carga e
// ajustável ao vivo pelo console (SetGS) ou, a partir da Fase 5, pelo MCM.
// Os nomes usam o prefixo "i": o SetGS do jogo só conhece os tipos de GMST (f, i, s) e responde
// "UNKNOWN TYPE" para "b"/"u".

#include "Misc/CustomGameSetting.hpp"

namespace Settings {

enum DebugMode : uint32_t {
	kDebug_Off        = 0,
	kDebug_Depth      = 1,  // depth linear (céu preto)
	kDebug_WorldGrid  = 2,  // posição reconstruída: grade de 1 m fixa no mundo
	kDebug_BlendTest  = 3,  // xadrez multiplicado sobre a cena (testa o blend e o ponto de inserção)
	kDebug_Atlas      = 4,  // atlas inteiro (4 cascatas, 2×2) num quadrado à esquerda da tela
	kDebug_RawMask    = 5,  // máscara antes do blur
	kDebug_Mask       = 6,  // máscara depois do blur
	kDebug_Cascade    = 7,  // máscara com a área de cada cascata em tom mais escuro (Near clara -> Lod escura)
	kDebug_EngineInput = 8, // diagnóstico: 2ª entrada do Apply ligada pela engine, crua
	kDebug_NdotL      = 9,  // N·L da normal reconstruída (sem sombra)
	kDebug_CascadeOnly = 10, // tom por cascata sem a sombra; 1,0 na faixa de transição
	kDebug_Temporal   = 11, // acúmulo temporal: 1 = histórico aceito, 0,5 = cortado pelo clamp, 0 = rejeitado
	kDebug_Penumbra   = 12, // raio da penumbra dilatado em px / fVSPenumbraMaxPx (D76; com o blur desligado, o raio cru)
	kDebug_Count
};

extern CustomGameSetting bEnabled;    // iVSEnabled
extern CustomGameSetting uPreset;     // iVSPreset: 0 = personalizado, 1-4 = Low/Medium/High/Ultra (aplicado ao mudar)
extern CustomGameSetting uDebugMode;  // iVSDebugMode
extern CustomGameSetting uDump;       // iVSDump: 1 = salvar atlas, máscara e blur em .dds no próximo frame
extern CustomGameSetting uDumpPlayer; // iVSDumpPlayer: no próximo frame, 1 = árvore do jogador (v0.4 passo 1), 2 = pose de 1ª pessoa e sonda (passo 3a); só console
extern CustomGameSetting bFrameStats; // iVSFrameStats
extern CustomGameSetting uDebugSkip;  // iVSDebugSkip: bisseção, bit 1 = não desenha casters, bit 2 = efeito inativo, bit 4 = sem a divisão 0/1 (D78), bit 8 = dilatação do blur pelo máximo (padrão: só no lado aceso)

// Sombra. Todas ajustáveis ao vivo; a resolução recria o atlas no próximo frame.
extern CustomGameSetting fDistance;        // fVSDistance: alcance das 4 cascatas a partir do near (unidades do jogo)
extern CustomGameSetting fCascadeLambda;   // fVSCascadeLambda: splits, 0 = uniformes, 1 = logarítmicos (cascatas 1-3 com fVSNearCascade > 0)
extern CustomGameSetting fNearCascade;     // fVSNearCascade: fim da cascata 0 (unidades), fixo; 0 = só pelo λ (D36)
extern CustomGameSetting uCascadeCenter;   // iVSCascadeCenter: centro das esferas das cascatas 1-3, 0 = à frente da câmera (D36), 1 = na câmera (v0.2, passo 3)
extern CustomGameSetting bCasterCulling;   // iVSCasterCulling: casters cuja sombra não cai no frustum da câmera ficam de fora (v0.5, D64)
extern CustomGameSetting fCasterMargin;    // fVSCasterMargin: margem angular dos planos do corte (graus, 0-30, D65)
extern CustomGameSetting fHandoverBlend;   // fVSHandoverBlend: largura da transição entre cascatas (unidades)
extern CustomGameSetting fDarkness;        // fVSDarkness: 0 = sem sombra, 1 = preto
// Por cascata (v0.3 passo 2, D55; antes D39, D40, D41): índice = cascata.
constexpr uint32_t kCascades = 4;
extern CustomGameSetting fCascade1End;     // fVSCascade1End: fim da cascata 1 (unidades); 0 = pelo λ
extern CustomGameSetting fCascade2End;     // fVSCascade2End: fim da cascata 2 (unidades); 0 = pelo λ
extern CustomGameSetting uCascadeRes[kCascades];      // iVSCascadeRes0..3: lado da cascata no atlas (1024-4096)
extern CustomGameSetting fMinRadius[kCascades];       // fVSMinRadius0..3: caster menor que isso (em texels) fica de fora da cascata
extern CustomGameSetting uInterval[kCascades];        // iVSInterval1..3: cascata redesenhada a cada N frames (1-4); [0] sem uso nem Initialize (Interval(0) = 1)
extern CustomGameSetting fCascadeDarkness[kCascades]; // fVSCascadeDarkness0..3: multiplicador de fVSDarkness na cascata (0-1)
extern CustomGameSetting bStaticCache;     // iVSStaticCache: camada estática cacheada nas cascatas 1-3 (v0.2, passo 5; D48, D49)
extern CustomGameSetting fSkyTint;         // fVSSkyTint: quanto a sombra puxa para a cor do céu
extern CustomGameSetting fBlurSharpness;   // fVSBlurSharpness: peso da diferença de profundidade no blur
extern CustomGameSetting fPenumbraAngle;   // fVSPenumbraAngle: diâmetro angular do sol para a penumbra (graus, 0-5; 0 = desligado, D76)
extern CustomGameSetting fPenumbraMaxPx;   // fVSPenumbraMaxPx: teto do raio da penumbra na tela (px, 4-64, D76)
extern CustomGameSetting fPenumbraMinPx;   // fVSPenumbraMinPx: piso do raio do blur na tela (px, 0,5-4, D76)
extern CustomGameSetting bSoftShadows;     // iVSSoftShadows: penumbra variável (0 = blur antigo e sem a divisão 0/1, D76)
// Ajuste do blur de raio variável (v0.7, Fase 5, D80).
extern CustomGameSetting uBlurDilTaps;     // iVSBlurDilTaps: taps da dilatação por lado (2-16)
extern CustomGameSetting uBlurGaussTaps;   // iVSBlurGaussTaps: taps da gaussiana por lado (2-12)
extern CustomGameSetting fBlurDepthTol;    // fVSBlurDepthTol: tolerância de profundidade do peso em mundo, fração de z (0-0,05)
extern CustomGameSetting fBlurDilCurve;    // fVSBlurDilCurve: expoente do espaçamento dos taps da dilatação (1 = linear, o padrão; 2 = quadrático; 1-3)
// Por tipo de objeto (v0.3 passo 3, D56): índice = ObjectType. Seção [Objects] do INI.
enum ObjectType : uint32_t {
	kObj_Static    = 0,  // refs de tipo parado (sem controlador nem movimento recente)
	kObj_Dynamic   = 1,  // refs que se movem: portas, itens, MSTT, controlador, movidas por script
	kObj_Npc       = 2,  // NPCs e criaturas
	kObj_Player    = 3,  // o jogador
	kObj_Trunk     = 4,  // troncos e galhos SpeedTree
	kObj_Leaf      = 5,  // folhas SpeedTree
	kObj_Land      = 6,  // terreno das células carregadas (sem teste de tamanho, D25)
	kObj_LodLand   = 7,  // LOD de terreno (sem teste de tamanho, D30)
	kObj_LodObject = 8,  // LOD de objetos
	kObj_Count
};
extern CustomGameSetting bTypeShadows[kObj_Count];     // iVS<Tipo>Shadows: 1 = o tipo faz sombra (D57)
extern CustomGameSetting uTypeLastCascade[kObj_Count]; // iVS<Tipo>LastCascade: última cascata (0-3) em que o tipo faz sombra, sempre a partir da 0 (D57)
extern CustomGameSetting fTypeScale[kObj_Count];    // fVS<Tipo>MinRadiusScale: multiplicador de fVSMinRadius0..3 (0 = sem teste); sem Initialize no terreno e no LOD de terreno
extern CustomGameSetting uFirstPersonPose; // iVSFirstPersonPose: braços e arma restaurados: 0 animação de 3ª pessoa, 1 de 1ª presa à câmera (v0.4, D62; o 2 = tronco saiu na 0.5.2, D68)
extern CustomGameSetting uFirstPersonBody; // iVSFirstPersonBody: jogador em 1ª pessoa com o EC, partes restauradas na sombra: 1 cabeça, 2 braços, 4 arma de 3ª pessoa (v0.4, D60)
extern CustomGameSetting uBackFace;        // iVSBackFace: face de costas para o sol, 0 = atlas, 1 = luz (D31), 2 = sombra (padrão, D33)
extern CustomGameSetting bQuantizeSun;     // iVSQuantizeSun: direção do sol em passos, com glide entre eles (padrão 0, D34)
extern CustomGameSetting fSunStep;         // fVSSunStep: passo da quantização (graus)
extern CustomGameSetting fSunGlide;        // fVSSunGlide: duração do glide entre passos (segundos; 0 = salto)
extern CustomGameSetting fTemporal;        // fVSTemporal: peso do histórico no acúmulo temporal da máscara a 60 fps (0 = desligado, D34)
extern CustomGameSetting fDepthBias;       // fVSDepthBias: bias constante da comparação, em clip z do mapa (× 2R em unidades)
extern CustomGameSetting fNormalOffset;    // fVSNormalOffset: normal offset em texels da cascata (× inclinação)
extern CustomGameSetting uSlopeMode;       // iVSSlopeMode: inclinação do normal offset, 0 = 1 - N·L, 1 = sen θ (padrão, D26)
extern CustomGameSetting fSlopeBias;       // fVSSlopeBias: slope-scaled bias no atlas, em texels × (variação de z por texel) (padrão 3, D28)
extern CustomGameSetting fSlopeMin;        // fVSSlopeMin: piso (0..1) da inclinação do normal offset (padrão 1 = offset cheio, D29)

enum Preset : uint32_t {
	kPreset_Custom = 0,
	kPreset_Low    = 1,
	kPreset_Medium = 2,
	kPreset_High   = 3,  // = padrões do Load() e do INI distribuído
	kPreset_Ultra  = 4,
	kPreset_Count
};

void Load();
// Chamado 1×/frame pelo hook: se iVSPreset mudou para 1-4, grava os valores do preset nas opções e no INI.
void ApplyPresetIfChanged();
// Grava a resolução das 4 cascatas na opção e no INI (fallback quando o atlas não pôde ser criado).
void WriteCascadeRes(const uint32_t (&auiRes)[kCascades]);

// Intervalo de redesenho da cascata, limitado a 1-4; a cascata 0 é sempre 1.
inline uint32_t Interval(uint32_t auiCascade) {
	if (auiCascade == 0 || auiCascade >= kCascades)
		return 1;
	uint32_t u = uInterval[auiCascade].UInt();
	return u < 1 ? 1 : (u > 4 ? 4 : u);
}
// Multiplicador da escuridão na cascata, limitado a 0-1 (NaN vira 1).
inline float CascadeDarkness(uint32_t auiCascade) {
	const float f = fCascadeDarkness[auiCascade].Float();
	return f >= 0.0f ? (f <= 1.0f ? f : 1.0f) : (f < 0.0f ? 0.0f : 1.0f);
}
// Máscara de cascatas do tipo (4 bits): da 0 até a última, ou 0 com o tipo desligado.
inline uint32_t TypeCascades(uint32_t auiType) {
	if (!bTypeShadows[auiType].Bool())
		return 0;
	const uint32_t uiLast = uTypeLastCascade[auiType].UInt();
	return (2u << (uiLast < kCascades ? uiLast : kCascades - 1)) - 1;
}
// Multiplicador do tamanho mínimo do tipo, 0-100 (NaN e negativo viram 0, inf vira 100); 0 no terreno e no LOD
// de terreno (sem teste).
inline float TypeScale(uint32_t auiType) {
	if (auiType == kObj_Land || auiType == kObj_LodLand)
		return 0.0f;
	const float f = fTypeScale[auiType].Float();
	return f > 0.0f ? (f < 100.0f ? f : 100.0f) : 0.0f;
}
// Ângulo do sol em graus, 0-5 (NaN vira 0). Com iVSSoftShadows 0 vale 0: máscara, blur e divisão 0/1 (D78) desligam
// juntos e o visual volta ao da 0.6.0.
inline float PenumbraAngle() {
	if (!bSoftShadows.Bool())
		return 0.0f;
	const float f = fPenumbraAngle.Float();
	return f > 0.0f ? (f < 5.0f ? f : 5.0f) : 0.0f;
}
// Raio mínimo do blur em px, 0,5-4 (NaN vira 1,5).
inline float PenumbraMinPx() {
	const float f = fPenumbraMinPx.Float();
	return f >= 0.5f ? (f <= 4.0f ? f : 4.0f) : (f < 0.5f ? 0.5f : 1.5f);
}
// Raio máximo da penumbra em px, 4-64 (NaN vira 48).
inline float PenumbraMaxPx() {
	const float f = fPenumbraMaxPx.Float();
	return f >= 4.0f ? (f <= 64.0f ? f : 64.0f) : (f < 4.0f ? 4.0f : 48.0f);
}
// Ajuste do blur (Fase 5): presos à faixa; NaN vira o padrão.
inline uint32_t BlurDilTaps() { const uint32_t u = uBlurDilTaps.UInt(); return u < 2 ? 2 : (u > 16 ? 16 : u); }
inline uint32_t BlurGaussTaps() { const uint32_t u = uBlurGaussTaps.UInt(); return u < 2 ? 2 : (u > 12 ? 12 : u); }
inline float BlurDepthTol() {
	const float f = fBlurDepthTol.Float();
	return f >= 0.0f ? (f <= 0.05f ? f : 0.05f) : (f < 0.0f ? 0.0f : 1.0f / 1024.0f);
}
inline float BlurDilCurve() {
	const float f = fBlurDilCurve.Float();
	return f >= 1.0f ? (f <= 3.0f ? f : 3.0f) : 1.0f;
}
inline uint32_t DebugMode() { uint32_t u = uDebugMode.UInt(); return u < kDebug_Count ? u : kDebug_Off; }
// Lado da cascata: múltiplo de 1024 (arredondado para baixo) entre 1024 e 4096, como o slider do MCM.
inline uint32_t ClampCascadeRes(uint32_t u) { return u >= 4096 ? 4096 : (u < 1024 ? 1024 : u / 1024 * 1024); }
inline uint32_t CascadeRes(uint32_t auiCascade) { return ClampCascadeRes(uCascadeRes[auiCascade].UInt()); }
// Dump: o hook salva o atlas e passa para 2; o efeito salva a máscara e o blur e volta para 0.
enum DebugSkip : uint32_t {
	kSkip_Casters = 1,  // o hook limpa o atlas mas não desenha os casters
	kSkip_Effect  = 2,  // o efeito fica inativo (o hook continua desenhando o atlas)
	kSkip_NearSplit = 4,  // A/B da divisão entre as cascatas 0 e 1 (D78): a cascata 0 volta a ter todos os casters (D77)
	kSkip_LitDilate = 8,  // A/B do blur (D76, 62º teste): dilatação do raio pelo máximo em todo pixel (o padrão é só no lado aceso)
};
inline bool Skip(uint32_t auiBit) { return (uDebugSkip.UInt() & auiBit) != 0; }
inline uint32_t DumpStage() { return uDump.UInt(); }
inline void     SetDumpStage(uint32_t auiStage) { uDump.uValue.u = auiStage; }
// Dump do jogador (v0.4 passo 1): de um disparo; a travessia loga e volta a opção para 0.
inline uint32_t FirstPersonBody() { return uFirstPersonBody.UInt() & 7u; }
inline uint32_t FirstPersonPose() { return uFirstPersonPose.UInt() ? 1u : 0u; }  // 2 (tronco, até a 0.5.1) vale 1 (D68)
inline uint32_t DumpPlayer() { return uDumpPlayer.UInt(); }
inline void ClearDumpPlayer() { uDumpPlayer.uValue.u = 0; }

} // namespace Settings
