#include "FrameStats.hpp"

#include "CasterWalk.hpp"
#include "GpuTimer.hpp"
#include "Settings.hpp"
#include "ShadowFrame.hpp"

#include "Gamebryo/NiCamera.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace FrameStats {

namespace {

constexpr uint32_t kInterval = 600;

struct Counters {
	uint32_t uiHookCalls;
	uint32_t uiHookDrew;
	uint32_t uiHookBlocked;
	uint32_t uiHookMainCamera;
	uint32_t uiHookOtherCamera;
	uint32_t uiHookMultiPerFrame;  // frames em que o hook rodou mais de uma vez
	uint32_t uiEffectRenders;
	uint32_t uiEffectOrthoInRender;  // Render viu a câmera de tela; usou a captura do IsActive
	uint32_t uiIsActiveCalls;
	uint32_t uiIsActiveTrue;
	float    fProj11, fProj22;

	// Sombra: somas por frame (médias no log) e último estado do sol.
	uint32_t uiShadowFrames;
	uint32_t uiShadowValid;
	uint64_t ullCells, ullRefs, ullRefsCulled, ullNodes, ullSmall, ullGeometry, ullDrawn;
	uint64_t ullRejected[CasterWalk::kReject_Count];
	uint64_t ullPerCascade[kCascadeCount];
	uint64_t ullAlphaTested, ullLand, ullSkinned, ullActors, ullBranches, ullLeaves;
	uint64_t ullLandPath[12];  // LandStats sem o vetor de descartes, na ordem da struct
	uint64_t ullLandRejected[CasterWalk::kReject_Count];
	uint64_t ullLodPath[CasterWalk::kLodPathCount];  // LodStats sem o vetor de descartes, na ordem da struct
	uint64_t ullLodRejected[CasterWalk::kReject_Count];
	uint64_t ullLodObjPath[CasterWalk::kLodPathCount];
	uint64_t ullLodObjRejected[CasterWalk::kReject_Count];
	uint32_t uiMaxDrawn;
	uint32_t uiCascadesDrawn;  // soma das cascatas redesenhadas (D39)
	uint32_t uiFullRedraws;    // redesenhos completos forçados
	uint32_t uiCascadeUpdates[kCascadeCount];
	uint64_t ullBinds, ullSkippedBinds;  // buffers ligados e binds pulados (D42)
	double   dWalkMs, dDrawMs;
	float    fMaxWalkMs, fMaxDrawMs;
	ShadowFrame kLast;

