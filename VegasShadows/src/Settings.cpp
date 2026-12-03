#include "Settings.hpp"

namespace Settings {

CustomGameSetting bEnabled;
CustomGameSetting uDebugMode;
CustomGameSetting uDump;
CustomGameSetting bFrameStats;
CustomGameSetting uDebugSkip;
CustomGameSetting fDistance;
CustomGameSetting fCascadeLambda;
CustomGameSetting fHandoverBlend;
CustomGameSetting fDarkness;
CustomGameSetting fMinRadiusTexels;
CustomGameSetting fSkyTint;
CustomGameSetting fBlurSharpness;
CustomGameSetting uCascadeRes;
CustomGameSetting uTerrainCascades;
CustomGameSetting uLodTerrain;
CustomGameSetting uLodClip;
CustomGameSetting uActorShadows;
CustomGameSetting uTreeShadows;
CustomGameSetting bQuantizeSun;
CustomGameSetting fSunStep;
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
} // namespace

// Opções de teste e da sombra. O INI completo (simpleini) e o MCM entram na Fase 5.
void Load() {
	const bool bIni = GetFileAttributesA(kIniPath) != INVALID_FILE_ATTRIBUTES;
	_MESSAGE("Configuração: %s", bIni ? kIniPath : "INI não encontrado, usando os padrões");

	bEnabled.Initialize("iVSEnabled", static_cast<uint32_t>(ReadUInt("General", "bEnabled", 1) != 0));
	uDebugMode.Initialize("iVSDebugMode", ReadUInt("Debug", "uDebugMode", kDebug_Off));
	uDump.Initialize("iVSDump", 0u);
	uDebugSkip.Initialize("iVSDebugSkip", ReadUInt("Debug", "uDebugSkip", 0));
	bFrameStats.Initialize("iVSFrameStats", static_cast<uint32_t>(ReadUInt("Debug", "bFrameStats", 1) != 0));

	fDistance.Initialize("fVSDistance", ReadFloat("Shadows", "fDistance", 10000.0f));
	fCascadeLambda.Initialize("fVSCascadeLambda", ReadFloat("Shadows", "fCascadeLambda", 0.5f));
	fHandoverBlend.Initialize("fVSHandoverBlend", ReadFloat("Shadows", "fHandoverBlend", 70.0f));
	fDarkness.Initialize("fVSDarkness", ReadFloat("Shadows", "fDarkness", 0.6f));
	fMinRadiusTexels.Initialize("fVSMinRadiusTexels", ReadFloat("Shadows", "fMinRadiusTexels", 2.0f));
	fSkyTint.Initialize("fVSSkyTint", ReadFloat("Shadows", "fSkyTint", 0.5f));
	fBlurSharpness.Initialize("fVSBlurSharpness", ReadFloat("Shadows", "fBlurSharpness", 40.0f));
	uCascadeRes.Initialize("iVSCascadeRes", ReadUInt("Shadows", "uCascadeResolution", 2048));
	uTerrainCascades.Initialize("iVSTerrainCascades", ReadUInt("Shadows", "uTerrainCascades", 4));
	uLodTerrain.Initialize("iVSLodTerrain", ReadUInt("Shadows", "uLodTerrainCascades", 4));
	uLodClip.Initialize("iVSLodClip", static_cast<uint32_t>(ReadUInt("Shadows", "bLodClipLoaded", 1) != 0));
	uActorShadows.Initialize("iVSActorShadows", ReadUInt("Shadows", "uActorShadows", 3));
	uTreeShadows.Initialize("iVSTreeShadows", ReadUInt("Shadows", "uTreeShadows", 3));
	bQuantizeSun.Initialize("iVSQuantizeSun", static_cast<uint32_t>(ReadUInt("Shadows", "bQuantizeSun", 1) != 0));
	fSunStep.Initialize("fVSSunStep", ReadFloat("Shadows", "fSunStep", 15.0f));
	fSunGlide.Initialize("fVSSunGlide", ReadFloat("Shadows", "fSunGlide", 3.0f));
	fDepthBias.Initialize("fVSDepthBias", ReadFloat("Shadows", "fDepthBias", 0.0002f));
	fNormalOffset.Initialize("fVSNormalOffset", ReadFloat("Shadows", "fNormalOffset", 2.5f));
	uSlopeMode.Initialize("iVSSlopeMode", ReadUInt("Shadows", "uSlopeMode", 1));
	fSlopeBias.Initialize("fVSSlopeBias", ReadFloat("Shadows", "fSlopeBias", 3.0f));
	fSlopeMin.Initialize("fVSSlopeMin", ReadFloat("Shadows", "fSlopeMin", 1.0f));

	_MESSAGE("  iVSEnabled=%u iVSDebugMode=%u iVSFrameStats=%u iVSDebugSkip=%u",
	         bEnabled.Bool(), uDebugMode.UInt(), bFrameStats.Bool(), uDebugSkip.UInt());
	_MESSAGE("  fVSDistance=%.0f fVSCascadeLambda=%.2f fVSHandoverBlend=%.0f", fDistance.Float(), fCascadeLambda.Float(),
	         fHandoverBlend.Float());
	_MESSAGE("  fVSDarkness=%.2f fVSMinRadiusTexels=%.1f fVSSkyTint=%.2f fVSBlurSharpness=%.0f iVSCascadeRes=%u",
	         fDarkness.Float(), fMinRadiusTexels.Float(), fSkyTint.Float(),
	         fBlurSharpness.Float(), CascadeRes());
	_MESSAGE("  iVSTerrainCascades=%u iVSLodTerrain=%u iVSLodClip=%u iVSActorShadows=%u iVSTreeShadows=%u",
	         uTerrainCascades.UInt(), uLodTerrain.UInt(), uLodClip.UInt(), uActorShadows.UInt(), uTreeShadows.UInt());
	_MESSAGE("  iVSQuantizeSun=%u fVSSunStep=%.1f fVSSunGlide=%.1f", bQuantizeSun.Bool(), fSunStep.Float(), fSunGlide.Float());
	_MESSAGE("  fVSDepthBias=%.5f fVSNormalOffset=%.2f iVSSlopeMode=%u fVSSlopeBias=%.2f fVSSlopeMin=%.2f",
	         fDepthBias.Float(), fNormalOffset.Float(), uSlopeMode.UInt(), fSlopeBias.Float(), fSlopeMin.Float());
}

} // namespace Settings
