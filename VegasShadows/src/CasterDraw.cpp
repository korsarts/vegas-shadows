#include "CasterDraw.hpp"

#include "Game/World.hpp"

#include "Bethesda/BSRenderState.hpp"
#include "Bethesda/BSShader.hpp"
#include "Gamebryo/NiD3DPixelShader.hpp"
#include "Gamebryo/NiD3DVertexShader.hpp"
#include "Gamebryo/NiDX9RenderState.hpp"
#include "Gamebryo/NiGeometry.hpp"
#include "Gamebryo/NiGeometryBufferData.hpp"
#include "Gamebryo/NiGeometryData.hpp"
#include "Gamebryo/NiVBChip.hpp"

#include <utility>

namespace CasterDraw {

namespace {

constexpr uint32_t kDrawShape  = 0xE745A0;  // NiDX9Renderer: desenha um NiTriShape já ligado
constexpr uint32_t kDrawStrips = 0xE74840;  // idem para NiTriStrips
constexpr DWORD    kMaxStreams = 4;

NiD3DVertexShaderPtr spVertexShader = nullptr;
NiD3DPixelShaderPtr  spPixelShader  = nullptr;
NiD3DVertexShaderPtr spAlphaVertexShader = nullptr;  // alpha test: UV + discard
NiD3DPixelShaderPtr  spAlphaPixelShader  = nullptr;

// Sampler s0 do alpha test (VS RenderPass.cpp:471-483): WRAP e POINT.
constexpr D3DSAMPLERSTATETYPE kSamplerStates[] = {
	D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MAGFILTER, D3DSAMP_MINFILTER, D3DSAMP_MIPFILTER,
};
constexpr DWORD kSamplerValues[] = { D3DTADDRESS_WRAP, D3DTADDRESS_WRAP, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_POINT };
static_assert(_countof(kSamplerStates) == _countof(kSamplerValues));

bool HasAlphaShaders() {
	return spAlphaVertexShader && spAlphaPixelShader && spAlphaVertexShader->m_hShader && spAlphaPixelShader->m_hShader;
}

// Render states trocados durante o pass, direto no device, e restaurados com os mesmos valores
// (D19). Pelo BSRenderState o ZFUNC não pegava: o jogo usa depth invertido e o device ficava em
// GREATEREQUAL, que com o depth limpo em 1.0 não deixava nenhum caster passar (atlas vazio).
constexpr D3DRENDERSTATETYPE kStates[] = {
	D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_CULLMODE, D3DRS_ALPHABLENDENABLE,
	D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS,
};
constexpr DWORD kPassValues[] = {
	D3DZB_TRUE, TRUE, D3DCMP_LESSEQUAL,
	D3DCULL_NONE,  // casters dos dois lados (paredes de uma face não vazam luz)
	FALSE, FALSE, FALSE, 0, 0,
};
static_assert(_countof(kStates) == _countof(kPassValues));

// NiTransform -> matriz D3D (linha) relativa à câmera (VS core/RenderManager.cpp:17-29).
void BuildWorld(const NiTransform& arXf, const NiPoint3& arCamPos, D3DXMATRIX& arOut) {
	const float s = arXf.m_fScale;
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++)
			arOut.m[r][c] = arXf.m_Rotate.m_pEntry[c][r] * s;
		arOut.m[r][3] = 0.0f;
	}
	arOut._41 = arXf.m_Translate.x - arCamPos.x;
	arOut._42 = arXf.m_Translate.y - arCamPos.y;
	arOut._43 = arXf.m_Translate.z - arCamPos.z;
	arOut._44 = 1.0f;
}

struct DeviceSnapshot {
	IDirect3DVertexShader9*      pVS   = nullptr;
	IDirect3DPixelShader9*       pPS   = nullptr;
	IDirect3DVertexDeclaration9* pDecl = nullptr;
	IDirect3DSurface9*           pRT   = nullptr;
	IDirect3DVertexBuffer9*      pVB   = nullptr;
	DWORD                        dwFVF = 0;
	DWORD                        dwCull = 0, dwZFunc = 0, dwColorWrite = 0, dwZEnable = 0, dwZWrite = 0;
	D3DVIEWPORT9                 kViewport = {};

