#include "StaticCache.hpp"

#include "CasterWalk.hpp"
#include "FullscreenPass.hpp"
#include "GpuTimer.hpp"

#include "Gamebryo/NiDX9RenderState.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

namespace StaticCache {

namespace {

IDirect3DTexture9* pTexture  = nullptr;
IDirect3DSurface9* pSurface  = nullptr;
uint32_t           uiWidth   = 0;      // tamanho do R32F criado (o do atlas, D55)
uint32_t           uiHeight  = 0;
uint32_t           uiFailedWidth = 0, uiFailedHeight = 0;  // tamanho que falhou (sem nova tentativa até Release)

FullscreenPass::Shader kCopyShader = { "VSCacheCopy" };

struct Layer {
	bool          bDrawn       = false;
	ShadowCascade kFrozen;
	uint8_t       ucDirty      = FrameStats::kLayer_None;  // primeiro motivo desde o último desenho
	uint32_t      uiDirtySince = 0;                        // frame em que sujou (fila: o mais antigo primeiro)
	uint32_t      uiDraws      = 0;                        // casters do último desenho
};
Layer    kLayers[kCascadeCount];  // só 1-3
uint64_t ullGrid      = 0;
bool     bGridValid   = false;

void MarkDirty(uint32_t i, uint8_t aucReason, uint32_t auiFrame) {
	Layer& l = kLayers[i];
	if (l.ucDirty != FrameStats::kLayer_None)
		return;
	l.ucDirty      = aucReason;
	l.uiDirtySince = auiFrame;
}

uint8_t FromStale(uint8_t aucStale) {
	switch (aucStale) {
	case FrameStats::kStale_Radius: return FrameStats::kLayer_Radius;
	case FrameStats::kStale_Sun:    return FrameStats::kLayer_Sun;
	case FrameStats::kStale_Move:
	case FrameStats::kStale_Turn:   return FrameStats::kLayer_Camera;
	default:                        return FrameStats::kLayer_None;
	}
}

// Render states do pass, direto no device e restaurados com os mesmos valores (como no CasterDraw, D19).
constexpr D3DRENDERSTATETYPE kStates[] = {
	D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_CULLMODE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE,
	D3DRS_STENCILENABLE, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS,
};
constexpr DWORD kValues[] = { D3DZB_TRUE, TRUE, D3DCMP_ALWAYS, D3DCULL_NONE, FALSE, FALSE, FALSE, 0, 0 };
static_assert(_countof(kStates) == _countof(kValues));

constexpr D3DSAMPLERSTATETYPE kSamplerStates[] = {
	D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MAGFILTER, D3DSAMP_MINFILTER, D3DSAMP_MIPFILTER,
};
constexpr DWORD kSamplerValues[] = { D3DTADDRESS_CLAMP, D3DTADDRESS_CLAMP, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE };
static_assert(_countof(kSamplerStates) == _countof(kSamplerValues));

struct Vertex {
	float x, y, z, w;
	float u, v;  // sem uso (mesmo FVF do FullscreenPass)
};

} // namespace

void Invalidate() {
	for (Layer& l : kLayers)
		l = Layer();
	bGridValid = false;
}

bool Ensure(uint32_t auiWidth, uint32_t auiHeight) {
	if (!kCopyShader.IsValid() || !auiWidth || !auiHeight)
		return false;
	if (pTexture && uiWidth == auiWidth && uiHeight == auiHeight)
		return true;
	if (uiFailedWidth == auiWidth && uiFailedHeight == auiHeight)
		return false;
	Release();
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
	HRESULT hr = pDevice->CreateTexture(auiWidth, auiHeight, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT,
	                                    &pTexture, nullptr);
	if (SUCCEEDED(hr))
		hr = pTexture->GetSurfaceLevel(0, &pSurface);
	if (FAILED(hr)) {
		_MESSAGE("ERRO: cache da camada estática %ux%u não criado (hr 0x%08X); sombra sem cache.", auiWidth, auiHeight, hr);
		Release();
		uiFailedWidth  = auiWidth;
		uiFailedHeight = auiHeight;
		return false;
	}
	uiWidth  = auiWidth;
	uiHeight = auiHeight;
	_MESSAGE("Cache da camada estática criado: %ux%u R32F (%p).", auiWidth, auiHeight, pTexture);
	return true;
}

void Release() {
	if (pSurface) { pSurface->Release(); pSurface = nullptr; }
	if (pTexture) {
		pTexture->Release();
		pTexture = nullptr;
		_MESSAGE("Cache da camada estática liberado.");
	}
	uiWidth = uiHeight = 0;
	uiFailedWidth = uiFailedHeight = 0;
	Invalidate();
}

IDirect3DSurface9* Surface() {
	return pSurface;
}

bool AllDrawn() {
	for (uint32_t i = 1; i < kCascadeCount; i++)
		if (!kLayers[i].bDrawn)
			return false;
	return true;
}

const ShadowCascade& Frozen(uint32_t i) {
	return kLayers[i < kCascadeCount ? i : 0].kFrozen;
}

uint32_t Choose(bool abFull, uint32_t auiScheduled, const uint8_t (&aucStale)[kCascadeCount], uint32_t auiFrame,
                uint8_t (&arReasons)[kCascadeCount]) {
	for (uint8_t& r : arReasons)
		r = FrameStats::kLayer_None;
	const uint64_t ullNow   = CasterWalk::GridSignature();
	const bool     bCells   = bGridValid && ullNow != ullGrid;
	ullGrid    = ullNow;
	bGridValid = true;
	if (abFull) {
		for (uint32_t i = 1; i < kCascadeCount; i++)
			arReasons[i] = FrameStats::kLayer_Full;
		return kLayerMask;
	}
	for (uint32_t i = 1; i < kCascadeCount; i++) {
		if (bCells)
			MarkDirty(i, FrameStats::kLayer_Cells, auiFrame);
		const uint8_t ucStale = FromStale(aucStale[i]);
		if (ucStale != FrameStats::kLayer_None)
			MarkDirty(i, ucStale, auiFrame);
	}
	// Uma por frame: a suja há mais tempo; empate, a que já está na agenda; depois a de índice menor.
	uint32_t uiPick = 0;
	for (uint32_t i = 1; i < kCascadeCount; i++) {
		const Layer& l = kLayers[i];
		if (l.ucDirty == FrameStats::kLayer_None)
			continue;
		if (!uiPick) {
			uiPick = i;
			continue;
		}
		const Layer& p = kLayers[uiPick];
		const uint32_t uiAgeL = auiFrame - l.uiDirtySince, uiAgeP = auiFrame - p.uiDirtySince;
		const bool bSchedL = (auiScheduled >> i) & 1u, bSchedP = (auiScheduled >> uiPick) & 1u;
		if (uiAgeL > uiAgeP || (uiAgeL == uiAgeP && bSchedL && !bSchedP))
			uiPick = i;
	}
	if (!uiPick)
		return 0;
	arReasons[uiPick] = kLayers[uiPick].ucDirty;
	return 1u << uiPick;
}

void MarkEvents(uint32_t auiMask, uint32_t auiFrame) {
	for (uint32_t i = 1; i < kCascadeCount; i++)
		if ((auiMask >> i) & 1u)
			MarkDirty(i, FrameStats::kLayer_Event, auiFrame);
}

void OnLayersDrawn(uint32_t auiMask, const ShadowFrame& arFrame, const uint32_t (&auiDraws)[kCascadeCount]) {
	for (uint32_t i = 1; i < kCascadeCount; i++) {
		if (!((auiMask >> i) & 1u))
			continue;
		Layer& l   = kLayers[i];
		l.bDrawn   = true;
		l.kFrozen  = arFrame.kCascades[i];
		l.ucDirty  = FrameStats::kLayer_None;
		l.uiDraws  = auiDraws[i];
	}
}

uint32_t AvoidedDraws(uint32_t auiCopied, uint32_t auiDrawn) {
	uint32_t n = 0;
	for (uint32_t i = 1; i < kCascadeCount; i++)
		if (((auiCopied & ~auiDrawn) >> i) & 1u)
			n += kLayers[i].uiDraws;
	return n;
}

bool LoadShaders() {
	return kCopyShader.Load();
}

void Copy(uint32_t auiMask, const AtlasLayout& arLayout) {
	auiMask &= kLayerMask;
	if (!auiMask || !pTexture || !kCopyShader.IsValid() || uiWidth != arLayout.uiWidth || uiHeight != arLayout.uiHeight)
		return;

	NiDX9Renderer*    pRenderer = NiDX9Renderer::GetSingleton();
	IDirect3DDevice9* pDevice   = pRenderer->GetD3DDevice();
	NiDX9RenderState* pState    = pRenderer->m_pkRenderState;

	// Salvar.
	DWORD dwOld[_countof(kStates)];
	for (uint32_t i = 0; i < _countof(kStates); i++)
		pDevice->GetRenderState(kStates[i], &dwOld[i]);
	LPDIRECT3DVERTEXSHADER9      hOldVS   = pState->GetVertexShader();
	LPDIRECT3DPIXELSHADER9       hOldPS   = pState->GetPixelShader();
	LPDIRECT3DVERTEXDECLARATION9 hOldDecl = pState->GetDeclaration();
	uint32_t                     uiOldFVF = pState->GetFVF();
	LPDIRECT3DBASETEXTURE9       pOldTexture = pState->GetTexture(0);
	DWORD dwOldSamplers[_countof(kSamplerStates)];
	for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
		pDevice->GetSamplerState(0, kSamplerStates[i], &dwOldSamplers[i]);
	float fOldPSConst[4];
	pDevice->GetPixelShaderConstantF(0, fOldPSConst, 1);
	// DrawPrimitiveUP deixa a stream 0 em NULL.
	IDirect3DVertexBuffer9* pOldVB = nullptr;
	UINT uiOldOffset = 0, uiOldStride = 0;
	pDevice->GetStreamSource(0, &pOldVB, &uiOldOffset, &uiOldStride);

	// Estado do pass.
	D3DVIEWPORT9 kViewport = { 0, 0, uiWidth, uiHeight, 0.0f, 1.0f };
	pDevice->SetViewport(&kViewport);
	for (uint32_t i = 0; i < _countof(kStates); i++)
		pDevice->SetRenderState(kStates[i], kValues[i]);
	pState->SetTexture(0, pTexture);
	for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
		pState->SetSamplerState(0, kSamplerStates[i], kSamplerValues[i], false);
	pState->SetVertexShader(kCopyShader.spVertex->m_hShader, false);
	pState->SetPixelShader(kCopyShader.spPixel->m_hShader, false);
	pState->SetFVF(D3DFVF_XYZW | D3DFVF_TEX1, false);
	const float fInvW = 1.0f / float(uiWidth), fInvH = 1.0f / float(uiHeight);
	const float fPSConst[4] = { fInvW, fInvH, 0.0f, 0.0f };
	pDevice->SetPixelShaderConstantF(0, fPSConst, 1);

	// Um quad por quadrante, em clip space (y para cima; a linha 0 do atlas fica em y = 1).
	Vertex   kVerts[6 * kCascadeCount];
	uint32_t uiVerts = 0;
	for (uint32_t i = 1; i < kCascadeCount; i++) {
		if (!((auiMask >> i) & 1u))
			continue;
		const float x0 = float(arLayout.uiX[i]) * fInvW * 2.0f - 1.0f;
		const float x1 = float(arLayout.uiX[i] + arLayout.uiRes[i]) * fInvW * 2.0f - 1.0f;
		const float y0 = 1.0f - float(arLayout.uiY[i]) * fInvH * 2.0f;
		const float y1 = 1.0f - float(arLayout.uiY[i] + arLayout.uiRes[i]) * fInvH * 2.0f;
		const Vertex a = { x0, y0, 0.5f, 1.0f, 0.0f, 0.0f }, b = { x1, y0, 0.5f, 1.0f, 0.0f, 0.0f };
		const Vertex c = { x0, y1, 0.5f, 1.0f, 0.0f, 0.0f }, d = { x1, y1, 0.5f, 1.0f, 0.0f, 0.0f };
		for (const Vertex& v : { a, b, c, c, b, d })
			kVerts[uiVerts++] = v;
	}
	GpuTimer::Begin(GpuTimer::kSeg_AtlasCopy);
	pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, uiVerts / 3, kVerts, sizeof(Vertex));
	GpuTimer::End(GpuTimer::kSeg_AtlasCopy);

	// Restaurar.
	pDevice->SetPixelShaderConstantF(0, fOldPSConst, 1);
	if (hOldDecl)
		pState->SetDeclaration(hOldDecl, false);
	else
		pState->SetFVF(uiOldFVF, false);
	pState->SetVertexShader(hOldVS, false);
	pState->SetPixelShader(hOldPS, false);
	pState->SetTexture(0, pOldTexture);
	for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
		pState->SetSamplerState(0, kSamplerStates[i], dwOldSamplers[i], false);
	for (uint32_t i = 0; i < _countof(kStates); i++)
		pDevice->SetRenderState(kStates[i], dwOld[i]);
	pDevice->SetStreamSource(0, pOldVB, uiOldOffset, uiOldStride);
	if (pOldVB)
		pOldVB->Release();
}

} // namespace StaticCache
