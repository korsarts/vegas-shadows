#include "Sun.hpp"

#include "ShadowFrame.hpp"
#include "Game/World.hpp"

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

	// Direção: de dia, o disco do sol; senão (e se faltar o disco), o inverso da luz direcional.
	NiPoint3 kDir = { 0.0f, 0.0f, 1.0f };
	bool bHaveDir = false;
	if (fDayLight > 0.5f && pSky->pSun && pSky->pSun->pRootNode) {
		kDir     = pSky->pSun->pRootNode->m_kLocal.m_Translate;
		bHaveDir = Normalize(kDir);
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

	arFrame.kSunDir      = kDir;
	arFrame.fDayLight    = fDayLight;
	arFrame.fFade        = SmoothStep(0.32f, 0.08f, fabsf(fDayLight - 0.5f));
	arFrame.fHorizonFade = 1.0f - SmoothStep(0.02f, 0.085f, kDir.z);
	arFrame.fStrength    = Saturate(fLumDir / (fLumDir + fLumAmb + 1e-4f));
	arFrame.kSkyColor    = pSky->kSkyUpper;
	return true;
}

} // namespace SunLight
