#include "ShadowMaps.hpp"

#include "Cascades.hpp"
#include "CasterDraw.hpp"
#include "CasterWalk.hpp"
#include "FrameStats.hpp"
#include "GpuTimer.hpp"
#include "FullscreenPass.hpp"
#include "Settings.hpp"
#include "ShadowFrame.hpp"
#include "StaticCache.hpp"
#include "StaticProbe.hpp"
#include "Sun.hpp"
#include "Game/World.hpp"

#include "Bethesda/BSRenderState.hpp"
#include "Bethesda/BSShaderManager.hpp"
#include "Bethesda/TESMain.hpp"
#include "Gamebryo/NiCamera.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

#include <cmath>
#include <vector>

ShadowFrame g_kShadowFrame;

namespace ShadowMaps {

namespace {

// TESMain::DrawWorld chama TESMain::DrawWorld_UpdateOffscreenBuffers (0x00871290) neste ponto.
// O original é __thiscall sem argumentos na pilha (o VS o declara como __fastcall(this, edx)).
constexpr uint32_t kHookSite       = 0x00870C3C;
constexpr uint32_t kExpectedTarget = 0x00871290;

uint32_t           uiCascadeRes     = 2048;
uint32_t           uiAtlasSize      = 4096;  // 2×2 cascatas
IDirect3DTexture9* pAtlas           = nullptr;
IDirect3DSurface9* pAtlasSurface    = nullptr;
IDirect3DSurface9* pAtlasDepth      = nullptr;
uint32_t           uiOrigTarget     = 0;
uint32_t           uiLastAtlasFrame = UINT32_MAX;
bool               bLoggedFirstDraw = false;
uint32_t           uiAtlasTick      = 0;  // frames com atlas desenhado: agenda das cascatas de longe (D39)
bool               bSkippedCasters  = false;  // iVSDebugSkip bit 1 no último atlas: quadrantes só limpos

constexpr uint32_t kAllCascades = (1u << kCascadeCount) - 1;
constexpr uint32_t kNearCascades = 0x1;  // cascata 0: sempre redesenhada
// Cascata de longe velha demais: o centro da esfera andou mais que esta fração do raio (câmera andou ou
// girou) ou o raio mudou mais de 1 % (distância, λ, FOV, zoom).
constexpr float    kStaleShift  = 0.1f;
constexpr float    kStaleRadius = 0.01f;
// Sol que mudou mais que isto desde o último frame (esperar, pular a hora): redesenho completo.
constexpr float    kSunJumpCos  = 0.99985f;  // cos 1°
// Cascata guardada desenhada com um sol mais distante que isto do atual: velha (glide, timescale alto).
constexpr float    kStaleSunCos = 0.99996f;  // cos 0,5°
// Camada estática (v0.2, passo 5): vive mais que uma cascata guardada, então o limite do sol é menor.
constexpr float    kLayerSunCos = 0.9999905f;  // cos 0,25°

CasterWalk::CasterLists kCasters;
CasterWalk::CasterLists kLayerCasters;  // estáticos das camadas redesenhadas (v0.2, passo 5)

// Tempo de CPU em ms entre dois QueryPerformanceCounter.
float ElapsedMs(const LARGE_INTEGER& arStart, const LARGE_INTEGER& arEnd) {
	static LARGE_INTEGER kFreq = {};
	if (!kFreq.QuadPart)
		QueryPerformanceFrequency(&kFreq);
	return float(double(arEnd.QuadPart - arStart.QuadPart) * 1000.0 / double(kFreq.QuadPart));
}

void ReleaseResources() {
	StaticCache::Release();
	if (pAtlasSurface) { pAtlasSurface->Release(); pAtlasSurface = nullptr; }
	if (pAtlas)        { pAtlas->Release();        pAtlas        = nullptr; }
	if (pAtlasDepth)   { pAtlasDepth->Release();   pAtlasDepth   = nullptr; }
	g_kShadowFrame.bValid = false;
	StaticProbe::Invalidate();
}

bool CreateResources() {
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
	HRESULT hr = pDevice->CreateTexture(uiAtlasSize, uiAtlasSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F,
	                                    D3DPOOL_DEFAULT, &pAtlas, nullptr);
	if (SUCCEEDED(hr))
		hr = pAtlas->GetSurfaceLevel(0, &pAtlasSurface);
	if (SUCCEEDED(hr))
		hr = pDevice->CreateDepthStencilSurface(uiAtlasSize, uiAtlasSize, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0,
		                                        FALSE, &pAtlasDepth, nullptr);
	if (FAILED(hr)) {
		_MESSAGE("ERRO: não foi possível criar o atlas %ux%u (hr 0x%08X).", uiAtlasSize, uiAtlasSize, hr);
		ReleaseResources();
		return false;
	}
	_MESSAGE("Atlas criado: %ux%u R32F + D24S8 (%p, %p)", uiAtlasSize, uiAtlasSize, pAtlas, pAtlasDepth);
	return true;
}

// Cria o atlas com auiRes por cascata ou, se falhar, 1024 a menos por vez, até 1024 (só valores que o
// CascadeRes() aceita). Se ficou menor que o pedido, grava a resolução obtida na opção e no INI: assim o
// próximo boot não repete a falha.
bool CreateWithFallback(uint32_t auiRes) {
	for (uint32_t uiRes = auiRes; uiRes >= 1024; uiRes -= 1024) {
		uiCascadeRes = uiRes;
		uiAtlasSize  = 2 * uiRes;
		if (CreateResources()) {
			if (uiRes != auiRes) {
				_MESSAGE("Aviso: atlas de %u por cascata não criado; usando %u (gravado no INI).", auiRes, uiRes);
				Settings::WriteCascadeRes(uiRes);
			}
			return true;
		}
	}
	uiCascadeRes = auiRes;  // nada criado: o hook fica sem atlas até o próximo reset do device
	uiAtlasSize  = 2 * auiRes;
	return false;
}

// Resolução mudou (iVSCascadeRes ou preset): recria o atlas antes de qualquer estado salvo no frame.
void ResizeIfNeeded() {
	const uint32_t uiWanted = Settings::CascadeRes();
	if (uiWanted == uiCascadeRes)
		return;
	_MESSAGE("Resolução do atlas: %u -> %u por cascata.", uiCascadeRes, uiWanted);
	ReleaseResources();
	uiLastAtlasFrame = UINT32_MAX;
	if (!CreateWithFallback(uiWanted))
		_MESSAGE("ERRO: nenhum atlas criado (%u a 1024); sem sombra até o próximo reset do device.", uiWanted);
}

bool IsMainCamera() {
	SceneGraph* pWorld = TESMain::GetWorldSceneGraph();
	NiCamera*   pCurrent = BSShaderManager::pCamera;
	return pWorld && pCurrent && pWorld->GetCamera() == pCurrent;
}

// Lote de uma cascata: viewproj levada da câmera da cascata (congelada, com o cache) para a do frame, em que o
// CasterDraw monta o world: p relativo à cascata = p relativo ao frame + (câmera do frame − câmera da cascata).
// Sem cache (cascata nova) a translação é zero.
void MakeBatch(const ShadowFrame& arFrame, uint32_t i, const std::vector<CasterWalk::Caster>& arCasters,
               D3DXMATRIX& arViewProj, CasterDraw::Batch& arBatch) {
	const ShadowCascade& c = arFrame.kCascades[i];
	D3DXMATRIX kShift;
	D3DXMatrixTranslation(&kShift, arFrame.kCamPos.x - c.kCamPos.x, arFrame.kCamPos.y - c.kCamPos.y,
	                      arFrame.kCamPos.z - c.kCamPos.z);
	arViewProj        = kShift * c.kViewProj;
	arBatch.pCasters  = &arCasters;
	arBatch.pViewProj = &arViewProj;
	arBatch.kViewport = { (i % 2) * uiCascadeRes, (i / 2) * uiCascadeRes, uiCascadeRes, uiCascadeRes, 0.0f, 1.0f };
}

// Liga o atlas, limpa em branco (= longe) os quadrantes de auiMask, desenha neles as cascatas e restaura
// tudo: RTs 0-3 (o Clear limpa todos os RTs ligados), depth-stencil, viewport, scissor e máscara de cor.
// Sem sombra (arFrame.bValid false), limpa o atlas inteiro e não desenha. Os quadrantes fora de auiMask
// ficam com o desenho de um frame anterior (D39).
// Com o cache (abCache, v0.2 passo 5): antes, as camadas de auiLayers são redesenhadas no cache (estáticos, com
// o depth do atlas); depois da limpeza, os quadrantes com camada em auiMask recebem a cópia dela (cor e depth), e
// o CasterDraw desenha por cima o que a travessia deixou no atlas (dinâmicos nessas cascatas, tudo na 0).
uint32_t DrawAtlas(const ShadowFrame& arFrame, uint32_t auiMask, uint32_t auiLayers, bool abCache,
                   FrameStats::AtlasInfo& arInfo) {
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();

	IDirect3DSurface9* pOldRT[4] = {};
	IDirect3DSurface9* pOldDepth = nullptr;
	D3DVIEWPORT9       kOldViewport;
	DWORD              dwOldScissor = 0, dwOldColorWrite = 0;

	for (DWORD i = 0; i < 4; i++)
		pDevice->GetRenderTarget(i, &pOldRT[i]);  // falha (nullptr) nos slots vazios
	pDevice->GetDepthStencilSurface(&pOldDepth);
	pDevice->GetViewport(&kOldViewport);
	RECT kOldScissorRect;  // SetRenderTarget reseta viewport e scissor
	pDevice->GetScissorRect(&kOldScissorRect);
	pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &dwOldScissor);
	pDevice->GetRenderState(D3DRS_COLORWRITEENABLE, &dwOldColorWrite);

