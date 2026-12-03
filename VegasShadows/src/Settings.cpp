#include "Settings.hpp"

namespace Settings {

CustomGameSetting bEnabled;
CustomGameSetting uDebugMode;
CustomGameSetting uApplyMode;
CustomGameSetting bFrameStats;
CustomGameSetting fNearDistance;
CustomGameSetting fDarkness;
CustomGameSetting fMinRadiusTexels;
CustomGameSetting fSkyTint;
CustomGameSetting fBlurSharpness;
CustomGameSetting uCascadeRes;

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

// Fase 1/2: opções de teste e da sombra. O INI completo (simpleini) e o MCM entram na Fase 5.
void Load() {
	const bool bIni = GetFileAttributesA(kIniPath) != INVALID_FILE_ATTRIBUTES;
	_MESSAGE("Configuração: %s", bIni ? kIniPath : "INI não encontrado, usando os padrões");

	bEnabled.Initialize("iVSEnabled", static_cast<uint32_t>(ReadUInt("General", "bEnabled", 1) != 0));
	uDebugMode.Initialize("iVSDebugMode", ReadUInt("Debug", "uDebugMode", kDebug_Off));
	uApplyMode.Initialize("iVSApplyMode", ReadUInt("Debug", "uApplyMode", kApply_Blend));
	bFrameStats.Initialize("iVSFrameStats", static_cast<uint32_t>(ReadUInt("Debug", "bFrameStats", 1) != 0));

	fNearDistance.Initialize("fVSNearDistance", ReadFloat("Shadows", "fNearDistance", 3000.0f));
	fDarkness.Initialize("fVSDarkness", ReadFloat("Shadows", "fDarkness", 0.6f));
	fMinRadiusTexels.Initialize("fVSMinRadiusTexels", ReadFloat("Shadows", "fMinRadiusTexels", 2.0f));
	fSkyTint.Initialize("fVSSkyTint", ReadFloat("Shadows", "fSkyTint", 0.5f));
	fBlurSharpness.Initialize("fVSBlurSharpness", ReadFloat("Shadows", "fBlurSharpness", 40.0f));
	uCascadeRes.Initialize("iVSCascadeRes", ReadUInt("Shadows", "uCascadeResolution", 2048));

	_MESSAGE("  iVSEnabled=%u iVSDebugMode=%u iVSApplyMode=%u iVSFrameStats=%u",
	         bEnabled.Bool(), uDebugMode.UInt(), uApplyMode.UInt(), bFrameStats.Bool());
	_MESSAGE("  fVSNearDistance=%.0f fVSDarkness=%.2f fVSMinRadiusTexels=%.1f fVSSkyTint=%.2f fVSBlurSharpness=%.0f iVSCascadeRes=%u",
	         fNearDistance.Float(), fDarkness.Float(), fMinRadiusTexels.Float(), fSkyTint.Float(),
	         fBlurSharpness.Float(), CascadeRes());
}

} // namespace Settings
