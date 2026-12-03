#include "Settings.hpp"

namespace Settings {

CustomGameSetting bEnabled;
CustomGameSetting uDebugMode;
CustomGameSetting uApplyMode;
CustomGameSetting bFrameStats;

namespace {
constexpr const char* kIniPath = ".\\Data\\NVSE\\Plugins\\VegasShadows.ini";

uint32_t ReadUInt(const char* apSection, const char* apKey, uint32_t auiDefault) {
	return GetPrivateProfileIntA(apSection, apKey, static_cast<INT>(auiDefault), kIniPath);
}
} // namespace

// Fase 1: só as opções de teste. O INI completo (simpleini) e o MCM entram na Fase 5.
void Load() {
	const bool bIni = GetFileAttributesA(kIniPath) != INVALID_FILE_ATTRIBUTES;
	_MESSAGE("Configuração: %s", bIni ? kIniPath : "INI não encontrado, usando os padrões");

	bEnabled.Initialize("iVSEnabled", static_cast<uint32_t>(ReadUInt("General", "bEnabled", 1) != 0));
	uDebugMode.Initialize("iVSDebugMode", ReadUInt("Debug", "uDebugMode", kDebug_Off));
	uApplyMode.Initialize("iVSApplyMode", ReadUInt("Debug", "uApplyMode", kApply_Blend));
	bFrameStats.Initialize("iVSFrameStats", static_cast<uint32_t>(ReadUInt("Debug", "bFrameStats", 1) != 0));

	_MESSAGE("  iVSEnabled=%u iVSDebugMode=%u iVSApplyMode=%u iVSFrameStats=%u",
	         bEnabled.Bool(), uDebugMode.UInt(), uApplyMode.UInt(), bFrameStats.Bool());
}

} // namespace Settings