	for (DWORD i = 1; i < 4; i++)
		if (pOldRT[i])
			pDevice->SetRenderTarget(i, nullptr);
	BSRenderState::SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE, BSRSL_NONE);
	BSRenderState::SetRenderState(D3DRS_COLORWRITEENABLE, 0xF, BSRSL_NONE);

	constexpr DWORD kClearFlags = D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL;
	const uint32_t  uiMask      = arFrame.bValid ? (auiMask & kAllCascades) : kAllCascades;
	const bool      bDraw       = arFrame.bValid && !Settings::Skip(Settings::kSkip_Casters) && CasterDraw::HasShaders();
	// Retângulos dos quadrantes de uma máscara.
	auto Rects = [](uint32_t auiQuads, D3DRECT (&arRects)[kCascadeCount]) {
		uint32_t n = 0;
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			if (!(auiQuads & (1u << i)))
				continue;
			const LONG x = LONG((i % 2) * uiCascadeRes), y = LONG((i / 2) * uiCascadeRes);
			arRects[n++] = { x, y, x + LONG(uiCascadeRes), y + LONG(uiCascadeRes) };
		}
		return n;
	};

	// 1) Camadas estáticas redesenhadas no cache (o depth do atlas serve de rascunho: os quadrantes delas são
	// limpos de novo abaixo, antes da cópia).
	uint32_t uiDrawn = 0;
	// Só estas contam como desenhadas (arInfo.uiLayerMask -> StaticCache::OnLayersDrawn).
	const uint32_t uiLayers = abCache && bDraw ? (auiLayers & uiMask & StaticCache::kLayerMask) : 0;
	arInfo.uiLayerMask = uiLayers;
	if (uiLayers) {
		LARGE_INTEGER kL0, kL1;
		QueryPerformanceCounter(&kL0);
		GpuTimer::Begin(GpuTimer::kSeg_AtlasLayer);
		pDevice->SetRenderTarget(0, StaticCache::Surface());
		pDevice->SetDepthStencilSurface(pAtlasDepth);
		D3DRECT kRects[kCascadeCount];
		pDevice->Clear(Rects(uiLayers, kRects), kRects, kClearFlags, 0xFFFFFFFF, 1.0f, 0);
		CasterDraw::Batch kBatches[kCascadeCount];
		D3DXMATRIX        kViewProj[kCascadeCount];
		uint32_t          uiBatches = 0;
		for (uint32_t i = 0; i < kCascadeCount; i++)
			if (uiLayers & (1u << i)) {
				MakeBatch(arFrame, i, kLayerCasters[i], kViewProj[uiBatches], kBatches[uiBatches]);
				uiBatches++;
			}
		CasterDraw::DrawStats kLayerStats;
		arInfo.uiLayerDraws = CasterDraw::Draw(kBatches, uiBatches, arFrame, kLayerStats, false);
		uiDrawn += arInfo.uiLayerDraws;
		GpuTimer::End(GpuTimer::kSeg_AtlasLayer);
		QueryPerformanceCounter(&kL1);
		arInfo.fLayerCpuMs = ElapsedMs(kL0, kL1);
	}

	pDevice->SetRenderTarget(0, pAtlasSurface);
	pDevice->SetDepthStencilSurface(pAtlasDepth);
	D3DVIEWPORT9 kViewport = { 0, 0, uiAtlasSize, uiAtlasSize, 0.0f, 1.0f };
	pDevice->SetViewport(&kViewport);

	LARGE_INTEGER kClear0, kClear1;
	QueryPerformanceCounter(&kClear0);
	if (arFrame.bValid)
		GpuTimer::Begin(GpuTimer::kSeg_AtlasClear);
	if (uiMask == kAllCascades) {
		pDevice->Clear(0, nullptr, kClearFlags, 0xFFFFFFFF, 1.0f, 0);
	}
	else {
		D3DRECT kRects[kCascadeCount];
		if (const uint32_t uiRects = Rects(uiMask, kRects))
			pDevice->Clear(uiRects, kRects, kClearFlags, 0xFFFFFFFF, 1.0f, 0);
	}
	if (arFrame.bValid)
		GpuTimer::End(GpuTimer::kSeg_AtlasClear);
	QueryPerformanceCounter(&kClear1);
	arInfo.fClearCpuMs = ElapsedMs(kClear0, kClear1);

	// 2) Cópia das camadas para os quadrantes recompostos.
	if (abCache && bDraw) {
		arInfo.uiCopyMask = uiMask & StaticCache::kLayerMask;
		LARGE_INTEGER kC0, kC1;
		QueryPerformanceCounter(&kC0);
		StaticCache::Copy(arInfo.uiCopyMask, uiCascadeRes, uiAtlasSize);
		QueryPerformanceCounter(&kC1);
		arInfo.fCopyCpuMs     = ElapsedMs(kC0, kC1);
		arInfo.uiAvoidedDraws = StaticCache::AvoidedDraws(arInfo.uiCopyMask, uiLayers);
	}

	// 3) Casters do atlas.
	if (bDraw) {
		CasterDraw::Batch kBatches[kCascadeCount];
		D3DXMATRIX        kViewProj[kCascadeCount];
		uint32_t          uiBatches = 0;
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			if (!(uiMask & (1u << i)))
				continue;
			MakeBatch(arFrame, i, kCasters[i], kViewProj[uiBatches], kBatches[uiBatches]);
			uiBatches++;
		}
		if (uiBatches) {
			CasterDraw::DrawStats kDrawStats;
			uiDrawn += CasterDraw::Draw(kBatches, uiBatches, arFrame, kDrawStats);
			static_assert(CasterDraw::kPass_Count == FrameStats::kAtlasPasses);
			for (uint32_t p = 0; p < CasterDraw::kPass_Count; p++) {
				arInfo.uiPassDraws[p] = kDrawStats.uiDraws[p];
				arInfo.fPassCpuMs[p]  = kDrawStats.fCpuMs[p];
			}
			arInfo.uiPalettes    = kDrawStats.uiPalettes;
			arInfo.fPaletteCpuMs = kDrawStats.fPaletteCpuMs;
		}
	}

	BSRenderState::SetRenderState(D3DRS_COLORWRITEENABLE, dwOldColorWrite, BSRSL_NONE);
	BSRenderState::SetRenderState(D3DRS_SCISSORTESTENABLE, dwOldScissor, BSRSL_NONE);
	for (DWORD i = 0; i < 4; i++) {
		if (i == 0 || pOldRT[i])
			pDevice->SetRenderTarget(i, pOldRT[i]);
		if (pOldRT[i])
			pOldRT[i]->Release();
	}
	pDevice->SetDepthStencilSurface(pOldDepth);
	if (pOldDepth)
		pOldDepth->Release();
	pDevice->SetViewport(&kOldViewport);
	pDevice->SetScissorRect(&kOldScissorRect);

	if (!bLoggedFirstDraw && arFrame.bValid) {
		bLoggedFirstDraw = true;
		_MESSAGE("Primeiro atlas com sombra (frame %u): %u desenhos, sol (%.3f, %.3f, %.3f), câmera (%.1f, %.1f, %.1f),"
		         " FOV ×%.2f.", FrameStats::CurrentFrameID(), uiDrawn, arFrame.kSunDir.x, arFrame.kSunDir.y,
		         arFrame.kSunDir.z, arFrame.kCamPos.x, arFrame.kCamPos.y, arFrame.kCamPos.z, arFrame.fFovFactor);
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			const ShadowCascade& c = arFrame.kCascades[i];
			_MESSAGE("  cascata %u: fatia %.0f-%.0f, raio %.1f, texel %.2f, %u casters (+%u na camada)", i, c.fSliceNear,
			         c.fSliceFar, c.fRadius, c.fTexelWorld, uint32_t(kCasters[i].size()), uint32_t(kLayerCasters[i].size()));
		}
	}
	return uiDrawn;
}

