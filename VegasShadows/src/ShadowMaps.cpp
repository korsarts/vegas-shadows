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

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

ShadowFrame g_kShadowFrame;

namespace ShadowMaps {

namespace {

// TESMain::DrawWorld chama TESMain::DrawWorld_UpdateOffscreenBuffers (0x00871290) neste ponto.
// O original é __thiscall sem argumentos na pilha (o VS o declara como __fastcall(this, edx)).
constexpr uint32_t kHookSite       = 0x00870C3C;
constexpr uint32_t kExpectedTarget = 0x00871290;

static_assert(Settings::kCascades == kCascadeCount);
AtlasLayout        kLayout          = MakeAtlasLayout({ 2048, 2048, 2048, 2048 });  // 2×2 generalizado (D55)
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
// Divisão 0/1 (D78): sol da cascata 1 usada até 1° do da 0. A margem do plano, em texels da cascata 1, cobre o slope bias
// gravado no atlas (k · teto de 8 texels, CasterDraw) mais 2 texels; no máximo metade do recuo X, para o receptor da
// cascata 0 nunca contar como oclusor na 1. O piso de X (Cascades) é o dobro dela mais 4 texels.
constexpr float    kSplitSunCos       = 0.99985f;  // cos 1°
float SplitMarginTexels() { return 8.0f * fminf(fmaxf(Settings::fSlopeBias.Float(), 0.0f), 16.0f) + 2.0f; }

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
	const uint32_t uiW = kLayout.uiWidth, uiH = kLayout.uiHeight;
	D3DCAPS9 kCaps = {};
	if (SUCCEEDED(pDevice->GetDeviceCaps(&kCaps)) && kCaps.MaxTextureWidth && kCaps.MaxTextureHeight &&
	    (uiW > kCaps.MaxTextureWidth || uiH > kCaps.MaxTextureHeight)) {
		_MESSAGE("ERRO: atlas %ux%u maior que o máximo do device (%ux%u).", uiW, uiH, uint32_t(kCaps.MaxTextureWidth),
		         uint32_t(kCaps.MaxTextureHeight));
		return false;
	}
	HRESULT hr = pDevice->CreateTexture(uiW, uiH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &pAtlas, nullptr);
	if (SUCCEEDED(hr))
		hr = pAtlas->GetSurfaceLevel(0, &pAtlasSurface);
	if (SUCCEEDED(hr))
		hr = pDevice->CreateDepthStencilSurface(uiW, uiH, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &pAtlasDepth, nullptr);
	if (FAILED(hr)) {
		_MESSAGE("ERRO: não foi possível criar o atlas %ux%u (hr 0x%08X).", uiW, uiH, hr);
		ReleaseResources();
		return false;
	}
	_MESSAGE("Atlas criado: %ux%u R32F + D24S8, cascatas %u/%u/%u/%u (%p, %p)", uiW, uiH, kLayout.uiRes[0],
	         kLayout.uiRes[1], kLayout.uiRes[2], kLayout.uiRes[3], pAtlas, pAtlasDepth);
	return true;
}

// Cria o atlas com auiRes por cascata ou, se falhar, tira 1024 das maiores cascatas por vez, até 1024 (só valores
// que o CascadeRes() aceita). Se ficou menor que o pedido, grava as resoluções obtidas nas opções e no INI: assim o
// próximo boot não repete a falha.
bool CreateWithFallback(const uint32_t (&auiRes)[kCascadeCount]) {
	uint32_t uiRes[kCascadeCount] = { auiRes[0], auiRes[1], auiRes[2], auiRes[3] };
	for (;;) {
		kLayout = MakeAtlasLayout(uiRes);
		if (CreateResources()) {
			if (!(kLayout == MakeAtlasLayout(auiRes))) {
				_MESSAGE("Aviso: atlas com %u/%u/%u/%u não criado; usando %u/%u/%u/%u (gravado no INI).", auiRes[0],
				         auiRes[1], auiRes[2], auiRes[3], uiRes[0], uiRes[1], uiRes[2], uiRes[3]);
				Settings::WriteCascadeRes(uiRes);
			}
			return true;
		}
		uint32_t uiMax = 0;
		for (uint32_t u : uiRes)
			uiMax = u > uiMax ? u : uiMax;
		if (uiMax <= 1024)
			break;
		for (uint32_t& u : uiRes)
			if (u == uiMax)
				u -= 1024;
	}
	kLayout = MakeAtlasLayout(auiRes);  // nada criado: o hook fica sem atlas até o próximo reset do device
	return false;
}

// Resoluções pedidas agora (iVSCascadeRes0..3 ou preset).
void WantedRes(uint32_t (&aruiRes)[kCascadeCount]) {
	for (uint32_t i = 0; i < kCascadeCount; i++)
		aruiRes[i] = Settings::CascadeRes(i);
}

// Resolução mudou: recria o atlas antes de qualquer estado salvo no frame.
void ResizeIfNeeded() {
	uint32_t uiWanted[kCascadeCount];
	WantedRes(uiWanted);
	if (kLayout == MakeAtlasLayout(uiWanted))
		return;
	_MESSAGE("Resolução do atlas: %u/%u/%u/%u -> %u/%u/%u/%u.", kLayout.uiRes[0], kLayout.uiRes[1], kLayout.uiRes[2],
	         kLayout.uiRes[3], uiWanted[0], uiWanted[1], uiWanted[2], uiWanted[3]);
	ReleaseResources();
	uiLastAtlasFrame = UINT32_MAX;
	if (!CreateWithFallback(uiWanted))
		_MESSAGE("ERRO: nenhum atlas criado (até 1024 por cascata); sem sombra até o próximo reset do device.");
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
	arBatch.kViewport = { kLayout.uiX[i], kLayout.uiY[i], kLayout.uiRes[i], kLayout.uiRes[i], 0.0f, 1.0f };
	// Divisão 0/1 (D78): a cascata 0 sem RasterZ (o clipping corta o que passa do near). A faixa de z maior que 2r
	// encolhe a variação de clip z por texel; o teto do slope bias acompanha.
	arBatch.bTrueZ      = i == 0 && arFrame.bNearSplit;
	arBatch.fDepthScale = c.fDepthRange > 0.0f ? fminf(2.0f * c.fRadius / c.fDepthRange, 1.0f) : 1.0f;
}

// Divisão entre as cascatas 0 e 1 neste frame (D78). arC1: a cascata 1 que a máscara vai usar (nova, guardada ou
// congelada). Liga só se a cascata 0 tem o olho recuado (fNearSplitX > 0), o sol das duas é quase o mesmo, a esfera da
// 1 contém a da 0 e a margem cabe no recuo. fSplitZ1: o plano near da cascata 0 (que passa pelo olho dela, normal ao
// sol) no z verdadeiro da cascata 1, mais a margem: os taps da 1 antes dele são os casters que a 0 cortou. A margem
// vai para o lado da cascata 1, porque a sobreposição só repete o caster nas duas (min na máscara) e a lacuna o apagaria.
void DecideNearSplit(ShadowFrame& arNew, const ShadowCascade& arC1) {
	arNew.bNearSplit = false;
	arNew.fSplitZ1   = 0.0f;
	if (!(arNew.fNearSplitX > 0.0f)) {
		if (arNew.ucSplitReason == kSplit_Active)
			arNew.ucSplitReason = kSplit_Option;
		return;
	}
	const ShadowCascade& c0 = arNew.kCascades[0];
	const float fSunDot = c0.kSunDir.x * arC1.kSunDir.x + c0.kSunDir.y * arC1.kSunDir.y + c0.kSunDir.z * arC1.kSunDir.z;
	if (!(fSunDot >= kSplitSunCos)) {
		arNew.ucSplitReason = kSplit_Sun;
		return;
	}
	// Centros no mundo (relativo à câmera de cada cascata + a câmera).
	const D3DXVECTOR3 kC0(c0.fCenter[0] + c0.kCamPos.x, c0.fCenter[1] + c0.kCamPos.y, c0.fCenter[2] + c0.kCamPos.z);
	const D3DXVECTOR3 kC1(arC1.fCenter[0] + arC1.kCamPos.x, arC1.fCenter[1] + arC1.kCamPos.y, arC1.fCenter[2] + arC1.kCamPos.z);
	const D3DXVECTOR3 kD = kC1 - kC0;
	if (!(D3DXVec3Length(&kD) + c0.fRadius <= arC1.fRadius) || !(arC1.fDepthRange > 0.0f)) {
		arNew.ucSplitReason = kSplit_Sphere;
		return;
	}
	const float fSin    = sqrtf(fmaxf(1.0f - fSunDot * fSunDot, 0.0f));
	const float fMargin = SplitMarginTexels() * arC1.fTexelWorld + 2.0f * c0.fRadius * fSin;
	if (!(fMargin <= 0.5f * arNew.fNearSplitX)) {
		arNew.ucSplitReason = kSplit_Margin;
		return;
	}
	// Olho da cascata 0 no mundo, relativo à câmera da cascata 1.
	const float fEye = c0.fRadius + arNew.fNearSplitX;
	const D3DXVECTOR3 kEye(kC0.x + c0.kSunDir.x * fEye - arC1.kCamPos.x, kC0.y + c0.kSunDir.y * fEye - arC1.kCamPos.y,
	                       kC0.z + c0.kSunDir.z * fEye - arC1.kCamPos.z);
	D3DXVECTOR4 kClip;
	D3DXVec3Transform(&kClip, &kEye, &arC1.kViewProj);
	const float fZ = kClip.z + fMargin / arC1.fDepthRange;  // ortográfica: w = 1
	if (!std::isfinite(fZ)) {
		arNew.ucSplitReason = kSplit_Sphere;
		return;
	}
	arNew.bNearSplit    = true;
	arNew.fSplitZ1      = fZ;
	arNew.ucSplitReason = kSplit_Active;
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
	DWORD              dwOldScissor = 0, dwOldColorWrite = 0, dwOldClipping = TRUE;

	for (DWORD i = 0; i < 4; i++)
		pDevice->GetRenderTarget(i, &pOldRT[i]);  // falha (nullptr) nos slots vazios
	pDevice->GetDepthStencilSurface(&pOldDepth);
	pDevice->GetViewport(&kOldViewport);
	RECT kOldScissorRect;  // SetRenderTarget reseta viewport e scissor
	pDevice->GetScissorRect(&kOldScissorRect);
	pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &dwOldScissor);
	pDevice->GetRenderState(D3DRS_CLIPPING, &dwOldClipping);
	pDevice->GetRenderState(D3DRS_COLORWRITEENABLE, &dwOldColorWrite);

