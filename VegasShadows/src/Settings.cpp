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
CustomGameSetting fMinRadiusTexels;
CustomGameSetting fMidMinRadiusTexels;
CustomGameSetting fFarMinRadiusTexels;
CustomGameSetting fActorMinRadiusTexels;
CustomGameSetting uFarCascadeInterval;
CustomGameSetting uMidCascadeInterval;
CustomGameSetting bStaticCache;
CustomGameSetting fSkyTint;
CustomGameSetting fBlurSharpness;
CustomGameSetting uCascadeRes;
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

// Valores de cada preset. As chaves do INI são as mesmas que o Load() lê. O High repete os padrões.
struct PresetValues {
	uint32_t uiCascadeRes;
	float    fDistance;
	uint32_t uiLodObjects;
	uint32_t uiLodTerrain;
	float    fMinRadiusTexels;
	uint32_t uiTreeShadows;
	float    fMidMinRadius;   // cascata 1 (D40)
	float    fFarMinRadius;   // cascatas 2 e 3 (D40)
	uint32_t uiFarInterval;   // D39
	uint32_t uiMidInterval;   // D41
	float    fActorMinRadius; // peças de ator, cascatas 1-3 (D45)
};
constexpr const char*  kPresetNames[kPreset_Count] = { "personalizado", "Low", "Medium", "High", "Ultra" };
constexpr PresetValues kPresets[kPreset_Count] = {
	{},                                 // personalizado: não usado
	{ 1024,  6000.0f, 0, 2, 4.0f, 1, 8.0f, 60.0f, 4, 2, 6.0f },  // Low
	{ 2048,  8000.0f, 2, 4, 3.0f, 3, 6.0f, 45.0f, 4, 2, 4.0f },  // Medium
	{ 2048, 10000.0f, 4, 4, 2.0f, 3, 4.0f, 30.0f, 4, 2, 3.0f },  // High
	{ 4096, 14000.0f, 4, 4, 1.5f, 3, 3.0f, 20.0f, 2, 1, 2.0f },  // Ultra
};

uint32_t uiLastPreset     = 0;
bool     bLoggedBadPreset = false;

// As opções que o preset controla ainda batem com os valores dele? (os valores vêm de constantes ou do INI
// escrito com %g, então a comparação exata basta)
bool MatchesPreset(const PresetValues& k) {
	return CascadeRes() == k.uiCascadeRes && fDistance.Float() == k.fDistance && uLodObjects.UInt() == k.uiLodObjects &&
	       uLodTerrain.UInt() == k.uiLodTerrain && fMinRadiusTexels.Float() == k.fMinRadiusTexels &&
	       uTreeShadows.UInt() == k.uiTreeShadows && fMidMinRadiusTexels.Float() == k.fMidMinRadius &&
	       fFarMinRadiusTexels.Float() == k.fFarMinRadius && uFarCascadeInterval.UInt() == k.uiFarInterval &&
	       uMidCascadeInterval.UInt() == k.uiMidInterval && fActorMinRadiusTexels.Float() == k.fActorMinRadius;
}
} // namespace

