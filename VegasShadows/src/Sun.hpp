#pragma once
// Direção e força do sol (Fase 2: sem a lua; sem quantização nem glide).

struct ShadowFrame;

namespace SunLight {

// Valida o ponteiro do TES contra o Sky (uma vez) e preenche os campos do sol em arFrame.
// Retorna false se o mundo não estiver pronto (TES/Sky nulos ou inválidos).
bool Update(ShadowFrame& arFrame);

// true depois que TES::Get()->pSky == Sky::Get() foi confirmado.
bool IsWorldValid();

} // namespace SunLight