	for (DWORD i = 1; i < 4; i++)
		if (pOldRT[i])
			pDevice->SetRenderTarget(i, nullptr);
	BSRenderState::SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE, BSRSL_NONE);
	// A cascata 0 com a divisão 0/1 (D78) depende do clipping em z < 0 para cortar os casters além de X.
	BSRenderState::SetRenderState(D3DRS_CLIPPING, TRUE, BSRSL_NONE);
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
			const LONG x = LONG(kLayout.uiX[i]), y = LONG(kLayout.uiY[i]), r = LONG(kLayout.uiRes[i]);
			arRects[n++] = { x, y, x + r, y + r };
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
	D3DVIEWPORT9 kViewport = { 0, 0, kLayout.uiWidth, kLayout.uiHeight, 0.0f, 1.0f };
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
		StaticCache::Copy(arInfo.uiCopyMask, kLayout);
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
	BSRenderState::SetRenderState(D3DRS_CLIPPING, dwOldClipping, BSRSL_NONE);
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
		_MESSAGE("  divisão 0/1 (D78): %s, X %.0f, zSplit1 %.4f, motivo %u", arFrame.bNearSplit ? "ativa" : "desligada",
		         arFrame.fNearSplitX, arFrame.fSplitZ1, uint32_t(arFrame.ucSplitReason));
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			const ShadowCascade& c = arFrame.kCascades[i];
			_MESSAGE("  cascata %u: fatia %.0f-%.0f, raio %.1f, faixa z %.1f, %u texels, texel %.2f, %u casters (+%u na camada)",
			         i, c.fSliceNear, c.fSliceFar, c.fRadius, c.fDepthRange, arFrame.uiCascadeRes[i], c.fTexelWorld,
			         uint32_t(kCasters[i].size()), uint32_t(kLayerCasters[i].size()));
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
	// Divisão 0/1 (D78): só com a cascata 1 centrada na câmera (cobre a fatia 0), com α > 0, sem o A/B e com todos os
	// tipos que fazem sombra na 0 também na 1 (um tipo só na 0 perderia a sombra dos casters além de X).
	const bool  bCenter = Settings::uCascadeCenter.UInt() != 0;
	const float fAngle  = Settings::PenumbraAngle();
	bool bTypesOk = true;
	for (uint32_t t = 0; t < Settings::kObj_Count; t++) {
		const uint32_t uiTypeMask = Settings::TypeCascades(t);
		if ((uiTypeMask & 1u) && !(uiTypeMask & 2u))
			bTypesOk = false;
	}
	const bool bOptionOk = bCenter && fAngle > 0.0f && !Settings::Skip(Settings::kSkip_NearSplit);
	arFrame.ucSplitReason = !bOptionOk ? kSplit_Option : (!bTypesOk ? kSplit_Type : kSplit_Active);
	arFrame.bNearSplit    = false;
	if (!Cascades::Compute(pCamera, fFov, Settings::fDistance.Float(), Settings::fCascadeLambda.Float(),
	                       Settings::fNearCascade.Float(), Settings::fCascade1End.Float(), Settings::fCascade2End.Float(),
	                       bCenter, Settings::fCasterMargin.Float(), fAngle, bOptionOk && bTypesOk, 2.0f * SplitMarginTexels() + 4.0f,
	                       kLayout.uiRes, arFrame))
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