// Área carregada (relativa à câmera das cascatas, meia-extensão − 15) e drop do LOD de terreno, como o
// VS (core/RenderPass.cpp:714-723). Valor não finito ou extensão não positiva = sem drop.
void ReadLodLand(ShadowFrame& arFrame) {
	const float* pRange = World::LoadedRange();
	const float  fDrop  = World::LodLandDrop();
	float fRange[4] = { pRange[0] - arFrame.kCamPos.x, pRange[1] - arFrame.kCamPos.y, pRange[2] - 15.0f, pRange[3] - 15.0f };
	bool bOk = std::isfinite(fDrop);
	for (float f : fRange)
		bOk = bOk && std::isfinite(f);
	if (!bOk || fRange[2] <= 0.0f || fRange[3] <= 0.0f) {
		fRange[2] = fRange[3] = 0.0f;
		arFrame.fLodLandDrop = 0.0f;
	}
	else {
		arFrame.fLodLandDrop = fDrop;
	}
	for (int i = 0; i < 4; i++)
		arFrame.fLoadedRange[i] = fRange[i];
}

// Sol e cascatas. Retorna false se não há sombra a desenhar neste frame.
bool PrepareFrame(ShadowFrame& arFrame) {
	if (!SunLight::Update(arFrame))
		return false;

	// Noite fechada ou sol no horizonte: nada a desenhar.
	const float fVisible = arFrame.fStrength * (1.0f - fmaxf(arFrame.fFade, arFrame.fHorizonFade));
	if (fVisible < 0.01f)
		return false;

	SceneGraph* pWorld  = TESMain::GetWorldSceneGraph();
	NiCamera*   pCamera = pWorld ? pWorld->GetCamera() : nullptr;
	const float fFov    = pWorld ? pWorld->fCurrentFOV : 0.0f;
	if (!Cascades::Compute(pCamera, fFov, Settings::fDistance.Float(), Settings::fCascadeLambda.Float(),
	                       Settings::fNearCascade.Float(), Settings::uCascadeCenter.UInt() != 0, uiCascadeRes, arFrame))
		return false;

	ReadLodLand(arFrame);
	return true;
}

