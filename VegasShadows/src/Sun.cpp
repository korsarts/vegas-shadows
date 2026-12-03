#include "Sun.hpp"

#include "Settings.hpp"
#include "ShadowFrame.hpp"
#include "Game/World.hpp"

#include "Bethesda/BSFogProperty.hpp"

#include <cmath>

namespace SunLight {

namespace {

enum class Validation { Pending, Ok, Failed };
Validation eValidation = Validation::Pending;

float Saturate(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

// VS base/Utils.h: step = clamp((x - from) / (to - from)); funciona com from > to (rampa decrescente).
float Step(float afFrom, float afTo, float afX) {
	float fSpan = afTo - afFrom;
	if (fSpan == 0.0f)
		return afX >= afTo ? 1.0f : 0.0f;
	return Saturate((afX - afFrom) / fSpan);
}

float SmoothStep(float afFrom, float afTo, float afX) {
	float s = Step(afFrom, afTo, afX);
	return s * s * (3.0f - 2.0f * s);
}

float Luma(const NiColor& c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

bool Normalize(NiPoint3& v) {
	float fLenSq = v.x * v.x + v.y * v.y + v.z * v.z;
	if (!(fLenSq > 1e-8f) || !std::isfinite(fLenSq))
		return false;
	float fInv = 1.0f / sqrtf(fLenSq);
	v.x *= fInv; v.y *= fInv; v.z *= fInv;
	return true;
}

// Quantização + glide (VS ShadowsExterior.cpp:1556-1677, CalculateSmoothedSunDir).
// yaw/pitch arredondados em passos; num passo novo, desliza da posição atual até o alvo em
// fVSSunGlide segundos (smoothstep). Mais de um passo de uma vez (espera, fast travel, load,
// troca sol/lua) salta direto.
// Direção do disco da lua a partir do centro do céu (VS VolumetricClouds.cpp:367-384, MoonPlace).
// Só leitura. false se a lua estiver escondida, sem disco ou com bound inválido.
bool MoonDirection(World::Sky* apSky, NiPoint3& arDir) {
	World::Moon* pMoon = apSky->pMasserMoon;
	if (!pMoon || !apSky->pSkyRoot || !pMoon->pMoonNode ||
	    (pMoon->pMoonNode->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
		return false;
	NiAVObject* pDisc = pMoon->pMoonMesh ? pMoon->pMoonMesh : pMoon->pShadowMesh;
	if (!pDisc || !pDisc->m_pWorldBound || (pDisc->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
		return false;
	const NiPoint3& kCenter = apSky->pSkyRoot->m_kWorld.m_Translate;
	const NiPoint3& kAt     = pDisc->m_pWorldBound->m_kCenter;
	NiPoint3 kDir = { kAt.x - kCenter.x, kAt.y - kCenter.y, kAt.z - kCenter.z };
	const float fDist = sqrtf(kDir.x * kDir.x + kDir.y * kDir.y + kDir.z * kDir.z);
	if (!(fDist > 1.0f) || !(pDisc->m_pWorldBound->m_fRadius < fDist) || !Normalize(kDir))
		return false;
	arDir = kDir;
	return true;
}

struct Glide {
	bool     bValid = false;
	NiPoint3 kFrom, kTo, kCurrent;
	uint64_t ullStart = 0;
	uint64_t ullLastUpdate = 0;
	bool     bToFree = false;  // o alvo atual tem pitch livre (sol baixo)
};
Glide    kGlide;
uint32_t uiStepLogs = 0;  // transições logadas (só as primeiras, para conferir no teste)

float Dot(const NiPoint3& a, const NiPoint3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// arbFreePitch: true se o pitch ficou sem quantização (sol baixo).
NiPoint3 Quantize(const NiPoint3& arDir, float afStepRad, bool& arbFreePitch) {
	const float fYaw   = atan2f(arDir.y, arDir.x);
	const float fPitch = acosf(fminf(fmaxf(arDir.z, -1.0f), 1.0f));  // 0 = a pino
	const float fQYaw   = roundf(fYaw / afStepRad) * afStepRad;
	// Perto do horizonte (elevação < 10°) o arredondamento poderia deitar o sol a 0° enquanto a
	// sombra ainda aparece (o fade do horizonte só zera abaixo de ~5°): ali o pitch fica livre.
	float fQPitch = roundf(fPitch / afStepRad) * afStepRad;
	arbFreePitch = fQPitch > 1.3962634f || fPitch > 1.3962634f;  // 80°
	if (arbFreePitch)
		fQPitch = fPitch;
	const float fSin = sinf(fQPitch);
	return { fSin * cosf(fQYaw), fSin * sinf(fQYaw), cosf(fQPitch) };
}

NiPoint3 Smooth(const NiPoint3& arDir) {
	const uint64_t ullNow = GetTickCount64();
	// Sem atualização há mais de 1 s (interior, load, sem sombra): recomeça sem glide.
	if (kGlide.bValid && ullNow - kGlide.ullLastUpdate > 1000)
		kGlide.bValid = false;
	kGlide.ullLastUpdate = ullNow;

	if (!Settings::bQuantizeSun.Bool()) {
		kGlide.bValid = false;
		return arDir;
	}
	const float fStepDeg = fminf(fmaxf(Settings::fSunStep.Float(), 0.5f), 45.0f);
	const float fStepRad = fStepDeg * 0.0174532925f;
	bool     bFreePitch = false;
	NiPoint3 kTarget = Quantize(arDir, fStepRad, bFreePitch);
	if (!Normalize(kTarget))
		return arDir;

	if (!kGlide.bValid) {
		kGlide = { true, kTarget, kTarget, kTarget, ullNow, ullNow, bFreePitch };
		return kTarget;
	}
	if (Dot(kTarget, kGlide.kTo) < 0.99999f) {
		const float fAngle  = acosf(fminf(fmaxf(Dot(kTarget, kGlide.kTo), -1.0f), 1.0f));
		const bool  bOneStep = fAngle < 1.5f * fStepRad;
		// Pitch livre com o sol baixo: o alvo anda devagar e sem parar. Reiniciar o glide a cada
		// passinho deixaria a sombra sempre atrás, aos arrancos; o alvo só é atualizado.
		// Só vale se o alvo anterior também era livre: na entrada/saída da zona livre o salto é
		// de um passo parcial e precisa de glide (na 0.0.10 isso saltava 5° num frame).
		const bool  bDrift   = bFreePitch && kGlide.bToFree && fAngle < 0.5f * fStepRad;
		if (!bDrift) {
			kGlide.kFrom    = bOneStep ? kGlide.kCurrent : kTarget;
			kGlide.ullStart = ullNow;
			if (uiStepLogs < 20) {
				uiStepLogs++;
				_MESSAGE("[sol] passo: %.1f° (%s), alvo (%.3f, %.3f, %.3f)%s", fAngle * 57.2957795f,
				         bOneStep ? "glide" : "salto", kTarget.x, kTarget.y, kTarget.z, bFreePitch ? ", pitch livre" : "");
			}
		}
		kGlide.kTo     = kTarget;
		kGlide.bToFree = bFreePitch;
	}
	const float fSeconds = Settings::fSunGlide.Float();
	float t = 1.0f;
	if (fSeconds > 0.0f)
		t = Saturate(float(ullNow - kGlide.ullStart) / (1000.0f * fSeconds));
	const float fEase = t * t * (3.0f - 2.0f * t);
	NiPoint3 kDir = { kGlide.kFrom.x + (kGlide.kTo.x - kGlide.kFrom.x) * fEase,
	                  kGlide.kFrom.y + (kGlide.kTo.y - kGlide.kFrom.y) * fEase,
	                  kGlide.kFrom.z + (kGlide.kTo.z - kGlide.kFrom.z) * fEase };
	if (!Normalize(kDir))
		kDir = kGlide.kTo;
	kGlide.kCurrent = kDir;
	return kDir;
}

bool Validate(World::TES* apTes, World::Sky* apSky) {
	if (eValidation != Validation::Pending)
		return eValidation == Validation::Ok;
	if (!apTes || !apSky)
		return false;  // ainda carregando: tenta no próximo frame
	if (apTes->pSky == apSky) {
		eValidation = Validation::Ok;
		_MESSAGE("TES validado: TES %p, sky %p, gridCells %p (lado %u), luz direcional %p.", apTes, apSky,
		         apTes->pGridCells, apTes->pGridCells ? apTes->pGridCells->ucSize : 0, apTes->pDirectionalLight);
	}
	else {
		eValidation = Validation::Failed;
		_MESSAGE("ERRO: TES em 0x11DEA10 (%p) não bate com o Sky (TES+0x68 = %p, Sky::Get = %p)."
		         " Travessia e sol desligados.", apTes, apTes->pSky, apSky);
	}
	return eValidation == Validation::Ok;
}

} // namespace

bool IsWorldValid() { return eValidation == Validation::Ok; }

bool Update(ShadowFrame& arFrame) {
	World::TES* pTes = World::TES::Get();
	World::Sky* pSky = World::Sky::Get();
	if (!Validate(pTes, pSky))
		return false;

	// dayLight: VS core/ShaderManager.cpp:1103-1125 (janela de uma hora antes/depois).
	float fHour = 12.0f;
	World::TimeGlobals* pTime = World::TimeGlobals::Get();
	if (pTime->pGameHour)
		fHour = fmodf(pTime->pGameHour->fData, 24.0f);
	const float fRiseStart = pSky->GetSunriseBegin();
	const float fRiseEnd   = pSky->GetSunriseEnd();
	const float fSetStart  = pSky->GetSunsetBegin();
	const float fSetEnd    = pSky->GetSunsetEnd();
	const float fDayLight  = Step(fRiseStart - 1.0f, fRiseEnd - 1.0f, fHour) * Step(fSetEnd + 1.0f, fSetStart + 1.0f, fHour);

	// Direção: de dia, o disco do sol; à noite, o disco da lua (elevação mínima 0,22, VS
	// ShaderManager.cpp:1211-1222); senão (ou se faltar o disco), o inverso da luz direcional.
	NiPoint3 kDir = { 0.0f, 0.0f, 1.0f };
	bool bHaveDir = false;
	bool bMoon    = false;
	if (fDayLight > 0.5f && pSky->pSun && pSky->pSun->pRootNode) {
		kDir     = pSky->pSun->pRootNode->m_kLocal.m_Translate;
		bHaveDir = Normalize(kDir);
	}
	else if (fDayLight <= 0.5f) {
		NiPoint3 kMoon;
		if (MoonDirection(pSky, kMoon) && kMoon.z > 0.05f) {
			if (kMoon.z < 0.22f) {
				kMoon.z = 0.22f;
				Normalize(kMoon);
			}
			kDir     = kMoon;
			bHaveDir = true;
			bMoon    = true;
		}
	}
	if (!bHaveDir && pTes->pDirectionalLight) {
		const NiPoint3& kLight = pTes->pDirectionalLight->m_kWorldDir;
		kDir     = { -kLight.x, -kLight.y, -kLight.z };
		bHaveDir = Normalize(kDir);
	}
	if (!bHaveDir)
		kDir = { 0.0f, 0.0f, 1.0f };  // load a frio: vetor zero

	const float fLumDir = Luma(pSky->kSunDirectional);
	const float fLumAmb = Luma(pSky->kSunAmbient);

	arFrame.bMoon        = bMoon;
	arFrame.kRawSunDir   = kDir;
	arFrame.kSunDir      = Smooth(kDir);
	arFrame.fDayLight    = fDayLight;
	arFrame.fFade        = SmoothStep(0.32f, 0.08f, fabsf(fDayLight - 0.5f));
	arFrame.fHorizonFade = 1.0f - SmoothStep(0.02f, 0.085f, kDir.z);
	arFrame.fStrength    = Saturate(fLumDir / (fLumDir + fLumAmb + 1e-4f));
	arFrame.kSkyColor    = pSky->kSkyUpper;
	if (BSFogProperty* pFog = World::GetFogProperty()) {
		arFrame.fFogStart = pFog->fStartDistance;
		arFrame.fFogEnd   = pFog->fEndDistance;
		arFrame.fFogPower = pFog->fPower;
	}
	else {
		arFrame.fFogStart = arFrame.fFogEnd = arFrame.fFogPower = -1.0f;
	}
	return true;
}

} // namespace SunLight
