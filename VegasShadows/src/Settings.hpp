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
	kDebug_Atlas      = 4,  // atlas: quadrante Near à esquerda da tela
	kDebug_RawMask    = 5,  // máscara antes do blur
	kDebug_Mask       = 6,  // máscara depois do blur
	kDebug_Cascade    = 7,  // máscara com a área coberta pela cascata escurecida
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

// Sombra (Fase 2). Ajustáveis ao vivo, exceto a resolução, lida só na carga.
extern CustomGameSetting fNearDistance;    // fVSNearDistance: alcance da cascata Near (unidades do jogo)
extern CustomGameSetting fDarkness;        // fVSDarkness: 0 = sem sombra, 1 = preto
extern CustomGameSetting fMinRadiusTexels; // fVSMinRadiusTexels: caster menor que isso (em texels) é ignorado
extern CustomGameSetting fSkyTint;         // fVSSkyTint: quanto a sombra puxa para a cor do céu
extern CustomGameSetting fBlurSharpness;   // fVSBlurSharpness: peso da diferença de profundidade no blur
extern CustomGameSetting uCascadeRes;      // iVSCascadeRes: lado de cada cascata no atlas

void Load();

inline uint32_t DebugMode() { uint32_t u = uDebugMode.UInt(); return u < kDebug_Count ? u : kDebug_Off; }
inline uint32_t CascadeRes() { uint32_t u = uCascadeRes.UInt(); return u < 512 ? 512 : (u > 4096 ? 4096 : u); }
inline uint32_t ApplyMode() { uint32_t u = uApplyMode.UInt(); return u < kApply_Count ? u : kApply_Blend; }

} // namespace Settings