	// GPU (GpuTimer): frames lidos, somas e máximos por segmento e do total (soma dos segmentos do frame).
	uint32_t uiGpuFrames;
	uint32_t uiGpuFullFrames;  // com atlas e apply: só esses entram no total
	uint32_t uiGpuSegFrames[GpuTimer::kSeg_Count];
	double   dGpuMs[GpuTimer::kSeg_Count];
	float    fGpuMaxMs[GpuTimer::kSeg_Count];
	double   dGpuTotalMs;
	float    fGpuMaxTotalMs;
	uint32_t uiGpuDrops[GpuTimer::kDrop_Count];
};

Counters kCounters       = {};
uint32_t uiStartFrame    = 0;
uint32_t uiLastHookFrame = UINT32_MAX;
uint32_t uiHookThisFrame = 0;
bool     bLoggedView     = false;

float FovDeg(float afProjScale) {
	return afProjScale > 0.0f ? 2.0f * atanf(1.0f / afProjScale) * 57.2957795f : 0.0f;
}

// Casters da cascata i por redesenho: as de longe não são redesenhadas em todo frame (D39).
double PerRedraw(const Counters& c, uint32_t i) {
	return c.uiCascadeUpdates[i] ? double(c.ullPerCascade[i]) / c.uiCascadeUpdates[i] : 0.0;
}

void LogGpu(const Counters& c) {
	const uint32_t* d = c.uiGpuDrops;
	if (!c.uiGpuFrames) {
		uint32_t uiDrops = 0;
		for (uint32_t i = 0; i < GpuTimer::kDrop_Count; i++)
			uiDrops += d[i];
		if (!uiDrops)
			return;  // nada medido nem descartado (interior, efeito desligado, medição sem suporte)
		_MESSAGE("[gpu] sem medição (atrasados %u, disjoint %u, repetidos %u, erros %u)", d[GpuTimer::kDrop_Late],
		         d[GpuTimer::kDrop_Disjoint], d[GpuTimer::kDrop_Repeat], d[GpuTimer::kDrop_Error]);
		return;
	}
	char cSegs[512];
	int  iLen = 0;
	for (uint32_t i = 0; i < GpuTimer::kSeg_Count && iLen < int(sizeof(cSegs)); i++) {
		const uint32_t n = c.uiGpuSegFrames[i];
		if (n)
			iLen += snprintf(cSegs + iLen, sizeof(cSegs) - iLen, "%s%s %.3f (%.3f, %u frames)", i ? ", " : "",
			                 GpuTimer::kSegmentNames[i], c.dGpuMs[i] / n, c.fGpuMaxMs[i], n);
		else
			iLen += snprintf(cSegs + iLen, sizeof(cSegs) - iLen, "%s%s -", i ? ", " : "", GpuTimer::kSegmentNames[i]);
	}
	const uint32_t uiFull = c.uiGpuFullFrames;
	_MESSAGE("[gpu] frames medidos %u (atrasados %u, disjoint %u, repetidos %u, erros %u) | ms médios (máx): %s"
	         " | total nos %u frames com atlas e apply %.3f (máx %.3f)",
	         c.uiGpuFrames, d[GpuTimer::kDrop_Late], d[GpuTimer::kDrop_Disjoint], d[GpuTimer::kDrop_Repeat],
	         d[GpuTimer::kDrop_Error], cSegs, uiFull, uiFull ? c.dGpuTotalMs / uiFull : 0.0, c.fGpuMaxTotalMs);
}

void FlushIfDue(uint32_t auiFrame) {
	if (uiStartFrame == 0 || auiFrame < uiStartFrame) {
		uiStartFrame = auiFrame;
		kCounters    = {};
		return;
	}
	uint32_t uiFrames = auiFrame - uiStartFrame;
	if (uiFrames < kInterval)
		return;

	if (Settings::bFrameStats.Bool()) {
		const Counters& c = kCounters;
		_MESSAGE("[stats] frames %u | hook %u (atlas %u, trava %u, câmera principal %u, outra %u, frames com >1 chamada %u)"
		         " | efeito %u (proj. de tela no Render %u) | IsActive %u (true %u) | proj _11 %.4f _22 %.4f -> FOV h %.1f v %.1f",
		         uiFrames, c.uiHookCalls, c.uiHookDrew, c.uiHookBlocked, c.uiHookMainCamera, c.uiHookOtherCamera,
		         c.uiHookMultiPerFrame, c.uiEffectRenders, c.uiEffectOrthoInRender, c.uiIsActiveCalls, c.uiIsActiveTrue,
		         c.fProj11, c.fProj22, FovDeg(c.fProj11), FovDeg(c.fProj22));
	}
	if (Settings::bFrameStats.Bool() && kCounters.uiShadowFrames) {
		const Counters& c = kCounters;
		const double n = double(c.uiShadowValid ? c.uiShadowValid : 1);
		const ShadowFrame& f = c.kLast;
		_MESSAGE("[sombra] válidos %u/%u | médias: células %.1f, refs %.0f (fora %.0f), nós %.0f, pequenos %.0f,"
		         " geometrias %.0f, desenhadas %.0f (máx %u) | descartes: sem buffer %.0f, skinned %.0f, alpha %.0f,"
		         " shader %.0f, flags %.0f, explodidos %.0f, árvore sem dados %.0f",
		         c.uiShadowValid, c.uiShadowFrames, c.ullCells / n, c.ullRefs / n, c.ullRefsCulled / n, c.ullNodes / n,
		         c.ullSmall / n, c.ullGeometry / n, c.ullDrawn / n, c.uiMaxDrawn,
		         c.ullRejected[0] / n, c.ullRejected[1] / n, c.ullRejected[2] / n, c.ullRejected[3] / n,
		         c.ullRejected[4] / n, c.ullRejected[5] / n, c.ullRejected[6] / n);
		_MESSAGE("[sombra] cascatas redesenhadas %.2f por frame (0: %u, 1: %u, 2: %u, 3: %u), redesenhos completos %u"
		         " | buffers ligados %.0f por frame, binds pulados %.0f (%.0f %%)",
		         double(c.uiCascadesDrawn) / n, c.uiCascadeUpdates[0], c.uiCascadeUpdates[1], c.uiCascadeUpdates[2],
		         c.uiCascadeUpdates[3], c.uiFullRedraws, double(c.ullBinds) / n, double(c.ullSkippedBinds) / n,
		         c.ullBinds ? 100.0 * double(c.ullSkippedBinds) / double(c.ullBinds) : 0.0);
		_MESSAGE("[sombra] alpha test %.0f, terreno %.0f, LOD terreno %.0f, LOD objetos %.0f, atores %.1f (skinned %.0f), troncos %.0f, folhas %.0f | por cascata (média por redesenho): %.0f / %.0f / %.0f / %.0f | CPU ms: travessia %.2f (máx %.2f), atlas %.2f (máx %.2f)",
		         c.ullAlphaTested / n, c.ullLand / n, c.ullLodPath[6] / n, c.ullLodObjPath[6] / n, c.ullActors / n, c.ullSkinned / n, c.ullBranches / n, c.ullLeaves / n, PerRedraw(c, 0), PerRedraw(c, 1), PerRedraw(c, 2), PerRedraw(c, 3),
		         c.dWalkMs / n, c.fMaxWalkMs, c.dDrawMs / n, c.fMaxDrawMs);
		const uint64_t* l = c.ullLandPath;
		const uint64_t* r = c.ullLandRejected;
		_MESSAGE("[terreno] médias: células %.1f (sem raiz %.1f, poucos filhos %.1f, sem nó do terreno %.1f, culled %.1f,"
		         " fora das caixas %.1f, percorridas %.1f) | nós %.1f, geometrias %.1f | podados: culled %.1f, caixas %.1f,"
		         " fade %.1f | descartes: sem buffer %.1f, skinned %.1f, alpha %.1f, shader %.1f, flags %.1f, explodidos %.1f",
		         l[0] / n, l[1] / n, l[2] / n, l[3] / n, l[4] / n, l[5] / n, l[6] / n, l[7] / n, l[8] / n, l[9] / n,
		         l[10] / n, l[11] / n, r[0] / n, r[1] / n, r[2] / n, r[3] / n, r[4] / n, r[5] / n);
		const uint64_t* o  = c.ullLodPath;
		const uint64_t* ro = c.ullLodRejected;
		_MESSAGE("[lod] médias: raiz nula %.2f, inválida %.2f, culled %.2f, percorrida %.2f | nós %.1f, geometrias %.1f, aceitas %.1f |"
		         " bound degenerado %.1f | podados: culled %.1f, caixas %.1f, fade %.1f | descartes: sem buffer %.1f,"
		         " skinned %.1f, shader %.1f, explodidos %.1f | drop %.1f, área carregada relativa (%.0f, %.0f) ± (%.0f, %.0f)",
		         o[0] / n, o[1] / n, o[2] / n, o[3] / n, o[4] / n, o[5] / n, o[6] / n, o[7] / n, o[8] / n, o[9] / n, o[10] / n,
		         ro[0] / n, ro[1] / n, ro[3] / n, ro[5] / n, f.fLodLandDrop, f.fLoadedRange[0], f.fLoadedRange[1],
		         f.fLoadedRange[2], f.fLoadedRange[3]);
		const uint64_t* ob  = c.ullLodObjPath;
		const uint64_t* rb = c.ullLodObjRejected;
		_MESSAGE("[lod obj] médias: raiz nula %.2f, inválida %.2f, culled %.2f, percorrida %.2f | nós %.1f, geometrias %.1f,"
		         " aceitas %.1f | bound degenerado %.1f | podados: carregadas %.1f, culled %.1f, caixas/pequenos %.1f, fade %.1f |"
		         " descartes: sem buffer %.1f, skinned %.1f, alpha %.1f, shader %.1f, flags %.1f, explodidos %.1f",
		         ob[0] / n, ob[1] / n, ob[2] / n, ob[3] / n, ob[4] / n, ob[5] / n, ob[6] / n, ob[7] / n, ob[11] / n, ob[8] / n,
		         ob[9] / n, ob[10] / n, rb[0] / n, rb[1] / n, rb[2] / n, rb[3] / n, rb[4] / n, rb[5] / n);
		_MESSAGE("[sol] %s real (%.3f, %.3f, %.3f) -> usada (%.3f, %.3f, %.3f) | dayLight %.2f fade %.2f horizonte %.2f força %.2f | céu (%.2f, %.2f, %.2f)"
		         " | névoa %.0f-%.0f pot %.2f | FOV ×%.2f | raios %.0f / %.0f / %.0f / %.0f | texels %.2f / %.2f / %.2f / %.2f",
		         f.bMoon ? "lua" : "sol", f.kRawSunDir.x, f.kRawSunDir.y, f.kRawSunDir.z,
		         f.kSunDir.x, f.kSunDir.y, f.kSunDir.z, f.fDayLight, f.fFade, f.fHorizonFade, f.fStrength,
		         f.kSkyColor.r, f.kSkyColor.g, f.kSkyColor.b, f.fFogStart, f.fFogEnd, f.fFogPower, f.fFovFactor, f.kCascades[0].fRadius,
		         f.kCascades[1].fRadius, f.kCascades[2].fRadius, f.kCascades[3].fRadius, f.kCascades[0].fTexelWorld,
		         f.kCascades[1].fTexelWorld, f.kCascades[2].fTexelWorld, f.kCascades[3].fTexelWorld);
	}
	if (Settings::bFrameStats.Bool())
		LogGpu(kCounters);
	uiStartFrame = auiFrame;
	kCounters    = {};
}

} // namespace

