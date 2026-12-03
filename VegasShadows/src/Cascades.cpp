#include "Cascades.hpp"

#include "ShadowFrame.hpp"

#include "Gamebryo/NiCamera.hpp"

#include <cmath>

namespace Cascades {

namespace {

constexpr float    kDegToRad      = 0.0174532925f;
constexpr uint32_t kDefaultFovPtr = 0x1203160;  // valor do GMST fDefaultWorldFOV (VS ShadowsExterior.cpp:2046)

struct CameraBasis {
	D3DXVECTOR3 kDir, kUp, kRight;
	float       fX[2], fY[2];  // L/R e B/T do frustum (tangentes à distância 1)
};

// Fator da mira: com zoom (FOV atual menor que o padrão) o raio cresce na mesma razão, para a
// densidade de texels não mudar de repente. Nunca encolhe abaixo da esfera da fatia.
float FovFactor(float afFovDeg) {
	const float fDefault = *reinterpret_cast<const float*>(kDefaultFovPtr);
	if (!(afFovDeg > 1.0f && afFovDeg < 179.0f) || !(fDefault > 1.0f && fDefault < 179.0f))
		return 1.0f;
	const float fFactor = tanf(fDefault * 0.5f * kDegToRad) / tanf(afFovDeg * 0.5f * kDegToRad);
	if (!std::isfinite(fFactor))
		return 1.0f;
	return fminf(fmaxf(fFactor, 1.0f), 8.0f);
}

// Uma fatia [afNear, afFar] -> esfera -> LookAt/Ortho -> texel snap.
bool ComputeSlice(const CameraBasis& arCam, const NiPoint3& arCamPos, const D3DXVECTOR3& arSun, float afNear,
                  float afFar, float afFovFactor, uint32_t auiResolution, ShadowCascade& arOut) {
	D3DXVECTOR3 kCorners[8];
	uint32_t n = 0;
	for (float fDepth : { afNear, afFar })
		for (uint32_t iy = 0; iy < 2; iy++)
			for (uint32_t ix = 0; ix < 2; ix++)
				kCorners[n++] = fDepth * (arCam.kDir + arCam.kRight * arCam.fX[ix] + arCam.kUp * arCam.fY[iy]);

	D3DXVECTOR3 kCenter(0.0f, 0.0f, 0.0f);
	for (const D3DXVECTOR3& c : kCorners)
		kCenter += c;
	kCenter *= 1.0f / 8.0f;

	float fRadius = 0.0f;
	for (const D3DXVECTOR3& c : kCorners) {
		D3DXVECTOR3 d = c - kCenter;
		fRadius = fmaxf(fRadius, D3DXVec3Length(&d));
	}
	fRadius = ceilf(fRadius * 16.0f) / 16.0f * afFovFactor;  // raio estável entre frames
	if (!(fRadius > 0.0f) || !std::isfinite(fRadius))
		return false;

	// Luz: olho no centro + sol·r, olhando o centro. Ortográfica de -r..r, z de 0 a 2r
	// (o VS do mapa achata em z = 0 o que estiver entre o sol e o olho). Sol a pino: up = +Y.
	D3DXVECTOR3 kUpDir(0.0f, 0.0f, 1.0f);
	if (fabsf(arSun.z) > 0.999f)
		kUpDir = D3DXVECTOR3(0.0f, 1.0f, 0.0f);
	const D3DXVECTOR3 kEye = kCenter + arSun * fRadius;

	D3DXMATRIX kView, kProj;
	D3DXMatrixLookAtRH(&kView, &kEye, &kCenter, &kUpDir);
	D3DXMatrixOrthoOffCenterRH(&kProj, -fRadius, fRadius, -fRadius, fRadius, 0.0f, 2.0f * fRadius);
	D3DXMATRIX kViewProj = kView * kProj;

	// Texel snap: a origem do mundo (= -câmera, em coordenadas relativas) cai sempre no centro de
	// um texel; a grade do mapa fica presa ao mundo quando a câmera anda.
	const float fHalf = float(auiResolution) * 0.5f;
	D3DXVECTOR4 kOrigin(-arCamPos.x, -arCamPos.y, -arCamPos.z, 1.0f);
	D3DXVec4Transform(&kOrigin, &kOrigin, &kViewProj);
	const float fOx = kOrigin.x * fHalf;
	const float fOy = kOrigin.y * fHalf;
	kProj._41 += (roundf(fOx) - fOx) / fHalf;
	kProj._42 += (roundf(fOy) - fOy) / fHalf;
	kViewProj = kView * kProj;

	arOut.kLightView  = kView;
	arOut.kViewProj   = kViewProj;
	arOut.fCenter[0]  = kCenter.x;
	arOut.fCenter[1]  = kCenter.y;
	arOut.fCenter[2]  = kCenter.z;
	arOut.fRadius     = fRadius;
	arOut.fTexelWorld = 2.0f * fRadius / float(auiResolution);
	arOut.fSliceNear  = afNear;
	arOut.fSliceFar   = afFar;
	return true;
}

} // namespace

bool Compute(NiCamera* apCamera, float afFovDeg, float afDistance, float afLambda, uint32_t auiResolution,
             ShadowFrame& arFrame) {
	if (!apCamera || apCamera->m_kViewFrustum.m_bOrtho || auiResolution == 0)
		return false;

	const NiFrustum& kFrustum = apCamera->m_kViewFrustum;
	const NiMatrix3& kRot     = apCamera->m_kWorld.m_Rotate;

	// Eixos da câmera do Gamebryo: coluna 0 = direção, 1 = cima, 2 = direita.
	CameraBasis kCam;
	kCam.kDir   = D3DXVECTOR3(kRot.m_pEntry[0][0], kRot.m_pEntry[1][0], kRot.m_pEntry[2][0]);
	kCam.kUp    = D3DXVECTOR3(kRot.m_pEntry[0][1], kRot.m_pEntry[1][1], kRot.m_pEntry[2][1]);
	kCam.kRight = D3DXVECTOR3(kRot.m_pEntry[0][2], kRot.m_pEntry[1][2], kRot.m_pEntry[2][2]);
	kCam.fX[0] = kFrustum.m_fLeft;   kCam.fX[1] = kFrustum.m_fRight;
	kCam.fY[0] = kFrustum.m_fBottom; kCam.fY[1] = kFrustum.m_fTop;

	// Splits (VS :1889-1906): de near + 10 até near + distância (limitada ao far);
	// d_i = λ·(log − uniforme) + uniforme, com share = (i + 1) / 4.
	const float fMin = kFrustum.m_fNear + 10.0f;
	const float fMax = fminf(kFrustum.m_fNear + afDistance, kFrustum.m_fFar);
	if (!(fMax > fMin) || !(fMin > 0.0f))
		return false;
	const float fLambda = fminf(fmaxf(afLambda, 0.0f), 1.0f);
	const float fRatio  = fMax / fMin;
	const float fSpan   = fMax - fMin;

	const D3DXVECTOR3 kSun(arFrame.kSunDir.x, arFrame.kSunDir.y, arFrame.kSunDir.z);
	const NiPoint3    kCamPos    = apCamera->m_kWorld.m_Translate;
	const float       fFovFactor = FovFactor(afFovDeg);

	float fStart = fMin;
	for (uint32_t i = 0; i < kCascadeCount; i++) {
		const float fShare = float(i + 1) / float(kCascadeCount);
		const float fLog   = fMin * powf(fRatio, fShare);
		const float fUni   = fMin + fSpan * fShare;
		const float fEnd   = (i + 1 == kCascadeCount) ? fMax : fLambda * (fLog - fUni) + fUni;
		if (!ComputeSlice(kCam, kCamPos, kSun, fStart, fEnd, fFovFactor, auiResolution, arFrame.kCascades[i]))
			return false;
		fStart = fEnd;
	}

	arFrame.kCamPos      = kCamPos;
	arFrame.fFovFactor   = fFovFactor;
	arFrame.uiCascadeRes = auiResolution;
	return true;
}

} // namespace Cascades