// A cascata guardada (arOld, desenhada num frame anterior) ainda serve no lugar da nova? kStale_None = serve;
// senão, o motivo (v0.2, passo 1). Centro andou: deslocamento se a câmera sozinha andou mais que o limite,
// giro se não. Com a esfera centrada na câmera (iVSCascadeCenter 1, passo 3) o centro anda só com a câmera,
// e o giro deixa de existir como motivo; trocar a opção ao vivo também cai aqui (o centro salta).
FrameStats::StaleReason IsStale(const ShadowCascade& arOld, const ShadowCascade& arNew, float afSunCos = kStaleSunCos) {
	if (!(arOld.fRadius > 0.0f) || fabsf(arNew.fRadius - arOld.fRadius) > kStaleRadius * arNew.fRadius)
		return FrameStats::kStale_Radius;
	const float fSunDot = arNew.kSunDir.x * arOld.kSunDir.x + arNew.kSunDir.y * arOld.kSunDir.y +
	                      arNew.kSunDir.z * arOld.kSunDir.z;
	if (!(fSunDot >= afSunCos))
		return FrameStats::kStale_Sun;
	// Centros no mundo: relativo à câmera + câmera.
	const float dx = (arNew.fCenter[0] + arNew.kCamPos.x) - (arOld.fCenter[0] + arOld.kCamPos.x);
	const float dy = (arNew.fCenter[1] + arNew.kCamPos.y) - (arOld.fCenter[1] + arOld.kCamPos.y);
	const float dz = (arNew.fCenter[2] + arNew.kCamPos.z) - (arOld.fCenter[2] + arOld.kCamPos.z);
	const float fShift = kStaleShift * arNew.fRadius;
	if (dx * dx + dy * dy + dz * dz <= fShift * fShift)
		return FrameStats::kStale_None;  // NaN cai abaixo: velha
	const float cx = arNew.kCamPos.x - arOld.kCamPos.x, cy = arNew.kCamPos.y - arOld.kCamPos.y,
	            cz = arNew.kCamPos.z - arOld.kCamPos.z;
	return cx * cx + cy * cy + cz * cz <= fShift * fShift ? FrameStats::kStale_Turn : FrameStats::kStale_Move;
}

