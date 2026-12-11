#include "Cascades.hpp"

#include "ShadowFrame.hpp"

#include "Gamebryo/NiCamera.hpp"

#include <cmath>

namespace Cascades {

namespace {

constexpr float    kDegToRad      = 0.0174532925f;
constexpr uint32_t kDefaultFovPtr = 0x1203160;  // valor do GMST fDefaultWorldFOV (VS ShadowsExterior.cpp:2046)
// Piso do fim da cascata 0 com fVSNearCascade: abaixo disso a faixa de transição (fVSHandoverBlend,
// 70 por padrão, e no mínimo 10 % do raio) tomaria quase toda a cascata.
constexpr float    kMinNearCascade = 300.0f;
// Fim explícito das cascatas 1 e 2 (D55): folga mínima entre dois fins seguidos e até o alcance.
constexpr float    kMinCascadeGap  = 100.0f;
// Recuo X do olho da cascata 0 na divisão 0/1 (D78): X = k · texel₁ / tan α, a distância em que a penumbra do caster chega
// a k texels da cascata 1; preso entre afSplitMinTexels texels da cascata 1 (o dobro da margem do plano, ShadowMaps) e
// kSplitXMax unidades.
constexpr float    kSplitK          = 2.0f;
constexpr float    kSplitXMax       = 4000.0f;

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

// Uma fatia [afNear, afFar] -> esfera -> LookAt/Ortho -> texel snap. abCenterOnCamera: esfera centrada na câmera.
// afBack: recuo do olho além da esfera, na direção do sol (D78, só na cascata 0; 0 nas outras).
bool ComputeSlice(const CameraBasis& arCam, const NiPoint3& arCamPos, const D3DXVECTOR3& arSun, float afNear,
                  float afFar, float afFovFactor, bool abCenterOnCamera, uint32_t auiResolution, float afBack,
                  ShadowCascade& arOut) {
	D3DXVECTOR3 kCenter(0.0f, 0.0f, 0.0f);
	float       fRadius = 0.0f;

	// Esfera mínima do frustum simétrico (D36): os cantos ficam a distância k·z do eixo, com
	// k² = tx² + ty². O centro que iguala cantos de perto e de longe está em z* = (n + f)(1 + k²)/2;
	// se passar do plano de longe, o centro fica nele e o raio é f·k. Qual dos dois depende do FOV:
	// com 96° h em 16:9 (k² ≈ 1,65) é o segundo, com ~6 % menos raio que a média dos 8 cantos; com
	// 75° h a cascata 0 cai no primeiro (~12 % menos). Nos dois casos o lado de perto da esfera passa
	// rente ao near, por isso a faixa de transição da máscara só vale do lado de longe.
	const float fTx = fmaxf(fabsf(arCam.fX[0]), fabsf(arCam.fX[1]));
	const float fTy = fmaxf(fabsf(arCam.fY[0]), fabsf(arCam.fY[1]));
	const bool  bSymmetric = fabsf(arCam.fX[0] + arCam.fX[1]) <= 1e-3f * fTx && fabsf(arCam.fY[0] + arCam.fY[1]) <= 1e-3f * fTy;
	if (abCenterOnCamera) {
		// Centro na câmera (v0.2, passo 3): o raio vai até o canto mais longe do plano de longe da fatia,
		// f·√(1 + x² + y²) (~1,62·f em 96° × 64°). Girar não move a esfera; só andar, o raio e o sol a deixam
		// velha (IsStale). Vale para o frustum simétrico e o assimétrico. Custo: texel ~26 % maior que o da
		// esfera mínima. O fator da mira entra nas tangentes (as do FOV padrão), e não no raio: o 1 da raiz não
		// encolhe com o zoom, e o × no fim faria o raio crescer na mira (~4,2·f com 4×) e mudar a cada frame
		// da animação do FOV.
		float fK2 = 0.0f;
		for (float fX : arCam.fX)
			for (float fY : arCam.fY)
				fK2 = fmaxf(fK2, fX * fX + fY * fY);
		fRadius = afFar * sqrtf(1.0f + fK2 * afFovFactor * afFovFactor);
	}
	else if (bSymmetric) {
		const float fK2 = fTx * fTx + fTy * fTy;
		float fZ = 0.5f * (afNear + afFar) * (1.0f + fK2);
		if (fZ >= afFar) {
			fZ      = afFar;
			fRadius = afFar * sqrtf(fK2);
		}
		else {
			fRadius = sqrtf((afFar - fZ) * (afFar - fZ) + afFar * afFar * fK2);
		}
		kCenter = arCam.kDir * fZ;
	}
	else {
		// Frustum assimétrico: esfera pela média dos 8 cantos (até a 0.1.2).
		D3DXVECTOR3 kCorners[8];
		uint32_t n = 0;
		for (float fDepth : { afNear, afFar })
			for (uint32_t iy = 0; iy < 2; iy++)
				for (uint32_t ix = 0; ix < 2; ix++)
					kCorners[n++] = fDepth * (arCam.kDir + arCam.kRight * arCam.fX[ix] + arCam.kUp * arCam.fY[iy]);
		for (const D3DXVECTOR3& c : kCorners)
			kCenter += c;
		kCenter *= 1.0f / 8.0f;
		for (const D3DXVECTOR3& c : kCorners) {
			D3DXVECTOR3 d = c - kCenter;
			fRadius = fmaxf(fRadius, D3DXVec3Length(&d));
		}
	}
	fRadius = ceilf(fRadius * 16.0f) / 16.0f * (abCenterOnCamera ? 1.0f : afFovFactor);  // raio estável entre frames
	if (!(fRadius > 0.0f) || !std::isfinite(fRadius))
		return false;

	// Luz: olho no centro + sol·(r + recuo), olhando o centro. Ortográfica de -r..r, z de 0 a 2r + recuo. O que fica
	// entre o sol e o olho tem z negativo: o atlas guarda o z verdadeiro e o depth passa pelo RasterZ (D77), ou é cortado
	// pelo clipping na cascata 0 com a divisão 0/1 (D78). O recuo não muda o texel snap (só xy). Sol a pino: up = +Y.
	D3DXVECTOR3 kUpDir(0.0f, 0.0f, 1.0f);
	if (fabsf(arSun.z) > 0.999f)
		kUpDir = D3DXVECTOR3(0.0f, 1.0f, 0.0f);
	const float       fBack = afBack > 0.0f && std::isfinite(afBack) ? afBack : 0.0f;
	const D3DXVECTOR3 kEye  = kCenter + arSun * (fRadius + fBack);

	D3DXMATRIX kView, kProj;
	D3DXMatrixLookAtRH(&kView, &kEye, &kCenter, &kUpDir);
	D3DXMatrixOrthoOffCenterRH(&kProj, -fRadius, fRadius, -fRadius, fRadius, 0.0f, 2.0f * fRadius + fBack);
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
	arOut.fDepthRange = 2.0f * fRadius + fBack;
	arOut.fSliceNear  = afNear;
	arOut.fSliceFar   = afFar;
	arOut.bCameraCentered = abCenterOnCamera;
	return true;
}

// Vista para o corte dos casters (v0.5, D64, D65): os 4 planos laterais do frustum inteiro, relativos à câmera, com a
// normal para dentro, abertos pela margem angular e empurrados kViewSlack para fora. Uma tangente t vira tan(atan(t) ± θ),
// até 89°. Plano da direita: contém kUp e kDir + kRight·tR, normal kDir·tR − kRight (positiva no eixo); os outros por
// simetria. Algo não finito: bValid = false (sem corte).
void ComputeView(const CameraBasis& arCam, const NiPoint3& arCamPos, float afMarginDeg, CasterView& arOut) {
	arOut         = CasterView{};
	arOut.kCamPos = arCamPos;
	arOut.fSlack  = kViewSlack;
	const float fMargin = std::isfinite(afMarginDeg) ? fminf(fmaxf(afMarginDeg, 0.0f), 30.0f) * kDegToRad : 0.0f;
	constexpr float kMaxAngle = 89.0f * kDegToRad;
	auto Open = [&](float afT, float afSign) {
		const float fAngle = atanf(afT) + afSign * fMargin;
		return tanf(fminf(fmaxf(fAngle, -kMaxAngle), kMaxAngle));
	};
	const float fL = Open(arCam.fX[0], -1.0f), fR = Open(arCam.fX[1], 1.0f);
	const float fB = Open(arCam.fY[0], -1.0f), fT = Open(arCam.fY[1], 1.0f);
	const D3DXVECTOR3 kNormals[4] = {
		arCam.kRight - arCam.kDir * fL,  // esquerda
		arCam.kDir * fR - arCam.kRight,  // direita
		arCam.kUp - arCam.kDir * fB,     // base
		arCam.kDir * fT - arCam.kUp,     // topo
	};
	for (uint32_t p = 0; p < 4; p++) {
		const float fLen = D3DXVec3Length(&kNormals[p]);
		if (!(fLen > 1e-6f) || !std::isfinite(fLen))
			return;
		const D3DXVECTOR3 n = kNormals[p] / fLen;
		arOut.kPlanes[p] = D3DXPLANE(n.x, n.y, n.z, kViewSlack);
	}
	uint32_t n = 0;
	for (uint32_t iy = 0; iy < 2; iy++)
		for (uint32_t ix = 0; ix < 2; ix++)
			arOut.kRays[n++] = arCam.kDir + arCam.kRight * arCam.fX[ix] + arCam.kUp * arCam.fY[iy];
	for (const D3DXVECTOR3& r : arOut.kRays)
		if (!std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z))
			return;
	arOut.bValid = true;
}

} // namespace