// A cascata guardada (arOld) foi cortada com uma vista que não cobre mais a deste frame (v0.5, D65)? Velha se o corte tirou
// algo dela no desenho (bCulled, 0.4.2) e: a opção foi desligada, a câmera andou mais que a folga dos planos ou algum canto do frustum novo saiu
// dos planos antigos (abertos pela margem): giro ou zoom para fora. Vista inválida no frame novo: velha.
bool ViewStale(const ShadowCascade& arOld, const CasterView& arNew, bool abCulling) {
	const CasterView& o = arOld.kView;
	if (!o.bCulled)
		return false;
	if (!abCulling || !o.bValid || !arNew.bValid)
		return true;
	const float cx = arNew.kCamPos.x - o.kCamPos.x, cy = arNew.kCamPos.y - o.kCamPos.y, cz = arNew.kCamPos.z - o.kCamPos.z;
	if (!(cx * cx + cy * cy + cz * cz <= o.fSlack * o.fSlack))
		return true;
	for (const D3DXVECTOR3& r : arNew.kRays)
		for (const D3DXPLANE& p : o.kPlanes)
			if (!(p.a * r.x + p.b * r.y + p.c * r.z >= 0.0f))
				return true;
	return false;
}

// Cascatas a redesenhar neste frame (D39, D41, D55). A 0 sempre; a i (1-3) a cada iVSInterval<i> frames, com fases
// deslocadas (ScheduledMask). Com 2, 4 e 4, os frames ficam {0,2} {0,1} {0,3} {0,1}: uma cascata grande além da
// 0 por frame. Qualquer uma entra antes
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
	else if (!std::equal(std::begin(kOld.uiCascadeRes), std::end(kOld.uiCascadeRes), std::begin(arNew.uiCascadeRes)))
		ucFull = FrameStats::kFull_Resolution;
	else if (!(fSunDot >= kSunJumpCos))
		ucFull = FrameStats::kFull_SunJump;
	else if (bSkip || bSkippedCasters)
		ucFull = FrameStats::kFull_Skip;
	bSkippedCasters = bSkip;
	return ucFull;
}