// Cascatas a redesenhar neste frame (D39, D41). A 0 sempre; a 1 a cada iVSMidCascadeInterval frames (nos
// ticks ímpares, com 2); a 2 e a 3 alternadas a cada iVSFarCascadeInterval frames (ticks 0 e N/2). Com 4 e 2,
// os frames ficam {0,2} {0,1} {0,3} {0,1}: uma cascata grande além da 0 por frame. Qualquer uma entra antes
// da vez se a guardada não serve mais. Todas quando não há um atlas
// anterior contínuo: sem sombra no frame anterior, atlas recriado, buraco de frames (load) ou salto do sol.
// Redesenho completo (todas as cascatas) neste frame? FrameStats::kFull_None = não.
uint8_t FullReason(const ShadowFrame& arNew, uint32_t auiFrame) {
	const ShadowFrame& kOld = g_kShadowFrame;
	const float fSunDot = arNew.kSunDir.x * kOld.kSunDir.x + arNew.kSunDir.y * kOld.kSunDir.y +
	                      arNew.kSunDir.z * kOld.kSunDir.z;
	const bool bSkip = Settings::Skip(Settings::kSkip_Casters);
	uint8_t ucFull = FrameStats::kFull_None;
	if (!kOld.bValid || uiLastAtlasFrame == UINT32_MAX)
		ucFull = FrameStats::kFull_NoPrevious;
	else if (auiFrame != uiLastAtlasFrame + 1)
		ucFull = FrameStats::kFull_Gap;
	else if (kOld.uiCascadeRes != arNew.uiCascadeRes)
		ucFull = FrameStats::kFull_Resolution;
	else if (!(fSunDot >= kSunJumpCos))
		ucFull = FrameStats::kFull_SunJump;
	else if (bSkip || bSkippedCasters)
		ucFull = FrameStats::kFull_Skip;
	bSkippedCasters = bSkip;
	return ucFull;
}

