#include "FrameStats.hpp"

#include "Settings.hpp"

#include "Gamebryo/NiCamera.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

#include <cmath>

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
};

Counters kCounters       = {};
uint32_t uiStartFrame    = 0;
uint32_t uiLastHookFrame = UINT32_MAX;
uint32_t uiHookThisFrame = 0;
bool     bLoggedView     = false;

float FovDeg(float afProjScale) {
	return afProjScale > 0.0f ? 2.0f * atanf(1.0f / afProjScale) * 57.2957795f : 0.0f;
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

void OnEffectIsActive(bool abActive) {
	kCounters.uiIsActiveCalls++;
	kCounters.uiIsActiveTrue += abActive;
}

} // namespace FrameStats
