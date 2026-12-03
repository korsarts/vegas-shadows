#include "FullscreenPass.hpp"

#include "Bethesda/BSRenderState.hpp"
#include "Bethesda/BSShader.hpp"
#include "Gamebryo/NiDX9RenderState.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

#include <d3dx9tex.h>

namespace FullscreenPass {

namespace {

constexpr D3DRENDERSTATETYPE kStates[] = {
	D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_CULLMODE,
	D3DRS_STENCILENABLE, D3DRS_SCISSORTESTENABLE, D3DRS_COLORWRITEENABLE,
};
constexpr DWORD kValues[] = { D3DZB_FALSE, FALSE, FALSE, FALSE, D3DCULL_NONE, FALSE, FALSE, 0xF };
static_assert(_countof(kStates) == _countof(kValues));

constexpr D3DSAMPLERSTATETYPE kSamplerStates[] = {
	D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MAGFILTER, D3DSAMP_MINFILTER, D3DSAMP_MIPFILTER,
};
constexpr DWORD kSamplerValues[] = { D3DTADDRESS_CLAMP, D3DTADDRESS_CLAMP, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE };
static_assert(_countof(kSamplerStates) == _countof(kSamplerValues));

constexpr uint32_t kMaxPSConsts = 64;

struct Vertex {
	float x, y, z, w;
	float u, v;
};

} // namespace

bool Shader::Load() {
	char cName[128];
	sprintf_s(cName, "VegasShadows\\IS%s.vso", pName);
	spVertex = BSShader::pCreateVertexShader(cName);
	sprintf_s(cName, "VegasShadows\\IS%s.pso", pName);
	spPixel = BSShader::pCreatePixelShader(cName);
	if (!IsValid())
		_MESSAGE("ERRO: shaders do pass %s não carregados (VS %p, PS %p).", pName, spVertex.m_pObject, spPixel.m_pObject);
	return IsValid();
}

bool Shader::IsValid() const {
	return spVertex && spPixel && spVertex->m_hShader && spPixel->m_hShader;
}

void Draw(const Shader& arShader, IDirect3DSurface9* apTarget, uint32_t auiWidth, uint32_t auiHeight,
          IDirect3DBaseTexture9* apTex0, IDirect3DBaseTexture9* apTex1, const float* apConstants,
          uint32_t auiConstCount) {
	if (!arShader.IsValid() || !apTarget || !auiWidth || !auiHeight)
		return;

	NiDX9Renderer*    pRenderer = NiDX9Renderer::GetSingleton();
	IDirect3DDevice9* pDevice   = pRenderer->GetD3DDevice();
	NiDX9RenderState* pState    = pRenderer->m_pkRenderState;
	IDirect3DBaseTexture9* pTextures[2] = { apTex0, apTex1 };

	// Salvar.
	IDirect3DSurface9* pOldRT = nullptr;
	pDevice->GetRenderTarget(0, &pOldRT);
	D3DVIEWPORT9 kOldViewport;
	pDevice->GetViewport(&kOldViewport);
	RECT kOldScissor;  // SetRenderTarget reseta viewport e scissor
	pDevice->GetScissorRect(&kOldScissor);
	// DrawPrimitiveUP deixa a stream 0 em NULL.
	IDirect3DVertexBuffer9* pOldVB = nullptr;
	UINT uiOldOffset = 0, uiOldStride = 0;
	pDevice->GetStreamSource(0, &pOldVB, &uiOldOffset, &uiOldStride);
	DWORD dwOldStates[_countof(kStates)];
	for (uint32_t i = 0; i < _countof(kStates); i++)
		pDevice->GetRenderState(kStates[i], &dwOldStates[i]);
	DWORD dwOldSamplers[2][_countof(kSamplerStates)];
	IDirect3DBaseTexture9* pOldTextures[2] = {};
	for (DWORD s = 0; s < 2; s++) {
		pOldTextures[s] = pState->GetTexture(s);
		for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
			pDevice->GetSamplerState(s, kSamplerStates[i], &dwOldSamplers[s][i]);
	}
	LPDIRECT3DVERTEXSHADER9      hOldVS   = pState->GetVertexShader();
	LPDIRECT3DPIXELSHADER9       hOldPS   = pState->GetPixelShader();
	LPDIRECT3DVERTEXDECLARATION9 hOldDecl = pState->GetDeclaration();
	uint32_t                     uiOldFVF = pState->GetFVF();
	// Constantes: VS c0-c1 e PS c0..auiConstCount (limitado a kMaxPSConsts).
	const uint32_t uiPSConsts = apConstants ? (auiConstCount < kMaxPSConsts ? auiConstCount : kMaxPSConsts) : 0;
	float fOldVSConst[2 * 4];
	float fOldPSConst[kMaxPSConsts * 4];
	pDevice->GetVertexShaderConstantF(0, fOldVSConst, 2);
	if (uiPSConsts)
		pDevice->GetPixelShaderConstantF(0, fOldPSConst, uiPSConsts);

	// Estado do pass.
	pDevice->SetRenderTarget(0, apTarget);
	D3DVIEWPORT9 kViewport = { 0, 0, auiWidth, auiHeight, 0.0f, 1.0f };
	pDevice->SetViewport(&kViewport);
	for (uint32_t i = 0; i < _countof(kStates); i++)
		BSRenderState::SetRenderState(kStates[i], kValues[i], BSRSL_NONE);
	for (DWORD s = 0; s < 2; s++) {
		pState->SetTexture(s, pTextures[s]);
		for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
			pState->SetSamplerState(s, kSamplerStates[i], kSamplerValues[i], false);
	}
	pState->SetVertexShader(arShader.spVertex->m_hShader, false);
	pState->SetPixelShader(arShader.spPixel->m_hShader, false);
	pState->SetFVF(D3DFVF_XYZW | D3DFVF_TEX1, false);

	// VS comum (Common.hlsli): c0 = GeometryOffset (meio pixel do D3D9), c1 = TextureOffset.
	const float fVSConst[8] = { 0.5f / auiWidth, 0.5f / auiHeight, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
	pDevice->SetVertexShaderConstantF(0, fVSConst, 2);
	if (uiPSConsts)
		pDevice->SetPixelShaderConstantF(0, apConstants, uiPSConsts);

	const Vertex kQuad[4] = {
		{ -1.0f,  1.0f, 0.0f, 1.0f, 0.0f, 0.0f },
		{  1.0f,  1.0f, 0.0f, 1.0f, 1.0f, 0.0f },
		{ -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
		{  1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f },
	};
	pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, kQuad, sizeof(Vertex));

	// Restaurar.
	pDevice->SetVertexShaderConstantF(0, fOldVSConst, 2);
	if (uiPSConsts)
		pDevice->SetPixelShaderConstantF(0, fOldPSConst, uiPSConsts);
	if (hOldDecl)
		pState->SetDeclaration(hOldDecl, false);
	else
		pState->SetFVF(uiOldFVF, false);
	pState->SetVertexShader(hOldVS, false);
	pState->SetPixelShader(hOldPS, false);
	for (DWORD s = 0; s < 2; s++) {
		pState->SetTexture(s, pOldTextures[s]);
		for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
			pState->SetSamplerState(s, kSamplerStates[i], dwOldSamplers[s][i], false);
	}
	for (uint32_t i = 0; i < _countof(kStates); i++)
		BSRenderState::SetRenderState(kStates[i], dwOldStates[i], BSRSL_NONE);
	pDevice->SetRenderTarget(0, pOldRT);
	if (pOldRT)
		pOldRT->Release();
	pDevice->SetViewport(&kOldViewport);
	pDevice->SetScissorRect(&kOldScissor);
	pDevice->SetStreamSource(0, pOldVB, uiOldOffset, uiOldStride);
	if (pOldVB)
		pOldVB->Release();
}

bool DumpRenderTarget(IDirect3DSurface9* apSurface, const char* apPath) {
	if (!apSurface)
		return false;
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
	D3DSURFACE_DESC kDesc;
	apSurface->GetDesc(&kDesc);

	IDirect3DSurface9* pSys = nullptr;
	HRESULT hr = pDevice->CreateOffscreenPlainSurface(kDesc.Width, kDesc.Height, kDesc.Format, D3DPOOL_SYSTEMMEM,
	                                                  &pSys, nullptr);
	if (SUCCEEDED(hr))
		hr = pDevice->GetRenderTargetData(apSurface, pSys);
	if (SUCCEEDED(hr))
		hr = D3DXSaveSurfaceToFileA(apPath, D3DXIFF_DDS, pSys, nullptr, nullptr);
	if (pSys)
		pSys->Release();
	_MESSAGE("Dump %s (%ux%u, formato %u): %s (hr 0x%08X)", apPath, kDesc.Width, kDesc.Height, kDesc.Format,
	         SUCCEEDED(hr) ? "ok" : "FALHOU", hr);
	return SUCCEEDED(hr);
}

} // namespace FullscreenPass
