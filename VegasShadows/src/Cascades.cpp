#include "Cascades.hpp"

#include "ShadowFrame.hpp"

#include "Gamebryo/NiCamera.hpp"

#include <cmath>

namespace Cascades {

bool ComputeNear(NiCamera* apCamera, float afDistance, uint32_t auiResolution, ShadowFrame& arFrame) {
	if (!apCamera || apCamera->m_kViewFrustum.m_bOrtho || auiResolution == 0)
		return false;

	const NiFrustum& kFrustum = apCamera->m_kViewFrustum;
	const NiMatrix3& kRot     = apCamera->m_kWorld.m_Rotate;
	const NiPoint3&  kCamPos  = apCamera->m_kWorld.m_Translate;

	// Eixos da câmera do Gamebryo: coluna 0 = direção, 1 = cima, 2 = direita.
	const D3DXVECTOR3 kDir(kRot.m_pEntry[0][0], kRot.m_pEntry[1][0], kRot.m_pEntry[2][0]);
	const D3DXVECTOR3 kUp(kRot.m_pEntry[0][1], kRot.m_pEntry[1][1], kRot.m_pEntry[2][1]);
	const D3DXVECTOR3 kRight(kRot.m_pEntry[0][2], kRot.m_pEntry[1][2], kRot.m_pEntry[2][2]);

	// Fatia: de near + 10 até near + distância (limitada ao far).
	const float fNear  = kFrustum.m_fNear;
	const float fSliceNear = fNear + 10.0f;
	const float fSliceFar  = fminf(fNear + afDistance, kFrustum.m_fFar);
	if (!(fSliceFar > fSliceNear))
		return false;

	// Cantos: L/R/T/B do frustum são tangentes à distância 1 (projeção perspectiva).
	D3DXVECTOR3 kCorners[8];
	const float fX[2] = { kFrustum.m_fLeft, kFrustum.m_fRight };
	const float fY[2] = { kFrustum.m_fBottom, kFrustum.m_fTop };
	uint32_t n = 0;
	for (float fDepth : { fSliceNear, fSliceFar })
		for (uint32_t iy = 0; iy < 2; iy++)
			for (uint32_t ix = 0; ix < 2; ix++)
				kCorners[n++] = fDepth * (kDir + kRight * fX[ix] + kUp * fY[iy]);

	D3DXVECTOR3 kCenter(0.0f, 0.0f, 0.0f);
	for (const D3DXVECTOR3& c : kCorners)
		kCenter += c;
	kCenter *= 1.0f / 8.0f;

	float fRadius = 0.0f;
	for (const D3DXVECTOR3& c : kCorners) {
		D3DXVECTOR3 d = c - kCenter;
		fRadius = fmaxf(fRadius, D3DXVec3Length(&d));
	}
	fRadius = ceilf(fRadius * 16.0f) / 16.0f;  // raio estável entre frames
	if (!(fRadius > 0.0f) || !std::isfinite(fRadius))
		return false;

	// Luz: olho no centro + sol·r, olhando o centro. Ortográfica de -r..r, z de 0 a 2r
	// (o VS do mapa achata em z = 0 o que estiver entre o sol e o olho).
	const D3DXVECTOR3 kSun(arFrame.kSunDir.x, arFrame.kSunDir.y, arFrame.kSunDir.z);
	D3DXVECTOR3 kUpDir(0.0f, 0.0f, 1.0f);
	if (fabsf(kSun.z) > 0.999f)
		kUpDir = D3DXVECTOR3(0.0f, 1.0f, 0.0f);  // sol a pino
	const D3DXVECTOR3 kEye = kCenter + kSun * fRadius;

	D3DXMATRIX kView, kProj, kViewProj;
	D3DXMatrixLookAtRH(&kView, &kEye, &kCenter, &kUpDir);
	D3DXMatrixOrthoOffCenterRH(&kProj, -fRadius, fRadius, -fRadius, fRadius, 0.0f, 2.0f * fRadius);
	kViewProj = kView * kProj;

	// Texel snap: a origem do mundo (= -câmera, em coordenadas relativas) cai sempre no centro de
	// um texel; a grade do mapa fica presa ao mundo quando a câmera anda.
	const float fTexels = float(auiResolution);
	D3DXVECTOR4 kOrigin(-kCamPos.x, -kCamPos.y, -kCamPos.z, 1.0f);
	D3DXVec4Transform(&kOrigin, &kOrigin, &kViewProj);
	const float fHalf = fTexels * 0.5f;
	const float fOx = kOrigin.x * fHalf;
	const float fOy = kOrigin.y * fHalf;
	kProj._41 += (roundf(fOx) - fOx) / fHalf;
	kProj._42 += (roundf(fOy) - fOy) / fHalf;
	kViewProj = kView * kProj;

	arFrame.kCamPos      = kCamPos;
	arFrame.kLightView   = kView;
	arFrame.kViewProj    = kViewProj;
	arFrame.fCenter[0]   = kCenter.x;
	arFrame.fCenter[1]   = kCenter.y;
	arFrame.fCenter[2]   = kCenter.z;
	arFrame.fRadius      = fRadius;
	arFrame.fTexelWorld  = 2.0f * fRadius / fTexels;
	arFrame.uiCascadeRes = auiResolution;
	return true;
}

} // namespace Cascades