bool Compute(NiCamera* apCamera, float afFovDeg, float afDistance, float afLambda, float afNearCascade, float afEnd1,
             float afEnd2, bool abCenterOnCamera, float afCasterMargin, float afPenumbraDeg, bool abSplitAllowed,
             float afSplitMinTexels, const uint32_t (&auiResolution)[kCascadeCount], ShadowFrame& arFrame) {
	arFrame.fNearSplitX = 0.0f;
	if (!apCamera || apCamera->m_kViewFrustum.m_bOrtho)
		return false;
	for (uint32_t uiRes : auiResolution)
		if (uiRes == 0)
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
	// Com afNearCascade > 0 (D36), a cascata 0 termina nesse valor (no mínimo kMinNearCascade), seja
	// qual for a distância, e as
	// cascatas 1-3 dividem o resto com a mesma fórmula (share = i / 3, log a partir do fim da 0). Antes
	// o fim da 0 crescia com a distância: com 30 000, ia a 3806 u e o texel dela a 2,56 u em 4096.
	const float fMin = kFrustum.m_fNear + 10.0f;
	const float fMax = fminf(kFrustum.m_fNear + afDistance, kFrustum.m_fFar);
	if (!(fMax > fMin) || !(fMin > 0.0f))
		return false;
	const float fLambda = fminf(fmaxf(afLambda, 0.0f), 1.0f);

	// Fim de cada cascata.
	float fEnds[kCascadeCount];
	// Só com alcance para isso (fMax >= 8·fMin, ou seja, ¼ do alcance >= 2·fMin); NaN cai no ramo de baixo.
	if (afNearCascade > 0.0f && fMax >= 8.0f * fMin) {
		const float fFirst = fminf(fmaxf(afNearCascade, fmaxf(kMinNearCascade, 2.0f * fMin)), 0.25f * fMax);
		const float fRatio = fMax / fFirst;
		const float fSpan  = fMax - fFirst;
		fEnds[0] = fFirst;
		for (uint32_t i = 1; i < kCascadeCount; i++) {
			const float fShare = float(i) / float(kCascadeCount - 1);
			const float fLog   = fFirst * powf(fRatio, fShare);
			const float fUni   = fFirst + fSpan * fShare;
			fEnds[i] = fLambda * (fLog - fUni) + fUni;
		}
	}
	else {
		const float fRatio = fMax / fMin;
		const float fSpan  = fMax - fMin;
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			const float fShare = float(i + 1) / float(kCascadeCount);
			const float fLog   = fMin * powf(fRatio, fShare);
			const float fUni   = fMin + fSpan * fShare;
			fEnds[i] = fLambda * (fLog - fUni) + fUni;
		}
	}
	fEnds[kCascadeCount - 1] = fMax;

	// Fim das cascatas 1 e 2 dado pelo usuário (fVSCascade1End/2End, D55): substitui o do λ. Mantido em ordem, com
	// kMinCascadeGap depois do fim da anterior e antes do alcance (a 1 também deixa lugar para a 2); 0 ou NaN = λ.
	// Sem espaço para as folgas (alcance curto), fica o λ. Sem nenhum dos dois, os fins do λ ficam intocados.
	const float fUserEnd[2] = { afEnd1, afEnd2 };
	if ((afEnd1 > 0.0f || afEnd2 > 0.0f) && fMax - fEnds[0] > 3.0f * kMinCascadeGap) {
		for (uint32_t i = 1; i <= 2; i++) {
			if (fUserEnd[i - 1] > 0.0f)
				fEnds[i] = fUserEnd[i - 1];
			const float fLo = fEnds[i - 1] + kMinCascadeGap;
			const float fHi = fMax - float(kCascadeCount - 1 - i) * kMinCascadeGap;
			fEnds[i] = fminf(fmaxf(fEnds[i], fLo), fHi);
		}
	}

	const D3DXVECTOR3 kSun(arFrame.kSunDir.x, arFrame.kSunDir.y, arFrame.kSunDir.z);
	const NiPoint3    kCamPos    = apCamera->m_kWorld.m_Translate;
	const float       fFovFactor = FovFactor(afFovDeg);

	float fStart = fMin;
	for (uint32_t i = 0; i < kCascadeCount; i++) {
		const bool bOnCamera = abCenterOnCamera && i > 0;  // a cascata 0 continua com a esfera mínima (D36)
		if (!ComputeSlice(kCam, kCamPos, kSun, fStart, fEnds[i], fFovFactor, bOnCamera, auiResolution[i], 0.0f,
		                  arFrame.kCascades[i]))
			return false;
		fStart = fEnds[i];
	}

	// Divisão 0/1 (D78): a cascata 0 refeita com o olho recuado X. O texel da cascata 1 é o deste frame; a cascata 1 que a
	// máscara usa pode ser outra (guardada ou congelada), e o hook confere se ela serve (DecideNearSplit).
	if (abSplitAllowed && afPenumbraDeg > 0.0f) {
		const float fTexel1 = arFrame.kCascades[1].fTexelWorld;
		const float fTan    = tanf(fminf(afPenumbraDeg, 89.0f) * kDegToRad);
		float       fX      = fTan > 0.0f ? kSplitK * fTexel1 / fTan : kSplitXMax;
		fX = fminf(fmaxf(fX, afSplitMinTexels * fTexel1), kSplitXMax);
		// ComputeSlice só escreve a cascata quando dá certo: se falhar, fica a de X = 0 calculada acima.
		if (fX > 0.0f && std::isfinite(fX) &&
		    ComputeSlice(kCam, kCamPos, kSun, fMin, fEnds[0], fFovFactor, false, auiResolution[0], fX, arFrame.kCascades[0]))
			arFrame.fNearSplitX = fX;
	}

	for (ShadowCascade& c : arFrame.kCascades) {
		c.kCamPos = kCamPos;
		c.kSunDir = arFrame.kSunDir;
	}
	arFrame.kCamPos      = kCamPos;
	ComputeView(kCam, kCamPos, afCasterMargin, arFrame.kView);
	arFrame.fFovFactor   = fFovFactor;
	for (uint32_t i = 0; i < kCascadeCount; i++)
		arFrame.uiCascadeRes[i] = auiResolution[i];
	return true;
}

} // namespace Cascades