void WriteCascadeRes(uint32_t auiRes) {
	uCascadeRes.uValue.u = auiRes;
	WriteUInt("Shadows", "uCascadeResolution", auiRes);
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
	uCascadeRes.uValue.u      = k.uiCascadeRes;
	fDistance.uValue.f        = k.fDistance;
	uLodObjects.uValue.u      = k.uiLodObjects;
	uLodTerrain.uValue.u      = k.uiLodTerrain;
	fMinRadiusTexels.uValue.f = k.fMinRadiusTexels;
	uTreeShadows.uValue.u     = k.uiTreeShadows;
	fMidMinRadiusTexels.uValue.f = k.fMidMinRadius;
	fFarMinRadiusTexels.uValue.f = k.fFarMinRadius;
	uFarCascadeInterval.uValue.u = k.uiFarInterval;
	uMidCascadeInterval.uValue.u = k.uiMidInterval;
	fActorMinRadiusTexels.uValue.f = k.fActorMinRadius;

	WriteUInt("Shadows", "uCascadeResolution", k.uiCascadeRes);
	WriteFloat("Shadows", "fDistance", k.fDistance);
	WriteUInt("Shadows", "uLodObjectCascades", k.uiLodObjects);
	WriteUInt("Shadows", "uLodTerrainCascades", k.uiLodTerrain);
	WriteFloat("Shadows", "fMinRadiusTexels", k.fMinRadiusTexels);
	WriteUInt("Shadows", "uTreeShadows", k.uiTreeShadows);
	WriteFloat("Shadows", "fMidMinRadiusTexels", k.fMidMinRadius);
	WriteFloat("Shadows", "fFarMinRadiusTexels", k.fFarMinRadius);
	WriteUInt("Shadows", "uFarCascadeInterval", k.uiFarInterval);
	WriteUInt("Shadows", "uMidCascadeInterval", k.uiMidInterval);
	WriteFloat("Shadows", "fActorMinRadiusTexels", k.fActorMinRadius);

	_MESSAGE("Preset %u (%s) aplicado e gravado no INI: iVSCascadeRes=%u fVSDistance=%.0f iVSLodObjects=%u"
	         " iVSLodTerrain=%u fVSMinRadiusTexels=%.1f/%.1f/%.1f iVSTreeShadows=%u iVSFarCascadeInterval=%u iVSMidCascadeInterval=%u fVSActorMinRadiusTexels=%.1f",
	         uiPreset, kPresetNames[uiPreset], k.uiCascadeRes, k.fDistance, k.uiLodObjects, k.uiLodTerrain,
	         k.fMinRadiusTexels, k.fMidMinRadius, k.fFarMinRadius, k.uiTreeShadows, k.uiFarInterval, k.uiMidInterval, k.fActorMinRadius);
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
	fMinRadiusTexels.Initialize("fVSMinRadiusTexels", ReadFloat("Shadows", "fMinRadiusTexels", 2.0f));
	// Opções da 0.1.5 (D39, D40): num INI antigo sem elas, o padrão é o do preset gravado, para ele continuar
	// valendo (senão o primeiro frame o trocaria para personalizado).
	// No personalizado, o tamanho mínimo segue o de antes: a cascata 1 igual à 0 e as de longe 10×.
	const uint32_t uiSaved  = uPreset.UInt();
	const bool     bPreset  = uiSaved > kPreset_Custom && uiSaved < kPreset_Count;
	const PresetValues& kDef = kPresets[bPreset ? uiSaved : kPreset_High];
	const float    fMidDef  = bPreset ? kDef.fMidMinRadius : fMinRadiusTexels.Float();
	const float    fFarDef  = bPreset ? kDef.fFarMinRadius : 10.0f * fMinRadiusTexels.Float();
	fMidMinRadiusTexels.Initialize("fVSMidMinRadiusTexels", ReadFloat("Shadows", "fMidMinRadiusTexels", fMidDef));
	fFarMinRadiusTexels.Initialize("fVSFarMinRadiusTexels", ReadFloat("Shadows", "fFarMinRadiusTexels", fFarDef));
	// Intervalo de longe: no personalizado sem a chave, 2 (o padrão da 0.1.5).
	uFarCascadeInterval.Initialize("iVSFarCascadeInterval",
	                               ReadUInt("Shadows", "uFarCascadeInterval", bPreset ? kDef.uiFarInterval : 2));
	// Cascata 1 (0.1.6, D41): no personalizado, todo frame, como antes.
	uMidCascadeInterval.Initialize("iVSMidCascadeInterval",
	                               ReadUInt("Shadows", "uMidCascadeInterval", bPreset ? kDef.uiMidInterval : 1));
	// Peças de ator (0.1.9, D45): no personalizado, 0, como antes (peças sem teste).
	fActorMinRadiusTexels.Initialize("fVSActorMinRadiusTexels",
	                                 ReadFloat("Shadows", "fActorMinRadiusTexels", bPreset ? kDef.fActorMinRadius : 0.0f));
	// Cache da camada estática (0.1.13, v0.2 passo 5): fora dos presets; MCM e padrão final na release (passo 8).
	bStaticCache.Initialize("iVSStaticCache", static_cast<uint32_t>(ReadUInt("Shadows", "bStaticCache", 1) != 0));
	fSkyTint.Initialize("fVSSkyTint", ReadFloat("Shadows", "fSkyTint", 0.5f));
	fBlurSharpness.Initialize("fVSBlurSharpness", ReadFloat("Shadows", "fBlurSharpness", 40.0f));
	uCascadeRes.Initialize("iVSCascadeRes", ReadUInt("Shadows", "uCascadeResolution", 2048));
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
	_MESSAGE("  fVSDarkness=%.2f fVSMinRadiusTexels=%.1f fVSSkyTint=%.2f fVSBlurSharpness=%.0f iVSCascadeRes=%u",
	         fDarkness.Float(), fMinRadiusTexels.Float(), fSkyTint.Float(),
	         fBlurSharpness.Float(), CascadeRes());
	_MESSAGE("  fVSMidMinRadiusTexels=%.1f fVSFarMinRadiusTexels=%.1f fVSActorMinRadiusTexels=%.1f iVSFarCascadeInterval=%u"
	         " iVSMidCascadeInterval=%u iVSStaticCache=%u", fMidMinRadiusTexels.Float(), fFarMinRadiusTexels.Float(),
	         fActorMinRadiusTexels.Float(), FarCascadeInterval(), MidCascadeInterval(), bStaticCache.Bool());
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