// Cascatas da agenda deste frame (D39, D41, D55). A cascata i (1-3) entra quando tick % N_i == fase_i % N_i, com as
// fases 1, 0 e N_3 / 2: a 1 fica nos ticks ímpares e a 2 e a 3 alternadas, para que, quando os intervalos deixam,
// duas cascatas de longe não caiam no mesmo frame. Com 2, 4 e 4 é a agenda da 0.2.1 (iVSMidCascadeInterval 2,
// iVSFarCascadeInterval 4).
uint32_t ScheduledMask() {
	uint32_t uiMask = kNearCascades;
	for (uint32_t i = 1; i < kCascadeCount; i++) {
		const uint32_t uiInterval = Settings::Interval(i);
		const uint32_t uiPhase    = i == 1 ? 1 : (i == 2 ? 0 : Settings::Interval(3) / 2);
		if (uiAtlasTick % uiInterval == uiPhase % uiInterval)
			uiMask |= 1u << i;
	}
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
	const bool bCulling = Settings::bCasterCulling.Bool();
	for (uint32_t i = 1; i < kCascadeCount; i++) {
		arInfo.ucStale[i] = IsStale(kOld.kCascades[i], arNew.kCascades[i]);
		if (arInfo.ucStale[i] == FrameStats::kStale_None && ViewStale(kOld.kCascades[i], arNew.kView, bCulling))
			arInfo.ucStale[i] = FrameStats::kStale_View;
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
	// Tipos que vão para a camada (D56): estáticos, troncos, terreno, LOD de terreno e LOD de objetos, e o
	// tamanho mínimo dos que passam pelo teste. Também os dinâmicos e as folhas: o skip da ref parada depende de
	// ucDynSub, que só vê as cascatas em que eles foram emitidos (folhas desligadas = árvore pulada).
	for (uint32_t t : { Settings::kObj_Static, Settings::kObj_Dynamic, Settings::kObj_Trunk, Settings::kObj_Leaf,
	                    Settings::kObj_Land, Settings::kObj_LodLand, Settings::kObj_LodObject })
		Add(Settings::TypeCascades(t));
	for (uint32_t t : { Settings::kObj_Static, Settings::kObj_Dynamic, Settings::kObj_Trunk, Settings::kObj_Leaf,
	                    Settings::kObj_LodObject })
		Add(Settings::fTypeScale[t].uValue.u);
	for (uint32_t i = 1; i < kCascadeCount; i++)
		Add(Settings::fMinRadius[i].uValue.u);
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
	// Vista (v0.5, D65): a cascata do atlas, recomposta com os casters ao vivo cortados, contra a deste frame. Força só a
	// recomposição (a camada não é cortada) e fica fora do Choose. Avaliada mesmo com a congelada velha por outro motivo:
	// o Choose redesenha uma camada por frame, e as outras velhas não forçam a recomposição. O motivo só entra na
	// estatística quando não havia outro.
	uint32_t uiView = 0;
	if (!arbFull) {
		const bool bCulling = Settings::bCasterCulling.Bool();
		for (uint32_t i = 1; i < kCascadeCount; i++) {
			if (!ViewStale(g_kShadowFrame.kCascades[i], arNew.kView, bCulling))
				continue;
			if (arInfo.ucStale[i] == FrameStats::kStale_None)
				arInfo.ucStale[i] = FrameStats::kStale_View;
			uiView |= 1u << i;
		}
	}
	const uint32_t uiMask = arbFull ? kAllCascades : (uiScheduled | aruiLayers | uiView);
	arInfo.uiForcedMask = uiMask & ~uiScheduled;
	return uiMask;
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
			const bool bCache = kNew.bValid && Settings::bStaticCache.Bool() &&
			                    StaticCache::Ensure(kLayout.uiWidth, kLayout.uiHeight);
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
			// Divisão 0/1 (D78), antes da travessia (LightBoxes corta o near da cascata 0) e com a cascata 1 que fica no
			// g_kShadowFrame depois deste frame: a redesenhada (nova ou congelada recomposta) ou a guardada.
			if (kNew.bValid)
				DecideNearSplit(kNew, (uiMask & 2u) ? kNew.kCascades[1] : g_kShadowFrame.kCascades[1]);
			else
				kNew.bNearSplit = false;
			// Vista do corte (v0.5, D65): a deste frame em todas as cascatas desenhadas (a congelada traz a câmera do
			// desenho da camada); as guardadas ficam com a delas (kKept, abaixo). bCulled só depois da travessia.
			const bool bCulling = Settings::bCasterCulling.Bool();
			for (uint32_t i = 0; i < kCascadeCount; i++) {
				if (!(uiMask & (1u << i)))
					continue;
				kNew.kCascades[i].kView         = kNew.kView;
				kNew.kCascades[i].kView.bCulled = false;
			}
			CasterWalk::Options kOptions = {};
			for (uint32_t i = 0; i < kCascadeCount; i++)
				kOptions.fMinRadiusTexels[i] = Settings::fMinRadius[i].Float();
			kOptions.uiCascadeMask = uiMask;
			for (uint32_t t = 0; t < Settings::kObj_Count; t++) {
				kOptions.uiTypeMask[t] = Settings::TypeCascades(t);
				kOptions.fTypeScale[t] = Settings::TypeScale(t);
			}
			kOptions.uiLayerMask     = bCache ? StaticCache::kLayerMask : 0u;
			kOptions.uiLayerDrawMask = uiLayers;
			kOptions.bCulling        = bCulling;
			if (kNew.bValid)
				CasterWalk::Collect(kNew, kOptions, kCasters, kLayerCasters, kStats);
			if (bCache)
				StaticCache::MarkEvents(kStats.uiLayerEventMask, uiFrame);
			// Cortada só a cascata desenhada em que o corte tirou algo (0.4.2, D65): sem nenhum corte ela é igual à desenhada
			// sem a opção, e o giro não a deixa velha (48º teste: recomposições forçadas nas cascatas 2-3, sem corte).
			if (bCulling && kNew.bValid && kNew.kView.bValid)
				for (uint32_t i = 0; i < kCascadeCount; i++) {
					if (!(uiMask & (1u << i)))
						continue;
					uint32_t uiCut = 0;
					for (uint32_t k = 0; k < CasterWalk::kCull_Count; k++)
						uiCut += kStats.uiViewCulled[i][k];
					kNew.kCascades[i].kView.bCulled = uiCut > 0;
				}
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
	uint32_t uiWanted[kCascadeCount];
	WantedRes(uiWanted);
	if (!CreateWithFallback(uiWanted))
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

const AtlasLayout& GetAtlasLayout() {
	return kLayout;
}

} // namespace ShadowMaps
