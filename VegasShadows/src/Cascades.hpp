#pragma once
// Cascata Near: fatia do frustum da câmera do mundo -> esfera envolvente -> matrizes da luz com
// texel snap. Porte de VS effects/ShadowsExteriors/ShadowsExterior.cpp:1881-1941 e :1973-2120.
// Fase 2: só a cascata 0; sem quantização/glide do sol nem ajuste de FOV na mira.

class NiCamera;
struct ShadowFrame;

namespace Cascades {

// Usa arFrame.kSunDir; preenche kCamPos, kLightView, kViewProj, fCenter, fRadius, fTexelWorld.
// afDistance: profundidade da fatia a partir do near (unidades do jogo).
bool ComputeNear(NiCamera* apCamera, float afDistance, uint32_t auiResolution, ShadowFrame& arFrame);

} // namespace Cascades