	void Take(IDirect3DDevice9* apDevice) {
		UINT uiOffset, uiStride;
		apDevice->GetVertexShader(&pVS);
		apDevice->GetPixelShader(&pPS);
		apDevice->GetVertexDeclaration(&pDecl);
		apDevice->GetRenderTarget(0, &pRT);
		apDevice->GetStreamSource(0, &pVB, &uiOffset, &uiStride);
		apDevice->GetFVF(&dwFVF);
		apDevice->GetRenderState(D3DRS_CULLMODE, &dwCull);
		apDevice->GetRenderState(D3DRS_ZFUNC, &dwZFunc);
		apDevice->GetRenderState(D3DRS_COLORWRITEENABLE, &dwColorWrite);
		apDevice->GetRenderState(D3DRS_ZENABLE, &dwZEnable);
		apDevice->GetRenderState(D3DRS_ZWRITEENABLE, &dwZWrite);
		apDevice->GetViewport(&kViewport);
		// Só os ponteiros interessam; solta as referências já.
		for (IUnknown* p : { (IUnknown*)pVS, (IUnknown*)pPS, (IUnknown*)pDecl, (IUnknown*)pRT, (IUnknown*)pVB })
			if (p)
				p->Release();
	}
};

// Primeira geometria do primeiro frame: desenha com a função do jogo e loga o estado do device
// antes e depois, para saber se ela troca shader, declaração ou render target.
void ProbeDraw(IDirect3DDevice9* apDevice, NiDX9Renderer* apRenderer, NiGeometry* apGeo, NiGeometryBufferData* apBuff) {
	DeviceSnapshot kBefore, kAfter;
	kBefore.Take(apDevice);
	ThisCall(apGeo->IsTriStrips() ? kDrawStrips : kDrawShape, apRenderer, apGeo);
	kAfter.Take(apDevice);

	_MESSAGE("[sonda] geometria %p (%s): verts %u, tris %u, tipo %u, streams %u, stride0 %u, FVF 0x%X, decl %p, IB %p,"
	         " base %u, índices %u", apGeo, apGeo->IsTriStrips() ? "strips" : "shape", apBuff->m_uiVertCount,
	         apBuff->m_uiTriCount, apBuff->m_eType, apBuff->m_uiStreamCount,
	         apBuff->m_puiVertexStride ? apBuff->m_puiVertexStride[0] : 0, apBuff->m_uiFVF, apBuff->m_hDeclaration,
	         apBuff->m_pkIB, apBuff->m_uiBaseVertexIndex, apBuff->m_uiIndexCount);
	_MESSAGE("[sonda] nossos: VS %p PS %p", spVertexShader->m_hShader, spPixelShader->m_hShader);
	for (const auto& [pName, k] : { std::pair{ "antes ", &kBefore }, std::pair{ "depois", &kAfter } })
		_MESSAGE("[sonda] %s: VS %p PS %p decl %p FVF 0x%X RT %p VB0 %p cull %u zenable %u zwrite %u zfunc %u"
		         " colorwrite 0x%X viewport %u,%u %ux%u", pName, k->pVS, k->pPS, k->pDecl, k->dwFVF, k->pRT, k->pVB,
		         k->dwCull, k->dwZEnable, k->dwZWrite, k->dwZFunc, k->dwColorWrite, k->kViewport.X, k->kViewport.Y, k->kViewport.Width, k->kViewport.Height);
}

} // namespace

