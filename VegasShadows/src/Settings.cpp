#include "Settings.hpp"

namespace Settings {

CustomGameSetting bEnabled;
CustomGameSetting uPreset;
CustomGameSetting uDebugMode;
CustomGameSetting uDump;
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
CustomGameSetting fActorMinRadiusTexels;
CustomGameSetting bStaticCache;
CustomGameSetting fSkyTint;
CustomGameSetting fBlurSharpness;
CustomGameSetting uTerrainCascades;
CustomGameSetting uLodTerrain;
CustomGameSetting uLodObjects;
CustomGameSetting uActorShadows;
CustomGameSetting uTreeShadows;
CustomGameSetting uBackFace;
CustomGameSetting bQuantizeSun;
CustomGameSetting fSunStep;
CustomGameSetting fTemporal;
CustomGameSetting fNearCascade;
CustomGameSetting uCascadeCenter;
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

// Valores de cada preset. As chaves do INI são as mesmas que o Load() lê. O High repete os padrões.
// Por cascata desde a 0.2.2 (D55), com os mesmos valores de antes (resolução igual nas 4, cascatas 2 e 3 iguais).
struct PresetValues {
	uint32_t uiCascadeRes[kCascades];
	float    fDistance;
	uint32_t uiLodObjects;
	uint32_t uiLodTerrain;
	float    fMinRadius[kCascades];  // D40
	uint32_t uiTreeShadows;
	uint32_t uiInterval[kCascades];  // [0] sem uso; D39, D41
	float    fActorMinRadius;        // peças de ator, cascatas 1-3 (D45)
};
constexpr const char*  kPresetNames[kPreset_Count] = { "personalizado", "Low", "Medium", "High", "Ultra" };
constexpr PresetValues kPresets[kPreset_Count] = {
	{},  // personalizado: não usado
	{ { 1024, 1024, 1024, 1024 },  6000.0f, 0, 2, { 4.0f, 8.0f, 60.0f, 60.0f }, 1, { 1, 2, 4, 4 }, 6.0f },  // Low
	{ { 2048, 2048, 2048, 2048 },  8000.0f, 2, 4, { 3.0f, 6.0f, 45.0f, 45.0f }, 3, { 1, 2, 4, 4 }, 4.0f },  // Medium
	{ { 2048, 2048, 2048, 2048 }, 10000.0f, 4, 4, { 2.0f, 4.0f, 30.0f, 30.0f }, 3, { 1, 2, 4, 4 }, 3.0f },  // High
	{ { 4096, 4096, 4096, 4096 }, 14000.0f, 4, 4, { 1.5f, 3.0f, 20.0f, 20.0f }, 3, { 1, 1, 2, 2 }, 2.0f },  // Ultra
};

uint32_t uiLastPreset     = 0;
bool     bLoggedBadPreset = false;

// As opções que o preset controla ainda batem com os valores dele? (os valores vêm de constantes ou do INI
// escrito com %g, então a comparação exata basta)
bool MatchesPreset(const PresetValues& k) {
	bool bMatch = fDistance.Float() == k.fDistance && uLodObjects.UInt() == k.uiLodObjects &&
	              uLodTerrain.UInt() == k.uiLodTerrain && uTreeShadows.UInt() == k.uiTreeShadows &&
	              fActorMinRadiusTexels.Float() == k.fActorMinRadius;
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
	fDistance.uValue.f        = k.fDistance;
	uLodObjects.uValue.u      = k.uiLodObjects;
	uLodTerrain.uValue.u      = k.uiLodTerrain;
	uTreeShadows.uValue.u     = k.uiTreeShadows;
	fActorMinRadiusTexels.uValue.f = k.fActorMinRadius;
	WriteFloat("Shadows", "fDistance", k.fDistance);
	WriteUInt("Shadows", "uLodObjectCascades", k.uiLodObjects);
	WriteUInt("Shadows", "uLodTerrainCascades", k.uiLodTerrain);
	WriteUInt("Shadows", "uTreeShadows", k.uiTreeShadows);
	WriteFloat("Shadows", "fActorMinRadiusTexels", k.fActorMinRadius);
	for (uint32_t i = 0; i < kCascades; i++) {
		fMinRadius[i].uValue.f = k.fMinRadius[i];
		WriteFloat("Shadows", kMinRadiusKeys[i], k.fMinRadius[i]);
		if (i > 0) {
			uInterval[i].uValue.u = k.uiInterval[i];
			WriteUInt("Shadows", kIntervalKeys[i], k.uiInterval[i]);
		}
	}

	_MESSAGE("Preset %u (%s) aplicado e gravado no INI: iVSCascadeRes0-3=%u/%u/%u/%u fVSDistance=%.0f iVSLodObjects=%u"
	         " iVSLodTerrain=%u fVSMinRadius0-3=%.1f/%.1f/%.1f/%.1f iVSTreeShadows=%u iVSInterval1-3=%u/%u/%u"
	         " fVSActorMinRadiusTexels=%.1f",
	         uiPreset, kPresetNames[uiPreset], k.uiCascadeRes[0], k.uiCascadeRes[1], k.uiCascadeRes[2], k.uiCascadeRes[3],
	         k.fDistance, k.uiLodObjects, k.uiLodTerrain, k.fMinRadius[0], k.fMinRadius[1], k.fMinRadius[2], k.fMinRadius[3],
	         k.uiTreeShadows, k.uiInterval[1], k.uiInterval[2], k.uiInterval[3], k.fActorMinRadius);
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
	uDebugSkip.Initialize("iVSDebugSkip", ReadUInt("Debug", "uDebugSkip", 0));
	bFrameStats.Initialize("iVSFrameStats", static_cast<uint32_t>(ReadUInt("Debug", "bFrameStats", 1) != 0));

	fDistance.Initialize("fVSDistance", ReadFloat("Shadows", "fDistance", 10000.0f));
	fCascadeLambda.Initialize("fVSCascadeLambda", ReadFloat("Shadows", "fCascadeLambda", 0.5f));
	fHandoverBlend.Initialize("fVSHandoverBlend", ReadFloat("Shadows", "fHandoverBlend", 70.0f));
	fNearCascade.Initialize("fVSNearCascade", ReadFloat("Shadows", "fNearCascade", 1000.0f));
	// Cascatas 1-3 centradas na câmera (0.1.10, v0.2 passo 3): fora dos presets; o padrão final sai do teste A/B.
	uCascadeCenter.Initialize("iVSCascadeCenter", ReadUInt("Shadows", "uCascadeCenter", 1));
	fDarkness.Initialize("fVSDarkness", ReadFloat("Shadows", "fDarkness", 0.6f));
	// Opções por cascata (0.2.2, D55). Num INI antigo sem as chaves novas, o padrão é o do preset gravado, para ele
	// continuar valendo (senão o primeiro frame o trocaria para personalizado); no personalizado, a chave antiga:
	// uCascadeResolution (as 4), fMinRadiusTexels/fMidMinRadiusTexels/fFarMinRadiusTexels (0, 1, 2 e 3; sem elas, a
	// 1 igual à 0 e as de longe 10×, como até a 0.1.4, D40), uMidCascadeInterval (1; sem ela, todo frame, D41) e
	// uFarCascadeInterval (2 e 3; sem ela, 2, D39). As chaves antigas continuam lidas só aqui.
	const uint32_t uiSaved  = uPreset.UInt();
	const bool     bPreset  = uiSaved > kPreset_Custom && uiSaved < kPreset_Count;
	const PresetValues& kDef = kPresets[bPreset ? uiSaved : kPreset_High];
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
	// Peças de ator (0.1.9, D45): no personalizado, 0, como antes (peças sem teste).
	fActorMinRadiusTexels.Initialize("fVSActorMinRadiusTexels",
	                                 ReadFloat("Shadows", "fActorMinRadiusTexels", bPreset ? kDef.fActorMinRadius : 0.0f));
	// Cache da camada estática (0.1.13, v0.2 passo 5): fora dos presets, desligado por padrão (37º teste, D50).
	bStaticCache.Initialize("iVSStaticCache", static_cast<uint32_t>(ReadUInt("Shadows", "bStaticCache", 0) != 0));
	fSkyTint.Initialize("fVSSkyTint", ReadFloat("Shadows", "fSkyTint", 0.5f));
	fBlurSharpness.Initialize("fVSBlurSharpness", ReadFloat("Shadows", "fBlurSharpness", 40.0f));
	uTerrainCascades.Initialize("iVSTerrainCascades", ReadUInt("Shadows", "uTerrainCascades", 4));
	uLodTerrain.Initialize("iVSLodTerrain", ReadUInt("Shadows", "uLodTerrainCascades", 4));
	uLodObjects.Initialize("iVSLodObjects", ReadUInt("Shadows", "uLodObjectCascades", 4));
	uActorShadows.Initialize("iVSActorShadows", ReadUInt("Shadows", "uActorShadows", 3));
	uTreeShadows.Initialize("iVSTreeShadows", ReadUInt("Shadows", "uTreeShadows", 3));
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
	_MESSAGE("  fVSDarkness=%.2f fVSSkyTint=%.2f fVSBlurSharpness=%.0f fVSActorMinRadiusTexels=%.1f iVSStaticCache=%u",
	         fDarkness.Float(), fSkyTint.Float(), fBlurSharpness.Float(), fActorMinRadiusTexels.Float(), bStaticCache.Bool());
	_MESSAGE("  fVSCascade1End=%.0f fVSCascade2End=%.0f iVSCascadeRes0-3=%u/%u/%u/%u fVSMinRadius0-3=%.1f/%.1f/%.1f/%.1f",
	         fCascade1End.Float(), fCascade2End.Float(), CascadeRes(0), CascadeRes(1), CascadeRes(2), CascadeRes(3),
	         fMinRadius[0].Float(), fMinRadius[1].Float(), fMinRadius[2].Float(), fMinRadius[3].Float());
	_MESSAGE("  iVSInterval1-3=%u/%u/%u fVSCascadeDarkness0-3=%.2f/%.2f/%.2f/%.2f", Interval(1), Interval(2), Interval(3),
	         CascadeDarkness(0), CascadeDarkness(1), CascadeDarkness(2), CascadeDarkness(3));
	_MESSAGE("  iVSTerrainCascades=%u iVSLodTerrain=%u iVSLodObjects=%u iVSActorShadows=%u iVSTreeShadows=%u",
	         uTerrainCascades.UInt(), uLodTerrain.UInt(), uLodObjects.UInt(), uActorShadows.UInt(), uTreeShadows.UInt());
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