// Cascatas da agenda deste frame (D39, D41).
uint32_t ScheduledMask() {
	const uint32_t uiInterval = Settings::FarCascadeInterval();
	const uint32_t uiPhase    = uiAtlasTick % uiInterval;
	uint32_t uiMask = kNearCascades;
	if (Settings::MidCascadeInterval() == 1 || (uiAtlasTick & 1u))
		uiMask |= 1u << 1;
	if (uiPhase == 0)
		uiMask |= 1u << 2;
	if (uiPhase == uiInterval / 2)
		uiMask |= 1u << 3;
	return uiMask;
}

uint32_t ChooseUpdateMask(const ShadowFrame& arNew, uint32_t auiFrame, bool& arbFull, FrameStats::AtlasInfo& arInfo) {
	const ShadowFrame& kOld = g_kShadowFrame;
	arInfo.ucFull = FullReason(arNew, auiFrame);
	arbFull = arInfo.ucFull != FrameStats::kFull_None;
	if (arbFull)
		return kAllCascades;

	uint32_t uiMask = ScheduledMask();
	// O motivo é avaliado em todas (estatística: quantas vezes por segundo cada uma ficaria velha); só força
	// o redesenho fora da vez.
	for (uint32_t i = 1; i < kCascadeCount; i++) {
		arInfo.ucStale[i] = IsStale(kOld.kCascades[i], arNew.kCascades[i]);
		if (!(uiMask & (1u << i)) && arInfo.ucStale[i] != FrameStats::kStale_None) {
			uiMask |= 1u << i;
			arInfo.uiForcedMask |= 1u << i;
		}
	}
	return uiMask;
}

