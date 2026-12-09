#include "Settings.hpp"

namespace Settings {

CustomGameSetting bEnabled;
CustomGameSetting uPreset;
CustomGameSetting uDebugMode;
CustomGameSetting uDump;
CustomGameSetting uDumpPlayer;
CustomGameSetting bFrameStats;
CustomGameSetting uDebugSkip;
CustomGameSetting fDistance;
CustomGameSetting fCascadeLambda;
CustomGameSetting fHandoverBlend;
CustomGameSetting fDarkness;
CustomGameSetting fCascade1End;
CustomGameSetting fCascade2End;
CustomGameSetting uCascadeRes[kCascades];
CustomGameSetting fMinRadius[kCascades];
CustomGameSetting uInterval[kCascades];
CustomGameSetting fCascadeDarkness[kCascades];
CustomGameSetting bStaticCache;
CustomGameSetting fSkyTint;
CustomGameSetting fBlurSharpness;
CustomGameSetting fPenumbraAngle;
CustomGameSetting fPenumbraMaxPx;
CustomGameSetting fPenumbraMinPx;
CustomGameSetting bSoftShadows;
CustomGameSetting uBlurDilTaps;
CustomGameSetting uBlurGaussTaps;
CustomGameSetting fBlurDepthTol;
CustomGameSetting fBlurDilCurve;
CustomGameSetting bTypeShadows[kObj_Count];
CustomGameSetting uTypeLastCascade[kObj_Count];
CustomGameSetting fTypeScale[kObj_Count];
CustomGameSetting uFirstPersonBody;
CustomGameSetting uFirstPersonPose;
CustomGameSetting uBackFace;
CustomGameSetting bQuantizeSun;
CustomGameSetting fSunStep;
CustomGameSetting fTemporal;
CustomGameSetting fNearCascade;
CustomGameSetting uCascadeCenter;
CustomGameSetting bCasterCulling;
CustomGameSetting fCasterMargin;
CustomGameSetting fSunGlide;
CustomGameSetting fDepthBias;
CustomGameSetting fNormalOffset;
CustomGameSetting uSlopeMode;
CustomGameSetting fSlopeBias;
CustomGameSetting fSlopeMin;

namespace {
constexpr const char* kIniPath = ".\\Data\\NVSE\\Plugins\\VegasShadows.ini";

uint32_t ReadUInt(const char* apSection, const char* apKey, uint32_t auiDefault) {
	return GetPrivateProfileIntA(apSection, apKey, static_cast<INT>(auiDefault), kIniPath);
}

float ReadFloat(const char* apSection, const char* apKey, float afDefault) {
	char cDefault[32], cValue[32];
	sprintf_s(cDefault, "%g", afDefault);
	GetPrivateProfileStringA(apSection, apKey, cDefault, cValue, sizeof(cValue), kIniPath);
	char* pEnd = nullptr;
	float fValue = strtof(cValue, &pEnd);
	return pEnd != cValue ? fValue : afDefault;
}

void WriteUInt(const char* apSection, const char* apKey, uint32_t auiValue) {
	char cValue[16];
	sprintf_s(cValue, "%u", auiValue);
	WritePrivateProfileStringA(apSection, apKey, cValue, kIniPath);
}

void WriteFloat(const char* apSection, const char* apKey, float afValue) {
	char cValue[32];
	sprintf_s(cValue, "%g", afValue);
	WritePrivateProfileStringA(apSection, apKey, cValue, kIniPath);
}

// Nomes das opções por cascata (o jogo guarda o ponteiro do nome: literais). Intervalo: só as cascatas 1-3.
constexpr const char* kResNames[kCascades]        = { "iVSCascadeRes0", "iVSCascadeRes1", "iVSCascadeRes2", "iVSCascadeRes3" };
constexpr const char* kResKeys[kCascades]         = { "uCascadeResolution0", "uCascadeResolution1", "uCascadeResolution2",
                                                      "uCascadeResolution3" };
constexpr const char* kMinRadiusNames[kCascades]  = { "fVSMinRadius0", "fVSMinRadius1", "fVSMinRadius2", "fVSMinRadius3" };
constexpr const char* kMinRadiusKeys[kCascades]   = { "fMinRadiusTexels0", "fMinRadiusTexels1", "fMinRadiusTexels2",
                                                      "fMinRadiusTexels3" };
constexpr const char* kIntervalNames[kCascades]   = { nullptr, "iVSInterval1", "iVSInterval2", "iVSInterval3" };
constexpr const char* kIntervalKeys[kCascades]    = { nullptr, "uInterval1", "uInterval2", "uInterval3" };
constexpr const char* kDarknessNames[kCascades]   = { "fVSCascadeDarkness0", "fVSCascadeDarkness1", "fVSCascadeDarkness2",
                                                      "fVSCascadeDarkness3" };
constexpr const char* kDarknessKeys[kCascades]    = { "fCascadeDarkness0", "fCascadeDarkness1", "fCascadeDarkness2",
                                                      "fCascadeDarkness3" };

// Nomes das opções por tipo de objeto (v0.3 passo 3, D56, D57), na ordem de ObjectType. Terreno e LOD de terreno
// sem multiplicador (não passam pelo teste de tamanho).
constexpr const char* kTypeOnNames[kObj_Count]    = { "iVSStaticShadows", "iVSDynamicShadows", "iVSNpcShadows",
                                                      "iVSPlayerShadows", "iVSTrunkShadows", "iVSLeafShadows",
                                                      "iVSLandShadows", "iVSLodLandShadows", "iVSLodObjectShadows" };
constexpr const char* kTypeOnKeys[kObj_Count]     = { "bStaticShadows", "bDynamicShadows", "bNpcShadows",
                                                      "bPlayerShadows", "bTrunkShadows", "bLeafShadows",
                                                      "bLandShadows", "bLodLandShadows", "bLodObjectShadows" };
constexpr const char* kTypeLastNames[kObj_Count]  = { "iVSStaticLastCascade", "iVSDynamicLastCascade",
                                                      "iVSNpcLastCascade", "iVSPlayerLastCascade", "iVSTrunkLastCascade",
                                                      "iVSLeafLastCascade", "iVSLandLastCascade",
                                                      "iVSLodLandLastCascade", "iVSLodObjectLastCascade" };
constexpr const char* kTypeLastKeys[kObj_Count]   = { "uStaticLastCascade", "uDynamicLastCascade", "uNpcLastCascade",
                                                      "uPlayerLastCascade", "uTrunkLastCascade", "uLeafLastCascade",
                                                      "uLandLastCascade", "uLodLandLastCascade",
                                                      "uLodObjectLastCascade" };
// Máscaras da 0.2.3 (D56, só builds de teste): lidas na migração e apagadas do INI.
constexpr const char* kTypeMaskKeys023[kObj_Count] = { "uStaticCascades", "uDynamicCascades", "uNpcCascades",
                                                       "uPlayerCascades", "uTrunkCascades", "uLeafCascades",
                                                       "uLandCascades", "uLodLandCascades", "uLodObjectCascades" };
constexpr const char* kTypeScaleNames[kObj_Count] = { "fVSStaticMinRadiusScale", "fVSDynamicMinRadiusScale",
                                                      "fVSNpcMinRadiusScale", "fVSPlayerMinRadiusScale",
                                                      "fVSTrunkMinRadiusScale", "fVSLeafMinRadiusScale", nullptr, nullptr,
                                                      "fVSLodObjectMinRadiusScale" };
constexpr const char* kTypeScaleKeys[kObj_Count]  = { "fStaticMinRadiusScale", "fDynamicMinRadiusScale",
                                                      "fNpcMinRadiusScale", "fPlayerMinRadiusScale",
                                                      "fTrunkMinRadiusScale", "fLeafMinRadiusScale", nullptr, nullptr,
                                                      "fLodObjectMinRadiusScale" };
constexpr const char* kObjects = "Objects";

// Valores de cada preset. As chaves do INI são as mesmas que o Load() lê. O High repete os padrões.
// Por cascata desde a 0.2.2 (D55), com os mesmos valores de antes (resolução igual nas 4, cascatas 2 e 3 iguais).
// Por tipo desde a 0.2.3 (D56, D57): liga/desliga do LOD de objetos, do LOD de terreno, dos troncos e das folhas
// (com a última cascata em 3) e o multiplicador dos atores (NPCs e jogador), no lugar de iVSLodObjects/iVSLodTerrain
// (contagem), iVSTreeShadows (bits) e fVSActorMinRadiusTexels (texels nas cascatas 1-3; ≈ 0,1 × o mínimo da cascata
// 3 em todos os presets). O "LOD só nas cascatas de longe" do Low e do Medium saiu com a D57 (ligado em todas).
// Refeitos na 0.7.1 (D81) a partir do custo medido na 0.6.16: o High é o INI de equilíbrio do usuário. Entram a última
// cascata dos estáticos, dinâmicos e atores (a maior alavanca de custo: só terreno, LOD e árvores nas de longe), o λ,
// a penumbra e os taps da dilatação; o 1/2/2 do Ultra sai (os intervalos custavam ~2 ms).
struct PresetValues {
	uint32_t uiCascadeRes[kCascades];
	float    fDistance;
	uint32_t uiLodObject;            // liga/desliga
	uint32_t uiLodLand;
	float    fMinRadius[kCascades];  // D40
	uint32_t uiTrunk;
	uint32_t uiLeaf;
	uint32_t uiInterval[kCascades];  // [0] sem uso; D39, D41
	float    fActorScale;            // NPCs e jogador (D45, D56)
	uint32_t uiObjLast;              // última cascata dos estáticos, dinâmicos, NPCs e jogador (D81)
	float    fLambda;                // fVSCascadeLambda
	uint32_t uiSoft;                 // iVSSoftShadows
	uint32_t uiDilTaps;              // iVSBlurDilTaps
};
constexpr const char*  kPresetNames[kPreset_Count] = { "personalizado", "Low", "Medium", "High", "Ultra" };
constexpr PresetValues kPresets[kPreset_Count] = {
	{},  // personalizado: não usado
	{ { 2048, 1024, 1024, 1024 }, 12000.0f, 0, 1, { 4.0f, 8.0f, 60.0f, 60.0f }, 1, 0, { 1, 2, 4, 4 }, 0.1f, 1, 1.0f, 0, 6 },  // Low
	{ { 2048, 2048, 1024, 1024 }, 20000.0f, 1, 1, { 3.0f, 6.0f, 45.0f, 45.0f }, 1, 1, { 1, 2, 4, 4 }, 0.1f, 1, 1.0f, 1, 6 },  // Medium
	{ { 4096, 2048, 1024, 1024 }, 30000.0f, 1, 1, { 2.0f, 4.0f, 30.0f, 30.0f }, 1, 1, { 1, 2, 4, 4 }, 0.1f, 1, 1.0f, 1, 8 },  // High
	{ { 4096, 4096, 2048, 2048 }, 30000.0f, 1, 1, { 1.5f, 3.0f, 20.0f, 20.0f }, 1, 1, { 1, 2, 4, 4 }, 0.1f, 2, 1.0f, 1, 8 },  // Ultra
};
// Tipos cujo liga/desliga o preset controla (a última cascata deles vai para 3), na ordem dos campos.
constexpr uint32_t kPresetTypes[] = { kObj_LodObject, kObj_LodLand, kObj_Trunk, kObj_Leaf };
inline uint32_t PresetOn(const PresetValues& k, uint32_t auiIndex) {
	const uint32_t kOn[] = { k.uiLodObject, k.uiLodLand, k.uiTrunk, k.uiLeaf };
	return kOn[auiIndex];
}
// Tipos cuja última cascata o preset controla (sem mexer no liga/desliga deles, D81).
constexpr uint32_t kPresetObjTypes[] = { kObj_Static, kObj_Dynamic, kObj_Npc, kObj_Player };

uint32_t uiLastPreset     = 0;
bool     bLoggedBadPreset = false;

// As opções que o preset controla ainda batem com os valores dele? (os valores vêm de constantes ou do INI
// escrito com %g, então a comparação exata basta)
bool MatchesPreset(const PresetValues& k) {
	bool bMatch = fDistance.Float() == k.fDistance && fTypeScale[kObj_Npc].Float() == k.fActorScale &&
	              fTypeScale[kObj_Player].Float() == k.fActorScale;
	for (uint32_t i = 0; i < _countof(kPresetTypes); i++)
		bMatch = bMatch && bTypeShadows[kPresetTypes[i]].UInt() == PresetOn(k, i) &&
		         uTypeLastCascade[kPresetTypes[i]].UInt() == kCascades - 1;
	for (uint32_t t : kPresetObjTypes)
		bMatch = bMatch && uTypeLastCascade[t].UInt() == k.uiObjLast;
	bMatch = bMatch && fCascadeLambda.Float() == k.fLambda && bSoftShadows.UInt() == k.uiSoft &&
	         uBlurDilTaps.UInt() == k.uiDilTaps;
	for (uint32_t i = 0; i < kCascades; i++) {
		bMatch = bMatch && CascadeRes(i) == k.uiCascadeRes[i] && fMinRadius[i].Float() == k.fMinRadius[i];
		if (i > 0)
			bMatch = bMatch && uInterval[i].UInt() == k.uiInterval[i];
	}
	return bMatch;
}
} // namespace

void WriteCascadeRes(const uint32_t (&auiRes)[kCascades]) {
	for (uint32_t i = 0; i < kCascades; i++) {
		uCascadeRes[i].uValue.u = auiRes[i];
		WriteUInt("Shadows", kResKeys[i], auiRes[i]);
	}
}

void ApplyPresetIfChanged() {
	const uint32_t uiPreset = uPreset.UInt();
	if (uiPreset == uiLastPreset) {
		// Uma opção do preset mudou à parte (SetGS, MCM ou fallback da resolução): passa a personalizado,
		// para que escolher o mesmo preset de novo volte a aplicá-lo.
		if (uiPreset != kPreset_Custom && uiPreset < kPreset_Count && !MatchesPreset(kPresets[uiPreset])) {
			uPreset.uValue.u = uiLastPreset = kPreset_Custom;
			WriteUInt("General", "uPreset", kPreset_Custom);
			_MESSAGE("Preset: uma opção mudou à parte; agora personalizado.");
		}
		return;
	}
	if (uiPreset >= kPreset_Count) {
		if (!bLoggedBadPreset) {
			bLoggedBadPreset = true;
			_MESSAGE("Aviso: iVSPreset %u inválido (0-%u). Ignorado.", uiPreset, kPreset_Count - 1);
		}
		return;
	}
	uiLastPreset = uiPreset;
	WriteUInt("General", "uPreset", uiPreset);
	if (uiPreset == kPreset_Custom) {
		_MESSAGE("Preset: personalizado (valores mantidos).");
		return;
	}

	const PresetValues& k = kPresets[uiPreset];
	WriteCascadeRes(k.uiCascadeRes);
	fDistance.uValue.f = k.fDistance;
	WriteFloat("Shadows", "fDistance", k.fDistance);
	for (uint32_t i = 0; i < _countof(kPresetTypes); i++) {
		const uint32_t t = kPresetTypes[i];
		bTypeShadows[t].uValue.u     = PresetOn(k, i);
		uTypeLastCascade[t].uValue.u = kCascades - 1;
		WriteUInt(kObjects, kTypeOnKeys[t], PresetOn(k, i));
		WriteUInt(kObjects, kTypeLastKeys[t], kCascades - 1);
	}
	for (uint32_t t : kPresetObjTypes) {
		uTypeLastCascade[t].uValue.u = k.uiObjLast;
		WriteUInt(kObjects, kTypeLastKeys[t], k.uiObjLast);
	}
	fCascadeLambda.uValue.f = k.fLambda;
	WriteFloat("Shadows", "fCascadeLambda", k.fLambda);
	bSoftShadows.uValue.u = k.uiSoft;
	WriteUInt("Shadows", "bSoftShadows", k.uiSoft);
	uBlurDilTaps.uValue.u = k.uiDilTaps;
	WriteUInt("Shadows", "uBlurDilTaps", k.uiDilTaps);
	for (uint32_t t : { kObj_Npc, kObj_Player }) {
		fTypeScale[t].uValue.f = k.fActorScale;
		WriteFloat(kObjects, kTypeScaleKeys[t], k.fActorScale);
	}
	for (uint32_t i = 0; i < kCascades; i++) {
		fMinRadius[i].uValue.f = k.fMinRadius[i];
		WriteFloat("Shadows", kMinRadiusKeys[i], k.fMinRadius[i]);
		if (i > 0) {
			uInterval[i].uValue.u = k.uiInterval[i];
			WriteUInt("Shadows", kIntervalKeys[i], k.uiInterval[i]);
		}
	}

	_MESSAGE("Preset %u (%s) aplicado e gravado no INI: iVSCascadeRes0-3=%u/%u/%u/%u fVSDistance=%.0f"
	         " fVSMinRadius0-3=%.1f/%.1f/%.1f/%.1f iVSInterval1-3=%u/%u/%u iVSLodObjectShadows=%u iVSLodLandShadows=%u"
	         " iVSTrunkShadows=%u iVSLeafShadows=%u (última cascata 3) fVSNpc/PlayerMinRadiusScale=%.2f"
	         " última cascata de estáticos/dinâmicos/NPCs/jogador=%u fVSCascadeLambda=%.2f iVSSoftShadows=%u"
	         " iVSBlurDilTaps=%u",
	         uiPreset, kPresetNames[uiPreset], k.uiCascadeRes[0], k.uiCascadeRes[1], k.uiCascadeRes[2], k.uiCascadeRes[3],
	         k.fDistance, k.fMinRadius[0], k.fMinRadius[1], k.fMinRadius[2], k.fMinRadius[3], k.uiInterval[1],
	         k.uiInterval[2], k.uiInterval[3], k.uiLodObject, k.uiLodLand, k.uiTrunk, k.uiLeaf,
	         k.fActorScale, k.uiObjLast, k.fLambda, k.uiSoft, k.uiDilTaps);
}

// Lê o INI (GetPrivateProfile, D6) e cria as opções. Seções: General, Shadows, Bias e Debug.
void Load() {
	const bool bIni = GetFileAttributesA(kIniPath) != INVALID_FILE_ATTRIBUTES;
	_MESSAGE("Configuração: %s", bIni ? kIniPath : "INI não encontrado, usando os padrões");

	bEnabled.Initialize("iVSEnabled", static_cast<uint32_t>(ReadUInt("General", "bEnabled", 1) != 0));
	uPreset.Initialize("iVSPreset", ReadUInt("General", "uPreset", kPreset_High));
	uiLastPreset = uPreset.UInt();  // na carga os valores já vêm do INI: não reaplica
	uDebugMode.Initialize("iVSDebugMode", ReadUInt("Debug", "uDebugMode", kDebug_Off));
	uDump.Initialize("iVSDump", 0u);
	uDumpPlayer.Initialize("iVSDumpPlayer", 0u);  // só console, fora do INI (v0.4)
	uDebugSkip.Initialize("iVSDebugSkip", ReadUInt("Debug", "uDebugSkip", 0));
	bFrameStats.Initialize("iVSFrameStats", static_cast<uint32_t>(ReadUInt("Debug", "bFrameStats", 0) != 0));

	// Padrões das opções de preset: os do preset gravado (o High num INI novo); no personalizado, os de antes.
	const uint32_t uiSaved  = uPreset.UInt();
	const bool     bPreset  = uiSaved > kPreset_Custom && uiSaved < kPreset_Count;
	const PresetValues& kDef = kPresets[bPreset ? uiSaved : kPreset_High];
	fDistance.Initialize("fVSDistance", ReadFloat("Shadows", "fDistance", bPreset ? kDef.fDistance : 10000.0f));
	fCascadeLambda.Initialize("fVSCascadeLambda", ReadFloat("Shadows", "fCascadeLambda", bPreset ? kDef.fLambda : 0.5f));
	fHandoverBlend.Initialize("fVSHandoverBlend", ReadFloat("Shadows", "fHandoverBlend", 70.0f));
	fNearCascade.Initialize("fVSNearCascade", ReadFloat("Shadows", "fNearCascade", 1000.0f));
	// Cascatas 1-3 centradas na câmera (0.1.10, v0.2 passo 3): fora dos presets; o padrão final sai do teste A/B.
	uCascadeCenter.Initialize("iVSCascadeCenter", ReadUInt("Shadows", "uCascadeCenter", 1));
	// Corte dos casters pelo frustum da câmera (0.4.1, v0.5, D64, D65): fora dos presets; o padrão final sai do A/B.
	bCasterCulling.Initialize("iVSCasterCulling", static_cast<uint32_t>(ReadUInt("Shadows", "bCasterCulling", 1) != 0));
	fCasterMargin.Initialize("fVSCasterMargin", ReadFloat("Shadows", "fCasterMargin", 10.0f));
	fDarkness.Initialize("fVSDarkness", ReadFloat("Shadows", "fDarkness", 0.6f));
	// Opções por cascata (0.2.2, D55). Num INI antigo sem as chaves novas, o padrão é o do preset gravado, para ele
	// continuar valendo (senão o primeiro frame o trocaria para personalizado); no personalizado, a chave antiga:
	// uCascadeResolution (as 4), fMinRadiusTexels/fMidMinRadiusTexels/fFarMinRadiusTexels (0, 1, 2 e 3; sem elas, a
	// 1 igual à 0 e as de longe 10×, como até a 0.1.4, D40), uMidCascadeInterval (1; sem ela, todo frame, D41) e
	// uFarCascadeInterval (2 e 3; sem ela, 2, D39). As chaves antigas continuam lidas só aqui.
	const uint32_t uiOldRes   = ReadUInt("Shadows", "uCascadeResolution", 2048);
	const float    fOldMin0   = ReadFloat("Shadows", "fMinRadiusTexels", 2.0f);
	const float    fOldFar    = ReadFloat("Shadows", "fFarMinRadiusTexels", 10.0f * fOldMin0);
	const float    fOldMin[kCascades] = { fOldMin0, ReadFloat("Shadows", "fMidMinRadiusTexels", fOldMin0), fOldFar, fOldFar };
	const uint32_t uiOldFar   = ReadUInt("Shadows", "uFarCascadeInterval", 2);
	const uint32_t uiOldMid   = ReadUInt("Shadows", "uMidCascadeInterval", 1) >= 2 ? 2 : 1;  // o limite de antes era 1-2
	const uint32_t uiOldInterval[kCascades] = { 1, uiOldMid, uiOldFar, uiOldFar };
	for (uint32_t i = 0; i < kCascades; i++) {
		uCascadeRes[i].Initialize(kResNames[i], ReadUInt("Shadows", kResKeys[i], bPreset ? kDef.uiCascadeRes[i] : uiOldRes));
		fMinRadius[i].Initialize(kMinRadiusNames[i],
		                         ReadFloat("Shadows", kMinRadiusKeys[i], bPreset ? kDef.fMinRadius[i] : fOldMin[i]));
		if (i > 0)
			uInterval[i].Initialize(kIntervalNames[i],
			                        ReadUInt("Shadows", kIntervalKeys[i], bPreset ? kDef.uiInterval[i] : uiOldInterval[i]));
		// Fora dos presets: 1 = a escuridão de fVSDarkness, como antes.
		fCascadeDarkness[i].Initialize(kDarknessNames[i], ReadFloat("Shadows", kDarknessKeys[i], 1.0f));
	}
	// Fim das cascatas 1 e 2 (0.2.2, D55), fora dos presets: 0 = pelo λ, como antes.
	fCascade1End.Initialize("fVSCascade1End", ReadFloat("Shadows", "fCascade1End", 0.0f));
	fCascade2End.Initialize("fVSCascade2End", ReadFloat("Shadows", "fCascade2End", 0.0f));
	// Cache da camada estática (0.1.13, v0.2 passo 5): fora dos presets, desligado por padrão (37º teste, D50).
	bStaticCache.Initialize("iVSStaticCache", static_cast<uint32_t>(ReadUInt("Shadows", "bStaticCache", 0) != 0));
	fSkyTint.Initialize("fVSSkyTint", ReadFloat("Shadows", "fSkyTint", 0.5f));
	fBlurSharpness.Initialize("fVSBlurSharpness", ReadFloat("Shadows", "fBlurSharpness", 40.0f));
	// Penumbra variável (0.6.11, v0.7, D76): fora dos presets por enquanto.
	fPenumbraAngle.Initialize("fVSPenumbraAngle", ReadFloat("Shadows", "fPenumbraAngle", 0.53f));
	fPenumbraMaxPx.Initialize("fVSPenumbraMaxPx", ReadFloat("Shadows", "fPenumbraMaxPx", 48.0f));
	// Blur de raio variável (0.6.13, v0.7 Fase 4).
	fPenumbraMinPx.Initialize("fVSPenumbraMinPx", ReadFloat("Shadows", "fPenumbraMinPx", 1.5f));
	bSoftShadows.Initialize("iVSSoftShadows", ReadUInt("Shadows", "bSoftShadows", bPreset ? kDef.uiSoft : 1));
	// Ajuste do blur (v0.7, Fase 5; padrões do 63º teste, D80).
	uBlurDilTaps.Initialize("iVSBlurDilTaps", ReadUInt("Shadows", "uBlurDilTaps", bPreset ? kDef.uiDilTaps : 8));
	uBlurGaussTaps.Initialize("iVSBlurGaussTaps", ReadUInt("Shadows", "uBlurGaussTaps", 6));
	fBlurDepthTol.Initialize("fVSBlurDepthTol", ReadFloat("Shadows", "fBlurDepthTol", 0.001f));
	fBlurDilCurve.Initialize("fVSBlurDilCurve", ReadFloat("Shadows", "fBlurDilCurve", 1.0f));
	// Por tipo de objeto (0.2.3, D56), na seção [Objects]. Sem as chaves novas: com preset gravado, os valores dele;
	// no personalizado, as chaves antigas de [Shadows], convertidas: contagem "N da última" (uTerrainCascades,
	// uLodTerrainCascades, uLodObjectCascades) → máscara das N últimas; bits de uActorShadows (1 = NPCs, 2 = jogador)
	// e de uTreeShadows (1 = troncos, 2 = folhas) → 15 ou 0; fActorMinRadiusTexels (texels nas cascatas 1-3, D45) →
	// multiplicador = texels / mínimo da cascata 3. As chaves antigas continuam lidas só aqui.
	auto LastN = [](uint32_t n) { return n >= kCascades ? 0xFu : (((1u << n) - 1) << (kCascades - n)); };
	const uint32_t uiOldActors = ReadUInt("Shadows", "uActorShadows", 3);
	const uint32_t uiOldTrees  = ReadUInt("Shadows", "uTreeShadows", 3);
	const float    fOldActor   = ReadFloat("Shadows", "fActorMinRadiusTexels", 0.0f);
	const float    fMin3       = fMinRadius[3].Float();
	const float    fOldRatio   = fOldActor > 0.0f && fMin3 > 0.0f ? fOldActor / fMin3 : 0.0f;
	const float    fOldActorScale = std::isfinite(fOldRatio) ? fOldRatio : 0.0f;
	uint32_t uiDefMask[kObj_Count];
	float    fDefScale[kObj_Count];
	for (uint32_t t = 0; t < kObj_Count; t++) {
		uiDefMask[t] = 0xF;
		fDefScale[t] = 1.0f;
	}
	uiDefMask[kObj_Npc]    = (uiOldActors & 1) ? 0xF : 0;
	uiDefMask[kObj_Player] = (uiOldActors & 2) ? 0xF : 0;
	uiDefMask[kObj_Land]   = LastN(ReadUInt("Shadows", "uTerrainCascades", 4));
	if (bPreset) {
		for (uint32_t i = 0; i < _countof(kPresetTypes); i++)
			uiDefMask[kPresetTypes[i]] = PresetOn(kDef, i) ? 0xF : 0;
		// Estáticos, dinâmicos e atores (D81): da 0 até a última do preset (os atores mantêm o desligado de
		// uActorShadows).
		for (uint32_t t : kPresetObjTypes)
			if (uiDefMask[t])
				uiDefMask[t] = (1u << (kDef.uiObjLast + 1)) - 1;
		fDefScale[kObj_Npc] = fDefScale[kObj_Player] = kDef.fActorScale;
	}
	else {
		uiDefMask[kObj_LodObject] = LastN(ReadUInt("Shadows", "uLodObjectCascades", 4));
		uiDefMask[kObj_LodLand]   = LastN(ReadUInt("Shadows", "uLodTerrainCascades", 4));
		uiDefMask[kObj_Trunk]     = (uiOldTrees & 1) ? 0xF : 0;
		uiDefMask[kObj_Leaf]      = (uiOldTrees & 2) ? 0xF : 0;
		fDefScale[kObj_Npc] = fDefScale[kObj_Player] = fOldActorScale;
	}
	// Chave nova ausente num INI existente: o valor migrado é gravado, para não ser recalculado a cada sessão
	// (o multiplicador dos atores depende de fMinRadiusTexels3, que pode mudar depois).
	auto Missing = [bIni](const char* apKey) {
		char cValue[4];
		return bIni && !GetPrivateProfileStringA(kObjects, apKey, "", cValue, sizeof(cValue), kIniPath);
	};
	uint32_t uiMigrated = 0;
	for (uint32_t t = 0; t < kObj_Count; t++) {
		// Liga/desliga + última cascata (0.2.4, D57). A máscara da 0.2.3 (u<Tipo>Cascades), se houver, vence a das
		// chaves antigas; ligado = máscara ≠ 0, última = bit mais alto (cascatas de longe só viram "da 0 até lá").
		uint32_t uiMask = ReadUInt(kObjects, kTypeMaskKeys023[t], uiDefMask[t]) & 0xF;
		if (bIni && !Missing(kTypeMaskKeys023[t]))
			WritePrivateProfileStringA(kObjects, kTypeMaskKeys023[t], nullptr, kIniPath);  // apaga a chave da 0.2.3
		uint32_t uiLast = kCascades - 1;
		if (uiMask)
			while (!(uiMask & (1u << uiLast)))
				uiLast--;
		if (Missing(kTypeOnKeys[t])) {
			WriteUInt(kObjects, kTypeOnKeys[t], uiMask ? 1u : 0u);
			uiMigrated++;
		}
		if (Missing(kTypeLastKeys[t])) {
			WriteUInt(kObjects, kTypeLastKeys[t], uiLast);
			uiMigrated++;
		}
		bTypeShadows[t].Initialize(kTypeOnNames[t],
		                           static_cast<uint32_t>(ReadUInt(kObjects, kTypeOnKeys[t], uiMask ? 1u : 0u) != 0));
		uTypeLastCascade[t].Initialize(kTypeLastNames[t], ReadUInt(kObjects, kTypeLastKeys[t], uiLast));
		if (!kTypeScaleNames[t])
			continue;
		if (Missing(kTypeScaleKeys[t])) {
			WriteFloat(kObjects, kTypeScaleKeys[t], fDefScale[t]);
			uiMigrated++;
		}
		fTypeScale[t].Initialize(kTypeScaleNames[t], ReadFloat(kObjects, kTypeScaleKeys[t], fDefScale[t]));
	}
	if (uiMigrated)
		_MESSAGE("INI: %u chaves de [Objects] criadas a partir das antigas ou dos padrões (0.2.4, D56, D57).", uiMigrated);
	uFirstPersonBody.Initialize("iVSFirstPersonBody", ReadUInt(kObjects, "uFirstPersonBody", 7));  // v0.4, D60
	// v0.4, D62. A pose 2 (1ª pessoa presa ao tronco) saiu na 0.5.2 (D68): um INI com 2 passa a 1 e é regravado,
	// para o MCM não mostrar um índice que não existe mais.
	uint32_t uiPose = ReadUInt(kObjects, "uFirstPersonPose", 1);
	if (uiPose > 1) {
		uiPose = 1;
		WriteUInt(kObjects, "uFirstPersonPose", uiPose);
		_MESSAGE("INI: uFirstPersonPose 2 (tronco) passou a 1 (câmera); a pose do tronco saiu na 0.5.2 (D68).");
	}
	uFirstPersonPose.Initialize("iVSFirstPersonPose", uiPose);
	uBackFace.Initialize("iVSBackFace", ReadUInt("Shadows", "uBackFace", 2));
	bQuantizeSun.Initialize("iVSQuantizeSun", static_cast<uint32_t>(ReadUInt("Shadows", "bQuantizeSun", 0) != 0));
	fSunStep.Initialize("fVSSunStep", ReadFloat("Shadows", "fSunStep", 15.0f));
	fSunGlide.Initialize("fVSSunGlide", ReadFloat("Shadows", "fSunGlide", 3.0f));
	fTemporal.Initialize("fVSTemporal", ReadFloat("Shadows", "fTemporal", 0.9f));
	fDepthBias.Initialize("fVSDepthBias", ReadFloat("Bias", "fDepthBias", 0.0002f));
	fNormalOffset.Initialize("fVSNormalOffset", ReadFloat("Bias", "fNormalOffset", 2.5f));
	uSlopeMode.Initialize("iVSSlopeMode", ReadUInt("Bias", "uSlopeMode", 1));
	fSlopeBias.Initialize("fVSSlopeBias", ReadFloat("Bias", "fSlopeBias", 3.0f));
	fSlopeMin.Initialize("fVSSlopeMin", ReadFloat("Bias", "fSlopeMin", 1.0f));

	_MESSAGE("  iVSEnabled=%u iVSPreset=%u iVSDebugMode=%u iVSFrameStats=%u iVSDebugSkip=%u",
	         bEnabled.Bool(), uPreset.UInt(), uDebugMode.UInt(), bFrameStats.Bool(), uDebugSkip.UInt());
	_MESSAGE("  fVSDistance=%.0f fVSCascadeLambda=%.2f fVSNearCascade=%.0f fVSHandoverBlend=%.0f iVSCascadeCenter=%u",
	         fDistance.Float(), fCascadeLambda.Float(), fNearCascade.Float(), fHandoverBlend.Float(), uCascadeCenter.UInt());
	_MESSAGE("  fVSDarkness=%.2f fVSSkyTint=%.2f fVSBlurSharpness=%.0f iVSStaticCache=%u", fDarkness.Float(),
	         fSkyTint.Float(), fBlurSharpness.Float(), bStaticCache.Bool());
	_MESSAGE("  iVSCasterCulling=%u fVSCasterMargin=%.1f", bCasterCulling.Bool(), fCasterMargin.Float());
	_MESSAGE("  iVSSoftShadows=%u fVSPenumbraAngle=%.2f fVSPenumbraMinPx=%.1f fVSPenumbraMaxPx=%.1f", bSoftShadows.Bool(),
	         fPenumbraAngle.Float(), fPenumbraMinPx.Float(), fPenumbraMaxPx.Float());
	_MESSAGE("  iVSBlurDilTaps=%u fVSBlurDilCurve=%.2f iVSBlurGaussTaps=%u fVSBlurDepthTol=%.4f",
	         BlurDilTaps(), BlurDilCurve(), BlurGaussTaps(), BlurDepthTol());
	_MESSAGE("  fVSCascade1End=%.0f fVSCascade2End=%.0f iVSCascadeRes0-3=%u/%u/%u/%u fVSMinRadius0-3=%.1f/%.1f/%.1f/%.1f",
	         fCascade1End.Float(), fCascade2End.Float(), CascadeRes(0), CascadeRes(1), CascadeRes(2), CascadeRes(3),
	         fMinRadius[0].Float(), fMinRadius[1].Float(), fMinRadius[2].Float(), fMinRadius[3].Float());
	_MESSAGE("  iVSInterval1-3=%u/%u/%u fVSCascadeDarkness0-3=%.2f/%.2f/%.2f/%.2f", Interval(1), Interval(2), Interval(3),
	         CascadeDarkness(0), CascadeDarkness(1), CascadeDarkness(2), CascadeDarkness(3));
	char cTypes[kObj_Count * 8] = {};
	for (uint32_t t = 0; t < kObj_Count; t++) {
		char cOne[8];
		if (bTypeShadows[t].Bool())
			sprintf_s(cOne, "%s0-%u", t ? "/" : "", uTypeLastCascade[t].UInt());
		else
			sprintf_s(cOne, "%soff", t ? "/" : "");
		strcat_s(cTypes, cOne);
	}
	_MESSAGE("  cascatas por tipo (estático/dinâmico/NPC/jogador/tronco/folha/terreno/LOD terreno/LOD objetos)=%s",
	         cTypes);
	_MESSAGE("  multiplicador do tamanho mínimo (estático/dinâmico/NPC/jogador/tronco/folha/LOD objetos)="
	         "%.2f/%.2f/%.2f/%.2f/%.2f/%.2f/%.2f", fTypeScale[kObj_Static].Float(), fTypeScale[kObj_Dynamic].Float(),
	         fTypeScale[kObj_Npc].Float(), fTypeScale[kObj_Player].Float(), fTypeScale[kObj_Trunk].Float(),
	         fTypeScale[kObj_Leaf].Float(), fTypeScale[kObj_LodObject].Float());
	_MESSAGE("  iVSFirstPersonBody=%u (1 cabeça, 2 braços, 4 arma) iVSFirstPersonPose=%u (0 3ª pessoa, 1 câmera)",
	         FirstPersonBody(), FirstPersonPose());
	_MESSAGE("  iVSQuantizeSun=%u fVSSunStep=%.1f fVSSunGlide=%.1f fVSTemporal=%.2f iVSBackFace=%u", bQuantizeSun.Bool(),
	         fSunStep.Float(), fSunGlide.Float(), fTemporal.Float(), uBackFace.UInt());
	_MESSAGE("  fVSDepthBias=%.5f fVSNormalOffset=%.2f iVSSlopeMode=%u fVSSlopeBias=%.2f fVSSlopeMin=%.2f",
	         fDepthBias.Float(), fNormalOffset.Float(), uSlopeMode.UInt(), fSlopeBias.Float(), fSlopeMin.Float());

	// Preset gravado cujos valores não batem com os desta versão (a 0.1.6 mudou o intervalo de longe do Médio e
	// do Alto): reaplica no primeiro frame, em vez de cair em personalizado. Com um preset 1-4 gravado, as opções
	// dele só mudam pelo próprio preset; editar o INI à mão com o preset ligado já o trocaria para personalizado.
	if (bPreset && !MatchesPreset(kPresets[uiSaved])) {
		uiLastPreset = kPreset_Custom;
		_MESSAGE("Preset %u (%s): valores do INI diferentes dos desta versão; reaplicado no primeiro frame.", uiSaved,
		         kPresetNames[uiSaved]);
	}
}

} // namespace Settings