uint32_t CurrentFrameID() {
	NiDX9Renderer* pRenderer = NiDX9Renderer::GetSingleton();
	return pRenderer ? pRenderer->m_uiFrameID : 0;
}

void OnHook(bool abDrewAtlas, bool abBlockedByLock, bool abMainCamera) {
	uint32_t uiFrame = CurrentFrameID();
	FlushIfDue(uiFrame);

	if (uiFrame == uiLastHookFrame) {
		if (++uiHookThisFrame == 2)
			kCounters.uiHookMultiPerFrame++;
	}
	else {
		uiLastHookFrame = uiFrame;
		uiHookThisFrame = 1;
	}

	kCounters.uiHookCalls++;
	kCounters.uiHookDrew        += abDrewAtlas;
	kCounters.uiHookBlocked     += abBlockedByLock;
	kCounters.uiHookMainCamera  += abMainCamera;
	kCounters.uiHookOtherCamera += !abMainCamera;
}

void OnEffectRender(const _D3DMATRIX& arProj, const _D3DMATRIX& arView, const NiPoint3& arViewCamPos,
                    NiCamera* apCamera, bool abRenderPerspective) {
	kCounters.uiEffectRenders++;
	kCounters.uiEffectOrthoInRender += !abRenderPerspective;
	kCounters.fProj11 = arProj._11;
	kCounters.fProj22 = arProj._22;

	if (!bLoggedView && Settings::bFrameStats.Bool()) {
		bLoggedView = true;
		const NiPoint3 kPos = apCamera ? apCamera->m_kWorld.m_Translate : NiPoint3{};
		_MESSAGE("[stats] primeira chamada do efeito (proj. do mundo no Render: %s): view _41 %.2f _42 %.2f _43 %.2f | câmera usada (%.2f, %.2f, %.2f)"
		         " | NiCamera (%.2f, %.2f, %.2f) | proj _33 %.6f _43 %.4f _34 %.1f _44 %.1f",
		         abRenderPerspective ? "sim" : "não, usada a do IsActive",
		         arView._41, arView._42, arView._43, arViewCamPos.x, arViewCamPos.y, arViewCamPos.z,
		         kPos.x, kPos.y, kPos.z, arProj._33, arProj._43, arProj._34, arProj._44);
	}
}