bool LoadShaders() {
	spVertexShader = BSShader::pCreateVertexShader("VegasShadows\\ISVSShadowMap.vso");
	spPixelShader  = BSShader::pCreatePixelShader("VegasShadows\\ISVSShadowMap.pso");
	if (!HasShaders()) {
		_MESSAGE("ERRO: shaders do mapa de sombra não carregados (ISVSShadowMap.vso %p, .pso %p).",
		         spVertexShader.m_pObject, spPixelShader.m_pObject);
		return false;
	}
	spAlphaVertexShader = BSShader::pCreateVertexShader("VegasShadows\\ISVSShadowMapAlpha.vso");
	spAlphaPixelShader  = BSShader::pCreatePixelShader("VegasShadows\\ISVSShadowMapAlpha.pso");
	if (!HasAlphaShaders())
		_MESSAGE("ERRO: shaders do mapa com alpha test não carregados (ISVSShadowMapAlpha); alpha desenhado opaco.");
	return true;
}

bool HasShaders() {
	return spVertexShader && spPixelShader && spVertexShader->m_hShader && spPixelShader->m_hShader;
}

uint32_t Draw(const Batch* apBatches, uint32_t auiCount, const NiPoint3& arCamPos) {
	if (!HasShaders() || !auiCount)
		return 0;
	uint32_t uiTotal = 0;
	for (uint32_t b = 0; b < auiCount; b++)
		uiTotal += uint32_t(apBatches[b].pCasters->size());
	if (!uiTotal)
		return 0;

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
	IDirect3DVertexBuffer9* pOldVB[kMaxStreams] = {};
	UINT uiOldOffset[kMaxStreams] = {}, uiOldStride[kMaxStreams] = {};
	for (DWORD i = 0; i < kMaxStreams; i++)
		pDevice->GetStreamSource(i, &pOldVB[i], &uiOldOffset[i], &uiOldStride[i]);
	IDirect3DIndexBuffer9* pOldIB = nullptr;
	pDevice->GetIndices(&pOldIB);
	float fOldVSConst[8 * 4];  // c0-c3 world, c4-c7 viewproj
	pDevice->GetVertexShaderConstantF(0, fOldVSConst, 8);
	LPDIRECT3DBASETEXTURE9 pOldTexture = pState->GetTexture(0);
	DWORD dwOldSamplers[_countof(kSamplerStates)];
	for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
		pDevice->GetSamplerState(0, kSamplerStates[i], &dwOldSamplers[i]);
	bool bTouchedSampler = false;

	// Estado do pass.
	for (uint32_t i = 0; i < _countof(kStates); i++)
		pDevice->SetRenderState(kStates[i], kPassValues[i]);
	pState->SetVertexShader(spVertexShader->m_hShader, false);
	pState->SetPixelShader(spPixelShader->m_hShader, false);

	uint32_t    uiDrawn = 0;
	DWORD       dwStreamsUsed = 0;
	static bool bProbed = false;  // sonda única: a função do jogo troca shader, declaração ou RT?
	auto DrawCaster = [&](NiGeometry* pGeo) {
		NiGeometryData*       pData = pGeo->GetModelData();
		NiGeometryBufferData* pBuff = pData ? pData->m_pkBuffData : nullptr;
		if (!pBuff || !pBuff->m_uiVertCount || !pBuff->m_ppkVBChip || pBuff->m_uiStreamCount > kMaxStreams)
			return;
		for (uint32_t s = 0; s < pBuff->m_uiStreamCount; s++) {
			NiVBChip* pChip = pBuff->m_ppkVBChip[s];
			if (!pChip || !pChip->m_pkVB)
				return;
		}

		D3DXMATRIX kWorld;
		BuildWorld(pGeo->m_kWorld, arCamPos, kWorld);
		pDevice->SetVertexShaderConstantF(0, reinterpret_cast<const float*>(&kWorld), 4);

		for (uint32_t s = 0; s < pBuff->m_uiStreamCount; s++)
			pDevice->SetStreamSource(s, pBuff->m_ppkVBChip[s]->m_pkVB, 0, pBuff->m_puiVertexStride[s]);
		if (pBuff->m_uiStreamCount > dwStreamsUsed)
			dwStreamsUsed = pBuff->m_uiStreamCount;
		if (pBuff->m_pkIB)
			pDevice->SetIndices(pBuff->m_pkIB);
		if (pBuff->m_uiFVF)
			pState->SetFVF(pBuff->m_uiFVF, false);
		else
			pState->SetDeclaration(static_cast<LPDIRECT3DVERTEXDECLARATION9>(pBuff->m_hDeclaration), false);

		// A função do jogo zera os dirty flags como se tivesse desenhado o objeto de verdade.
		const uint16_t usDirty = pData->m_usDirtyFlags;
		if (!bProbed) {
			bProbed = true;
			ProbeDraw(pDevice, pRenderer, pGeo, pBuff);
		}
		else {
			ThisCall(pGeo->IsTriStrips() ? kDrawStrips : kDrawShape, pRenderer, pGeo);
		}
		pData->m_usDirtyFlags = usDirty;
		uiDrawn++;
	};

	const bool bAlpha = HasAlphaShaders();
	for (uint32_t b = 0; b < auiCount; b++) {
		const Batch& kBatch = apBatches[b];
		if (kBatch.pCasters->empty())
			continue;
		pDevice->SetViewport(&kBatch.kViewport);
		pDevice->SetVertexShaderConstantF(4, reinterpret_cast<const float*>(kBatch.pViewProj), 4);

		// Opacos primeiro (sem discard, early-Z); sem os shaders de alpha, tudo vai como opaco.
		for (const CasterWalk::Caster& kCaster : *kBatch.pCasters)
			if (!kCaster.pAlphaTexture || !bAlpha)
				DrawCaster(kCaster.pGeometry);
		if (!bAlpha)
			continue;

		bool bAlphaPass = false;
		for (const CasterWalk::Caster& kCaster : *kBatch.pCasters) {
			if (!kCaster.pAlphaTexture)
				continue;
			if (!bAlphaPass) {
				bAlphaPass = true;
				pState->SetVertexShader(spAlphaVertexShader->m_hShader, false);
				pState->SetPixelShader(spAlphaPixelShader->m_hShader, false);
				if (!bTouchedSampler) {
					bTouchedSampler = true;
					for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
						pState->SetSamplerState(0, kSamplerStates[i], kSamplerValues[i], false);
				}
			}
			pState->SetTexture(0, kCaster.pAlphaTexture);
			DrawCaster(kCaster.pGeometry);
		}
		if (bAlphaPass) {
			pState->SetVertexShader(spVertexShader->m_hShader, false);
			pState->SetPixelShader(spPixelShader->m_hShader, false);
		}
	}

	// Restaurar.
	if (bTouchedSampler) {
		pState->SetTexture(0, pOldTexture);
		for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
			pState->SetSamplerState(0, kSamplerStates[i], dwOldSamplers[i], false);
	}
	pDevice->SetVertexShaderConstantF(0, fOldVSConst, 8);
	for (DWORD i = 0; i < kMaxStreams; i++) {
		if (pOldVB[i] || i < dwStreamsUsed)
			pDevice->SetStreamSource(i, pOldVB[i], uiOldOffset[i], uiOldStride[i]);
		if (pOldVB[i])
			pOldVB[i]->Release();
	}
	pDevice->SetIndices(pOldIB);
	if (pOldIB)
		pOldIB->Release();
	if (hOldDecl)
		pState->SetDeclaration(hOldDecl, false);
	else
		pState->SetFVF(uiOldFVF, false);
	pState->SetVertexShader(hOldVS, false);
	pState->SetPixelShader(hOldPS, false);
	for (uint32_t i = 0; i < _countof(kStates); i++)
		pDevice->SetRenderState(kStates[i], dwOld[i]);
	return uiDrawn;
}

} // namespace CasterDraw
