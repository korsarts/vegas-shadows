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
	kDebug_Count
};

enum ApplyMode : uint32_t {
	kApply_Blend = 0,  // blend multiplicativo, sem ler a cena
	kApply_Copy  = 1,  // plano B: cópia da cena (StretchRect) lida pelo pass de aplicação
	kApply_Count
};

extern CustomGameSetting bEnabled;    // iVSEnabled
extern CustomGameSetting uDebugMode;  // iVSDebugMode
extern CustomGameSetting uApplyMode;  // iVSApplyMode
extern CustomGameSetting bFrameStats; // iVSFrameStats

void Load();

inline uint32_t DebugMode() { uint32_t u = uDebugMode.UInt(); return u < kDebug_Count ? u : kDebug_Off; }
inline uint32_t ApplyMode() { uint32_t u = uApplyMode.UInt(); return u < kApply_Count ? u : kApply_Blend; }

} // namespace Settings