void OnShadow(const ShadowFrame& arFrame, const CasterWalk::Stats& arStats, uint32_t auiDrawn, float afWalkMs,
              float afDrawMs, uint32_t auiUpdateMask, bool abFull, uint32_t auiBinds, uint32_t auiSkippedBinds) {
	Counters& c = kCounters;
	c.uiShadowFrames++;
	c.kLast = arFrame;
	if (!arFrame.bValid)
		return;
	c.uiShadowValid++;
	c.uiFullRedraws   += abFull;
	c.ullBinds        += auiBinds;
	c.ullSkippedBinds += auiSkippedBinds;
	for (uint32_t i = 0; i < kCascadeCount; i++) {
		const bool bDrawn = (auiUpdateMask >> i) & 1u;
		c.uiCascadesDrawn     += bDrawn;
		c.uiCascadeUpdates[i] += bDrawn;
	}
	c.ullCells      += arStats.uiCells;
	c.ullRefs       += arStats.uiRefs;
	c.ullRefsCulled += arStats.uiRefsCulled;
	c.ullNodes      += arStats.uiNodes;
	c.ullSmall      += arStats.uiSmall;
	c.ullGeometry   += arStats.uiGeometry;
	c.ullDrawn      += auiDrawn;
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullRejected[i] += arStats.uiRejected[i];
	for (uint32_t i = 0; i < kCascadeCount; i++)
		c.ullPerCascade[i] += arStats.uiPerCascade[i];
	static_assert(sizeof(CasterWalk::LandStats) == sizeof(uint32_t) * (12 + CasterWalk::kReject_Count));
	uint32_t pLand[12];
	memcpy(pLand, &arStats.kLand, sizeof(pLand));
	for (uint32_t i = 0; i < 12; i++)
		c.ullLandPath[i] += pLand[i];
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullLandRejected[i] += arStats.kLand.uiRejected[i];
	static_assert(sizeof(CasterWalk::LodStats) == sizeof(uint32_t) * (CasterWalk::kLodPathCount + CasterWalk::kReject_Count));
	uint32_t pLod[CasterWalk::kLodPathCount];
	memcpy(pLod, &arStats.kLod, sizeof(pLod));
	for (uint32_t i = 0; i < CasterWalk::kLodPathCount; i++)
		c.ullLodPath[i] += pLod[i];
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullLodRejected[i] += arStats.kLod.uiRejected[i];
	memcpy(pLod, &arStats.kLodObj, sizeof(pLod));
	for (uint32_t i = 0; i < CasterWalk::kLodPathCount; i++)
		c.ullLodObjPath[i] += pLod[i];
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullLodObjRejected[i] += arStats.kLodObj.uiRejected[i];
	c.ullAlphaTested += arStats.uiAlphaTested;
	c.ullLand        += arStats.uiLand;
	c.ullSkinned     += arStats.uiSkinned;
	c.ullActors      += arStats.uiActors;
	c.ullBranches    += arStats.uiBranches;
	c.ullLeaves      += arStats.uiLeaves;
	c.dWalkMs   += afWalkMs;
	c.dDrawMs   += afDrawMs;
	c.fMaxWalkMs = fmaxf(c.fMaxWalkMs, afWalkMs);
	c.fMaxDrawMs = fmaxf(c.fMaxDrawMs, afDrawMs);
	if (auiDrawn > c.uiMaxDrawn)
		c.uiMaxDrawn = auiDrawn;
}