// Com o cache (v0.2, passo 5; D49): as cascatas recompostas seguem a agenda, mais a camada redesenhada neste frame
// (no máximo uma; todas num completo, ou enquanto alguma não tem desenho válido). A velha não força a recomposição
// fora da vez: ela suja a camada, comparada com a cascata congelada. aruiLayers: camadas a redesenhar.
uint32_t ChooseCacheMask(const ShadowFrame& arNew, uint32_t auiFrame, bool& arbFull, FrameStats::AtlasInfo& arInfo,
                         uint32_t& aruiLayers) {
	// Opções que mudam o que entra na camada: mudou, todas são redesenhadas.
	static uint64_t ullOptions = 0;
	uint64_t h = 1469598103934665603ull;
	auto Add = [&h](uint32_t v) { h = (h ^ v) * 1099511628211ull; };
	Add(Settings::uTerrainCascades.UInt());
	Add(Settings::uLodTerrain.UInt());
	Add(Settings::uLodObjects.UInt());
	Add(Settings::uTreeShadows.UInt());
	Add(Settings::fMidMinRadiusTexels.uValue.u);
	Add(Settings::fFarMinRadiusTexels.uValue.u);
	if (h != ullOptions) {
		ullOptions = h;
		StaticCache::Invalidate();
	}
	arInfo.ucFull = FullReason(arNew, auiFrame);
	if (arInfo.ucFull == FrameStats::kFull_None && !StaticCache::AllDrawn())
		arInfo.ucFull = FrameStats::kFull_Cache;
	arbFull = arInfo.ucFull != FrameStats::kFull_None;
	const uint32_t uiScheduled = arbFull ? kAllCascades : ScheduledMask();
	if (!arbFull)
		for (uint32_t i = 1; i < kCascadeCount; i++)
			arInfo.ucStale[i] = IsStale(StaticCache::Frozen(i), arNew.kCascades[i], kLayerSunCos);
	aruiLayers = StaticCache::Choose(arbFull, uiScheduled, arInfo.ucStale, auiFrame, arInfo.ucLayerReason);
	arInfo.uiForcedMask = aruiLayers & ~uiScheduled;
	return arbFull ? kAllCascades : (uiScheduled | aruiLayers);
}

void __fastcall UpdateOffscreenBuffersHook(void* apThis, void* /*edx*/) {
	Settings::ApplyPresetIfChanged();
	ResizeIfNeeded();

	const uint32_t uiFrame = FrameStats::CurrentFrameID();
	const bool     bMain   = IsMainCamera();
	bool bDrew = false, bBlocked = false;

	if (pAtlas && Settings::bEnabled.Bool() && !BSShaderManager::bIsInInterior) {
		if (uiFrame == uiLastAtlasFrame) {
			bBlocked = true;
		}
		else {
			CasterWalk::Stats kStats = {};
			LARGE_INTEGER kT0, kT1, kT2;
			QueryPerformanceCounter(&kT0);
			// O frame novo é calculado à parte: as cascatas que não forem redesenhadas ficam com as guardadas.
			ShadowFrame kNew = g_kShadowFrame;
			kNew.bValid  = PrepareFrame(kNew);
			kNew.uiFrame = uiFrame;
			bool     bFull  = true;
			FrameStats::AtlasInfo kInfo = {};
			// Cache da camada estática (v0.2, passo 5): o recurso é solto com a opção desligada.
			if (!Settings::bStaticCache.Bool())
				StaticCache::Release();
			const bool bCache = kNew.bValid && Settings::bStaticCache.Bool() && StaticCache::Ensure(uiAtlasSize);
			kInfo.bCache = bCache;
			uint32_t uiLayers = 0;
			uint32_t uiMask   = kAllCascades;
			if (kNew.bValid)
				uiMask = bCache ? ChooseCacheMask(kNew, uiFrame, bFull, kInfo, uiLayers)
				                : ChooseUpdateMask(kNew, uiFrame, bFull, kInfo);
			// Frame desenhado: com o cache, as cascatas 1-3 fora das camadas redesenhadas ficam com a congelada.
			if (bCache)
				for (uint32_t i = 1; i < kCascadeCount; i++)
					if (!(uiLayers & (1u << i)))
						kNew.kCascades[i] = StaticCache::Frozen(i);
			const CasterWalk::Options kOptions = {
				{ Settings::fMinRadiusTexels.Float(), Settings::fMidMinRadiusTexels.Float(),
				  Settings::fFarMinRadiusTexels.Float() },
				Settings::fActorMinRadiusTexels.Float(), uiMask, Settings::uTerrainCascades.UInt(), Settings::uActorShadows.UInt(),
				Settings::uTreeShadows.UInt(), Settings::uLodTerrain.UInt(), Settings::uLodObjects.UInt(),
				bCache ? StaticCache::kLayerMask : 0u, uiLayers };
			if (kNew.bValid)
				CasterWalk::Collect(kNew, kOptions, kCasters, kLayerCasters, kStats);
			if (bCache)
				StaticCache::MarkEvents(kStats.uiLayerEventMask, uiFrame);
			ShadowCascade kKept[kCascadeCount];
			for (uint32_t i = 0; i < kCascadeCount; i++)
				kKept[i] = g_kShadowFrame.kCascades[i];
			g_kShadowFrame = kNew;
			for (uint32_t i = 0; i < kCascadeCount; i++)
				if (!(uiMask & (1u << i)))
					g_kShadowFrame.kCascades[i] = kKept[i];
			QueryPerformanceCounter(&kT1);
			// Sem sombra (noite, sol inválido) o DrawAtlas quase não desenha: fora da média do atlas.
			const bool bTimeAtlas = kNew.bValid;
			if (bTimeAtlas)
				GpuTimer::Begin(GpuTimer::kSeg_Atlas);
			uint32_t uiDrawn = DrawAtlas(kNew, uiMask, uiLayers, bCache, kInfo);
			if (bCache) {
				uint32_t uiLayerCasters[kCascadeCount];
				for (uint32_t i = 0; i < kCascadeCount; i++)
					uiLayerCasters[i] = uint32_t(kLayerCasters[i].size());
				StaticCache::OnLayersDrawn(kInfo.uiLayerMask, kNew, uiLayerCasters);
			}
			if (bTimeAtlas) {
				GpuTimer::End(GpuTimer::kSeg_Atlas);
				GpuTimer::SetAtlasDraws(uiDrawn);
			}
			QueryPerformanceCounter(&kT2);
			// Sonda da camada estática (v0.2, passo 4; só com iVSFrameStats), fora dos tempos de travessia e atlas.
			// Com o cache ligado ela é redundante e custaria uma travessia por sonda: não roda.
			if (!bCache)
				StaticProbe::Run(kNew, kNew.bValid && bFull, kOptions);
			if (Settings::DumpStage() == 1) {
				FullscreenPass::DumpRenderTarget(pAtlasSurface, "VegasShadows_atlas.dds");
				Settings::SetDumpStage(2);  // o efeito salva a máscara e o blur neste frame
			}
			FrameStats::OnShadow(g_kShadowFrame, kStats, uiDrawn, ElapsedMs(kT0, kT1), ElapsedMs(kT1, kT2),
			                     kNew.bValid ? uiMask : 0, kNew.bValid && bFull, kInfo);
			if (kNew.bValid)
				uiAtlasTick++;
			uiLastAtlasFrame = uiFrame;
			bDrew = true;
		}
	}
	else {
		g_kShadowFrame.bValid = false;
		StaticCache::Release();  // interior ou sombra desligada: os 64-256 MB do cache não ficam presos
	}
	FrameStats::OnHook(bDrew, bBlocked, bMain);

	ThisCall(uiOrigTarget, apThis);
}

} // namespace

