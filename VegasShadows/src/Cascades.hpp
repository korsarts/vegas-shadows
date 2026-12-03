#pragma once
// 4 cascatas: splits log/uniforme, por fatia a esfera envolvente e as matrizes da luz com texel snap.
// Porte de VS effects/ShadowsExteriors/ShadowsExterior.cpp:1881-1942 (splits) e :1973-2120 (matrizes).

class NiCamera;
struct ShadowFrame;

namespace Cascades {

// Usa arFrame.kSunDir; preenche kCamPos, kCascades, fFovFactor e uiCascadeRes.
// afFovDeg: FOV atual da câmera do mundo (SceneGraph); o raio cresce na mira para não trocar de
// resolução ao fazer zoom. afDistance: alcance a partir do near; afLambda: 0 = uniforme, 1 = log.
bool Compute(NiCamera* apCamera, float afFovDeg, float afDistance, float afLambda, uint32_t auiResolution,
             ShadowFrame& arFrame);

} // namespace Cascades