void OnGpu(const float* afMs) {
	Counters& c = kCounters;
	float fTotal = 0.0f;
	bool  bAny   = false;
	for (uint32_t i = 0; i < GpuTimer::kSeg_Count; i++) {
		if (!(afMs[i] >= 0.0f))
			continue;
		c.uiGpuSegFrames[i]++;
		c.dGpuMs[i]    += afMs[i];
		c.fGpuMaxMs[i]  = fmaxf(c.fGpuMaxMs[i], afMs[i]);
		fTotal         += afMs[i];
		bAny            = true;
	}
	if (!bAny)
		return;
	c.uiGpuFrames++;
	if (afMs[GpuTimer::kSeg_Atlas] >= 0.0f && afMs[GpuTimer::kSeg_Apply] >= 0.0f) {
		c.uiGpuFullFrames++;
		c.dGpuTotalMs   += fTotal;
		c.fGpuMaxTotalMs = fmaxf(c.fGpuMaxTotalMs, fTotal);
	}
}

void OnGpuDrop(uint32_t auiReason) {
	if (auiReason < GpuTimer::kDrop_Count)
		kCounters.uiGpuDrops[auiReason]++;
}

void OnEffectIsActive(bool abActive) {
	kCounters.uiIsActiveCalls++;
	kCounters.uiIsActiveTrue += abActive;
}

} // namespace FrameStats
