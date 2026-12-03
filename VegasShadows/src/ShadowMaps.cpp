#include "ShadowMaps.hpp"

#include "FrameStats.hpp"
#include "Settings.hpp"

#include "Bethesda/BSRenderState.hpp"
#include "Bethesda/BSShaderManager.hpp"
#include "Bethesda/TESMain.hpp"
#include "Gamebryo/NiCamera.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

namespace ShadowMaps {

namespace {

// TESMain::DrawWorld chama TESMain::DrawWorld_UpdateOffscreenBuffers (0x00871290) neste ponto.
// O original é __thiscall sem argumentos na pilha (o VS o declara como __fastcall(this, edx)).
constexpr uint32_t kHookSite        = 0x00870C3C;
constexpr uint32_t kExpectedTarget  = 0x00871290;
constexpr uint32_t kCascadeRes      = 2048;            // Fase 5: configurável
constexpr uint32_t kAtlasSize       = 2 * kCascadeRes; // 2×2 cascatas

IDirect3DTexture9* pAtlas         = nullptr;
IDirect3DSurface9* pAtlasSurface  = nullptr;
IDirect3DSurface9* pAtlasDepth    = nullptr;
uint32_t           uiOrigTarget   = 0;
uint32_t           uiLastAtlasFrame = UINT32_MAX;
bool               bLoggedFirstDraw = false;

void ReleaseResources() {
	if (pAtlasSurface) { pAtlasSurface->Release(); pAtlasSurface = nullptr; }
	if (pAtlas)        { pAtlas->Release();        pAtlas        = nullptr; }
	if (pAtlasDepth)   { pAtlasDepth->Release();   pAtlasDepth   = nullptr; }
}

bool CreateResources() {
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
	HRESULT hr = pDevice->CreateTexture(kAtlasSize, kAtlasSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F,
	                                    D3DPOOL_DEFAULT, &pAtlas, nullptr);
	if (SUCCEEDED(hr))
		hr = pAtlas->GetSurfaceLevel(0, &pAtlasSurface);
	if (SUCCEEDED(hr))
		hr = pDevice->CreateDepthStencilSurface(kAtlasSize, kAtlasSize, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0,
		                                        FALSE, &pAtlasDepth, nullptr);
	if (FAILED(hr)) {
		_MESSAGE("ERRO: não foi possível criar o atlas %ux%u (hr 0x%08X).", kAtlasSize, kAtlasSize, hr);
		ReleaseResources();
		return false;
	}
	_MESSAGE("Atlas criado: %ux%u R32F + D24S8 (%p, %p)", kAtlasSize, kAtlasSize, pAtlas, pAtlasDepth);
	return true;
}

bool IsMainCamera() {
	SceneGraph* pWorld = TESMain::GetWorldSceneGraph();
	NiCamera*   pCurrent = BSShaderManager::pCamera;
	return pWorld && pCurrent && pWorld->GetCamera() == pCurrent;
}

// Fase 1: só limpa o atlas. Salva e restaura tudo o que o Clear usa: RTs 0-3 (o Clear limpa todos
// os RTs ligados), depth-stencil, viewport, scissor e máscara de cor.
void DrawAtlas() {
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();

	IDirect3DSurface9* pOldRT[4] = {};
	IDirect3DSurface9* pOldDepth = nullptr;
	D3DVIEWPORT9       kOldViewport;
	DWORD              dwOldScissor = 0, dwOldColorWrite = 0;

	for (DWORD i = 0; i < 4; i++)
		pDevice->GetRenderTarget(i, &pOldRT[i]);  // falha (nullptr) nos slots vazios
	pDevice->GetDepthStencilSurface(&pOldDepth);
	pDevice->GetViewport(&kOldViewport);
	pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &dwOldScissor);
	pDevice->GetRenderState(D3DRS_COLORWRITEENABLE, &dwOldColorWrite);

	pDevice->SetRenderTarget(0, pAtlasSurface);
	for (DWORD i = 1; i < 4; i++)
		if (pOldRT[i])
			pDevice->SetRenderTarget(i, nullptr);
	pDevice->SetDepthStencilSurface(pAtlasDepth);
	D3DVIEWPORT9 kViewport = { 0, 0, kAtlasSize, kAtlasSize, 0.0f, 1.0f };
	pDevice->SetViewport(&kViewport);
	BSRenderState::SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE, BSRSL_NONE);
	BSRenderState::SetRenderState(D3DRS_COLORWRITEENABLE, 0xF, BSRSL_NONE);

	pDevice->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xFFFFFFFF, 1.0f, 0);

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

	if (!bLoggedFirstDraw) {
		bLoggedFirstDraw = true;
		_MESSAGE("Primeiro atlas desenhado (frame %u). RT0 anterior %p, DS anterior %p, viewport %ux%u.",
		         FrameStats::CurrentFrameID(), pOldRT[0], pOldDepth, kOldViewport.Width, kOldViewport.Height);
	}
}

void __fastcall UpdateOffscreenBuffersHook(void* apThis, void* /*edx*/) {
	const uint32_t uiFrame = FrameStats::CurrentFrameID();
	const bool     bMain   = IsMainCamera();
	bool bDrew = false, bBlocked = false;

	if (pAtlas && Settings::bEnabled.Bool() && !BSShaderManager::bIsInInterior) {
		if (uiFrame == uiLastAtlasFrame) {
			bBlocked = true;
		}
		else {
			DrawAtlas();
			uiLastAtlasFrame = uiFrame;
			bDrew = true;
		}
	}
	FrameStats::OnHook(bDrew, bBlocked, bMain);

	ThisCall(uiOrigTarget, apThis);
}

} // namespace

bool Init() {
	if (!CreateResources())
		return false;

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

} // namespace ShadowMaps
