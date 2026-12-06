#pragma once
// 4 cascatas: splits log/uniforme (cascata 0 com alcance fixo, D36), por fatia a esfera mínima e as
// matrizes da luz com texel snap.
// Porte de VS effects/ShadowsExteriors/ShadowsExterior.cpp:1881-1942 (splits) e :1973-2120 (matrizes).

class NiCamera;
struct ShadowFrame;

namespace Cascades {

// Usa arFrame.kSunDir; preenche kCamPos, kCascades, fFovFactor e uiCascadeRes.
// afFovDeg: FOV atual da câmera do mundo (SceneGraph); o raio cresce na mira para não trocar de
// resolução ao fazer zoom. afDistance: alcance a partir do near; afLambda: 0 = uniforme, 1 = log.
// afNearCascade: fim da cascata 0 (unidades); 0 = só pelo λ, com o fim crescendo com a distância.
// abCenterOnCamera: esferas das cascatas 1-3 centradas na câmera (v0.2, passo 3), que não mudam no giro;
// a cascata 0 fica sempre com a esfera mínima à frente (D36).
bool Compute(NiCamera* apCamera, float afFovDeg, float afDistance, float afLambda, float afNearCascade,
             bool abCenterOnCamera, uint32_t auiResolution, ShadowFrame& arFrame);

} // namespace Cascades