bool bShadersLoaded = false;  // Init chegou a carregar os shaders do atlas

bool Init() {
	if (!CreateWithFallback(Settings::CascadeRes()))
		return false;
	CasterDraw::LoadShaders();
	if (!StaticCache::LoadShaders())
		_MESSAGE("ERRO: shader da cópia da camada estática não carregado (ISVSCacheCopy); sombra sem cache.");
	bShadersLoaded = true;

	if (*reinterpret_cast<uint8_t*>(kHookSite) != 0xE8) {
		_MESSAGE("ERRO: 0x%08X não é um CALL (byte 0x%02X). Hook não instalado.", kHookSite,
		         *reinterpret_cast<uint8_t*>(kHookSite));
		return false;
	}
	uiOrigTarget = GetRelJumpAddr(kHookSite);
	if (uiOrigTarget != kExpectedTarget)
		_MESSAGE("Aviso: 0x%08X já chamava 0x%08X (esperado 0x%08X): outro plugin encadeado.",
		         kHookSite, uiOrigTarget, kExpectedTarget);
	ReplaceCall(kHookSite, &UpdateOffscreenBuffersHook);
	_MESSAGE("Hook instalado em 0x%08X (destino anterior 0x%08X).", kHookSite, uiOrigTarget);
	return true;
}

void OnDeviceReset(bool abBeforeReset) {
	if (abBeforeReset) {
		ReleaseResources();
		_MESSAGE("Reset do device: atlas liberado.");
	}
	else {
		CreateResources();
		uiLastAtlasFrame = UINT32_MAX;
	}
}

void ReloadShaders() {
	if (bShadersLoaded) {  // tipo 0 antes do DeferredInit ou depois de um Init que falhou: nada a recarregar
		CasterDraw::LoadShaders();
		StaticCache::LoadShaders();
	}
}

IDirect3DTexture9* GetAtlasD3D() {
	return pAtlas;
}

uint32_t GetAtlasSize() {
	return uiAtlasSize;
}

} // namespace ShadowMaps
