#pragma once
// 4 cascatas: splits log/uniforme (cascata 0 com alcance fixo, D36), por fatia a esfera mínima e as
// matrizes da luz com texel snap.
// Porte de VS effects/ShadowsExteriors/ShadowsExterior.cpp:1881-1942 (splits) e :1973-2120 (matrizes).

#include "ShadowFrame.hpp"

class NiCamera;

namespace Cascades {

// Usa arFrame.kSunDir; preenche kCamPos, kCascades, fFovFactor, uiCascadeRes e kView.
// afFovDeg: FOV atual da câmera do mundo (SceneGraph); o raio cresce na mira para não trocar de
// resolução ao fazer zoom. afDistance: alcance a partir do near; afLambda: 0 = uniforme, 1 = log.
// afNearCascade: fim da cascata 0 (unidades); 0 = só pelo λ, com o fim crescendo com a distância.
// afEnd1, afEnd2: fim das cascatas 1 e 2 (unidades, a partir da câmera); 0 = pelo λ (v0.3 passo 2, D55).
// abCenterOnCamera: esferas das cascatas 1-3 centradas na câmera (v0.2, passo 3), que não mudam no giro;
// a cascata 0 fica sempre com a esfera mínima à frente (D36). afCasterMargin: margem angular (graus) dos planos da
// vista (kView, v0.5). afPenumbraDeg, abSplitAllowed: com os dois, a cascata 0 tem o olho recuado X para a divisão 0/1
// (D78), gravado em fNearSplitX (0 sem recuo), com piso de afSplitMinTexels texels da cascata 1. auiResolution: lado de cada cascata no atlas.
bool Compute(NiCamera* apCamera, float afFovDeg, float afDistance, float afLambda, float afNearCascade, float afEnd1,
             float afEnd2, bool abCenterOnCamera, float afCasterMargin, float afPenumbraDeg, bool abSplitAllowed,
             float afSplitMinTexels, const uint32_t (&auiResolution)[kCascadeCount], ShadowFrame& arFrame);

} // namespace Cascades
