#include "CasterDraw.hpp"
#include "GpuTimer.hpp"
#include "PlayerBody.hpp"
#include "Settings.hpp"

#include "Game/World.hpp"

#include "Bethesda/BSRenderState.hpp"
#include "Bethesda/BSShader.hpp"
#include "Gamebryo/NiD3DPixelShader.hpp"
#include "Gamebryo/NiD3DVertexShader.hpp"
#include "Gamebryo/NiDX9RenderState.hpp"
#include "Gamebryo/NiGeometry.hpp"
#include "Gamebryo/NiGeometryBufferData.hpp"
#include "Gamebryo/NiGeometryData.hpp"
#include "Gamebryo/NiSkinData.hpp"
#include "Gamebryo/NiSkinInstance.hpp"
#include "Gamebryo/NiSkinPartition.hpp"
#include "Gamebryo/NiVBChip.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace CasterDraw {

namespace {

constexpr uint32_t kDrawShape  = 0xE745A0;  // NiDX9Renderer: desenha um NiTriShape já ligado
constexpr uint32_t kDrawStrips = 0xE74840;  // idem para NiTriStrips
constexpr uint32_t kDrawPartition = 0xE6D310;  // NiDX9Renderer: desenha uma partição skinned já ligada
constexpr uint32_t kMaxBones   = 40;        // por partição: c9..c128 (3 registradores por osso)
// Modo do depth do atlas (D78), logo depois dos ossos: (1, 0) aplica o RasterZ (D77), (0, 1) rasteriza o z verdadeiro
// (divisão 0/1 na cascata 0). Tem que bater com RasterParams em Shaders/ShadowDepth.hlsli (c129).
constexpr uint32_t kRasterReg  = 9 + kMaxBones * 3;
static_assert(kRasterReg == 129);
constexpr uint32_t kSavedVSConsts = kRasterReg + 1;  // c0-c3 world, c4-c7 viewproj, c9+ ossos ou folhas, c129 modo do depth

// Folhas SpeedTree (layout próprio, dentro da faixa salva; o VS usa c63-c130): c9 right, c10 up (eixos de
// billboard no espaço do modelo), c11 rock, c12 rustle, c13-c28 matrizes de vento, c29-c76 leafBase.
constexpr uint32_t kLeafConstBase   = 9;
constexpr uint32_t kLeafWindReg     = kLeafConstBase + 4;
constexpr uint32_t kLeafBaseReg     = kLeafWindReg + 16;
static_assert(kLeafBaseReg + World::kLeafBaseCount <= kSavedVSConsts);
// LOD de terreno: c8 área carregada relativa à câmera (por lote), c9 morph e drop (por geometria).
constexpr uint32_t kLodRangeReg = 8;
constexpr uint32_t kLodLandReg  = 9;
constexpr DWORD    kMaxStreams = 4;

NiD3DVertexShaderPtr spVertexShader = nullptr;
NiD3DPixelShaderPtr  spPixelShader  = nullptr;
NiD3DVertexShaderPtr spSkinVertexShader  = nullptr;  // skinned: ossos em c9 (PS opaco ou do alpha test)
NiD3DVertexShaderPtr spAlphaVertexShader = nullptr;  // alpha test: UV + discard
NiD3DPixelShaderPtr  spAlphaPixelShader  = nullptr;
NiD3DVertexShaderPtr spLeafVertexShader  = nullptr;  // folhas SpeedTree (PS do alpha test)
NiD3DVertexShaderPtr spLodVertexShader   = nullptr;  // LOD de terreno: morph e land drop (PS opaco)

// Sampler s0 do alpha test (VS RenderPass.cpp:471-483): WRAP e POINT.
constexpr D3DSAMPLERSTATETYPE kSamplerStates[] = {
	D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MAGFILTER, D3DSAMP_MINFILTER, D3DSAMP_MIPFILTER,
};
constexpr DWORD kSamplerValues[] = { D3DTADDRESS_WRAP, D3DTADDRESS_WRAP, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_POINT };
static_assert(_countof(kSamplerStates) == _countof(kSamplerValues));

bool HasSkinShaders() {
	return spSkinVertexShader && spSkinVertexShader->m_hShader;
}

// Paleta de ossos da partição na CPU (D22, como o RT do VS: core/RtCore.cpp:2178-2190):
// osso k = boneWorld(m_pusBones[k]) ∘ SkinToBone, 3 linhas (R·s | t) por osso, translação relativa a
// apCamPos. Sem tocar no NiSkinInstance nem no kPosAdjust do jogo. false = algum osso nulo, podre ou
// não finito (a geometria é pulada neste frame).
// Slot de osso podre (item trocado com o Pip-Boy aberto, VS core/SkinBones.h): a vtable tem que estar
// no .rdata do jogo (0x00FDF000-0x01183000), onde ficam todas as vtables da engine.
// noinline e chamada de dentro do __try de ComputePalette: o clang-cl (/EHsc) só protege as chamadas
// feitas dentro do __try, não os acessos do próprio corpo.
// abRestored: jogador em 1ª pessoa (v0.4 passo 2): osso na tabela do PlayerBody usa o mundo restaurado.
__declspec(noinline) bool ComputePaletteImpl(NiSkinInstance* apSkin, NiSkinPartition::Partition* apPart,
                                             const NiPoint3* apCamPos, float* apOut, bool abRestored) {
	{
		NiSkinData* pData = apSkin->m_spSkinData.m_pObject;
		if (!pData || !pData->m_pkBoneData || !apSkin->m_ppkBones)
			return false;
		for (uint32_t k = 0; k < apPart->m_usBones; k++) {
			const uint32_t g = apPart->m_pusBones[k];
			if (g >= pData->m_uiBones)
				return false;
			NiAVObject* pBone = apSkin->m_ppkBones[g];
			if (!pBone)
				return false;
			const uintptr_t uiVTable = *reinterpret_cast<const uintptr_t*>(pBone);
			if (uiVTable < 0x00FDF000u || uiVTable >= 0x01183000u)
				return false;
			const NiTransform* pRestored = abRestored ? PlayerBody::Find(pBone) : nullptr;
			const NiTransform& a = pRestored ? *pRestored : pBone->m_kWorld;
			const NiTransform& b = pData->m_pkBoneData[g].m_kSkinToBone;
			const float fScale = a.m_fScale * b.m_fScale;
			const float fPos[3] = { a.m_Translate.x - apCamPos->x, a.m_Translate.y - apCamPos->y,
			                        a.m_Translate.z - apCamPos->z };
			float* m = &apOut[k * 12];
			for (int r = 0; r < 3; r++) {
				for (int c = 0; c < 3; c++)
					m[r * 4 + c] = fScale * (a.m_Rotate.m_pEntry[r][0] * b.m_Rotate.m_pEntry[0][c] +
					                         a.m_Rotate.m_pEntry[r][1] * b.m_Rotate.m_pEntry[1][c] +
					                         a.m_Rotate.m_pEntry[r][2] * b.m_Rotate.m_pEntry[2][c]);
				const float t = a.m_Rotate.m_pEntry[r][0] * b.m_Translate.x + a.m_Rotate.m_pEntry[r][1] * b.m_Translate.y +
				                a.m_Rotate.m_pEntry[r][2] * b.m_Translate.z;
				m[r * 4 + 3] = fPos[r] + a.m_fScale * t;
			}
			for (int i = 0; i < 12; i++)
				if (!std::isfinite(m[i]) || fabsf(m[i]) > 1e6f)
					return false;
		}
		return true;
	}
}

bool ComputePalette(NiSkinInstance* apSkin, NiSkinPartition::Partition* apPart, const NiPoint3* apCamPos,
                    float* apOut, bool abRestored) {
	__try {
		return ComputePaletteImpl(apSkin, apPart, apCamPos, apOut, abRestored);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool HasAlphaShaders() {
	return spAlphaVertexShader && spAlphaPixelShader && spAlphaVertexShader->m_hShader && spAlphaPixelShader->m_hShader;
}

bool HasLodShaders() {
	return spLodVertexShader && spLodVertexShader->m_hShader;
}

bool HasLeafShaders() {
	return spLeafVertexShader && spLeafVertexShader->m_hShader && HasAlphaShaders();
}

// Eixos de billboard das folhas, de frente para o sol (VS core/ShadowSunCascades.cpp:296-308):
// right = Z × sol (X com o sol a pino), up = sol × right. No mundo; cada geometria os leva ao espaço do
// modelo, onde o VS das folhas monta os cartões (o VS os usa direto, o que erra com a árvore girada).
void BillboardAxes(const NiPoint3& arSunDir, D3DXVECTOR3& arRight, D3DXVECTOR3& arUp) {
	const D3DXVECTOR3 kZ(0.0f, 0.0f, 1.0f), kSun(arSunDir.x, arSunDir.y, arSunDir.z);
	D3DXVec3Cross(&arRight, &kZ, &kSun);
	if (D3DXVec3LengthSq(&arRight) < 1e-4f)
		arRight = D3DXVECTOR3(1.0f, 0.0f, 0.0f);
	D3DXVec3Normalize(&arRight, &arRight);
	D3DXVec3Cross(&arUp, &kSun, &arRight);
	D3DXVec3Normalize(&arUp, &arUp);
}

// Vetor do mundo para o espaço do modelo: Rᵀ·v (a escala não entra: os cantos já vêm no tamanho do modelo).
void ToModel(const NiTransform& arXf, const D3DXVECTOR3& arV, float* apOut) {
	for (int r = 0; r < 3; r++)
		apOut[r] = arXf.m_Rotate.m_pEntry[0][r] * arV.x + arXf.m_Rotate.m_pEntry[1][r] * arV.y +
		           arXf.m_Rotate.m_pEntry[2][r] * arV.z;
	apOut[3] = 0.0f;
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

void LogDeclarationElements(const char* apTag, void* ahDecl) {
	auto* pDecl = static_cast<IDirect3DVertexDeclaration9*>(ahDecl);
	if (!pDecl) {
		_MESSAGE("[%s] sem declaração (FVF)", apTag);
		return;
	}
	D3DVERTEXELEMENT9 kElements[MAXD3DDECLLENGTH + 1];
	UINT uiCount = 0;
	if (SUCCEEDED(pDecl->GetDeclaration(nullptr, &uiCount)) && uiCount <= _countof(kElements) &&
	    SUCCEEDED(pDecl->GetDeclaration(kElements, &uiCount))) {
		for (UINT i = 0; i < uiCount && kElements[i].Stream != 0xFF; i++)
			_MESSAGE("[%s]   elemento: stream %u offset %u tipo %u uso %u índice %u", apTag, kElements[i].Stream,
			         kElements[i].Offset, kElements[i].Type, kElements[i].Usage, kElements[i].UsageIndex);
	}
}

// Primeira partição skinned: elementos da declaração (tipos de BLENDINDICES/BLENDWEIGHT) e estado do
// device antes e depois da função de desenho do jogo.
void ProbeSkinned(IDirect3DDevice9* apDevice, NiDX9Renderer* apRenderer, NiGeometry* apGeo,
                  NiSkinPartition::Partition* apPart) {
	NiGeometryBufferData* pBuff = apPart->m_pkBuffData;
	_MESSAGE("[sonda skinned] geometria %p: partição com %u ossos, %u por vértice, %u verts, %u tris, streams %u, FVF 0x%X,"
	         " decl %p", apGeo, apPart->m_usBones, apPart->m_usBonesPerVertex, apPart->m_usVertices, apPart->m_usTriangles,
	         pBuff->m_uiStreamCount, pBuff->m_uiFVF, pBuff->m_hDeclaration);
	LogDeclarationElements("sonda skinned", pBuff->m_hDeclaration);
	DeviceSnapshot kBefore, kAfter;
	kBefore.Take(apDevice);
	ThisCall(kDrawPartition, apRenderer, pBuff, apPart, nullptr);
	kAfter.Take(apDevice);
	for (const auto& [pName, k] : { std::pair{ "antes ", &kBefore }, std::pair{ "depois", &kAfter } })
		_MESSAGE("[sonda skinned] %s: VS %p PS %p decl %p FVF 0x%X RT %p VB0 %p cull %u zfunc %u", pName, k->pVS, k->pPS,
		         k->pDecl, k->dwFVF, k->pRT, k->pVB, k->dwCull, k->dwZFunc);
}

} // namespace

void LogDeclaration(const char* apTag, void* ahDecl) {
	LogDeclarationElements(apTag, ahDecl);
}

bool LoadShaders() {
	_MESSAGE("Shaders do atlas (re)carregados.");  // uma vez na carga e uma por recarga manual (tipo 0)
	spVertexShader = BSShader::pCreateVertexShader("VegasShadows\\ISVSShadowMap.vso");
	spPixelShader  = BSShader::pCreatePixelShader("VegasShadows\\ISVSShadowMap.pso");
	if (!HasShaders()) {
		_MESSAGE("ERRO: shaders do mapa de sombra não carregados (ISVSShadowMap.vso %p, .pso %p).",
		         spVertexShader.m_pObject, spPixelShader.m_pObject);
		return false;
	}
	spSkinVertexShader = BSShader::pCreateVertexShader("VegasShadows\\ISVSShadowMapSkinned.vso");
	if (!HasSkinShaders())
		_MESSAGE("ERRO: shader do mapa skinned não carregado (ISVSShadowMapSkinned.vso); atores sem sombra.");
	spAlphaVertexShader = BSShader::pCreateVertexShader("VegasShadows\\ISVSShadowMapAlpha.vso");
	spAlphaPixelShader  = BSShader::pCreatePixelShader("VegasShadows\\ISVSShadowMapAlpha.pso");
	if (!HasAlphaShaders())
		_MESSAGE("ERRO: shaders do mapa com alpha test não carregados (ISVSShadowMapAlpha); alpha desenhado opaco.");
	spLeafVertexShader = BSShader::pCreateVertexShader("VegasShadows\\ISVSShadowMapLeaf.vso");
	if (!HasLeafShaders())
		_MESSAGE("ERRO: shader das folhas SpeedTree não carregado (ISVSShadowMapLeaf, ou falta o do alpha test); folhas sem sombra.");
	spLodVertexShader = BSShader::pCreateVertexShader("VegasShadows\\ISVSShadowMapLodLand.vso");
	if (!HasLodShaders())
		_MESSAGE("ERRO: shader do LOD de terreno não carregado (ISVSShadowMapLodLand.vso); LOD sem sombra.");
	return true;
}

bool HasShaders() {
	return spVertexShader && spPixelShader && spVertexShader->m_hShader && spPixelShader->m_hShader;
}

uint32_t Draw(const Batch* apBatches, uint32_t auiCount, const ShadowFrame& arFrame, DrawStats& arStats,
              bool abTimePasses) {
	const NiPoint3& arCamPos = arFrame.kCamPos;
	const NiPoint3& arSunDir = arFrame.kSunDir;
	arStats = {};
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
	float fOldVSConst[kSavedVSConsts * 4];
	pDevice->GetVertexShaderConstantF(0, fOldVSConst, kSavedVSConsts);
	float fOldPSConst[4];
	pDevice->GetPixelShaderConstantF(0, fOldPSConst, 1);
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
	static bool bProbedSkin = false;

	// Liga streams, IB e declaração/FVF de um buffer; false se ele não serve.
	auto BindBuffer = [&](NiGeometryBufferData* pBuff) -> bool {
		if (!pBuff || !pBuff->m_uiVertCount || !pBuff->m_ppkVBChip || pBuff->m_uiStreamCount > kMaxStreams)
			return false;
		for (uint32_t s = 0; s < pBuff->m_uiStreamCount; s++) {
			NiVBChip* pChip = pBuff->m_ppkVBChip[s];
			if (!pChip || !pChip->m_pkVB)
				return false;
		}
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
		return true;
	};

	auto DrawCaster = [&](const CasterWalk::Caster& c) {
		NiGeometry*           pGeo  = c.pGeometry;
		NiGeometryData*       pData = pGeo->GetModelData();
		NiGeometryBufferData* pBuff = pData ? pData->m_pkBuffData : nullptr;
		if (!BindBuffer(pBuff))
			return;

		// Peça sob osso restaurado do jogador em 1ª pessoa (v0.4 passo 2): o mundo do PlayerBody.
		const NiTransform* pRestored = (c.ucFlags & CasterWalk::kCasterFlag_Restored) ? PlayerBody::Find(pGeo) : nullptr;
		D3DXMATRIX kWorld;
		BuildWorld(pRestored ? *pRestored : pGeo->m_kWorld, arCamPos, kWorld);
		pDevice->SetVertexShaderConstantF(0, reinterpret_cast<const float*>(&kWorld), 4);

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

	// Skinned, geometry-major (v0.2, passo 2): por partição, a paleta de ossos em c9 é calculada uma vez e a
	// partição é desenhada em cada lote de auiBatchMask (o world já está nos ossos; a paleta é relativa a
	// arCamPos, igual em todos os lotes). afnSetBatch liga o lote b (viewport, c4, PS c0) quando ele muda.
	float fPalette[kMaxBones * 12];
	LONGLONG llPaletteTicks = 0;  // QPC acumulado nas ComputePalette (v0.2, passo 3: separa a paleta do draw)
	auto DrawSkinned = [&](NiGeometry* pGeo, bool abRestored, uint32_t auiBatchMask, auto&& afnSetBatch) {
		NiSkinInstance*  pSkin = pGeo->GetSkinInstance();
		NiSkinPartition* pPart = pSkin ? pSkin->m_spSkinPartition.m_pObject : nullptr;
		if (!pPart || !pPart->m_pkPartitions)
			return;
		auto* pDismember = pSkin->IsKindOf(*reinterpret_cast<const NiRTTI*>(World::BSDismemberSkinInstanceView::kRTTI))
		                   ? reinterpret_cast<World::BSDismemberSkinInstanceView*>(pSkin) : nullptr;
		for (uint32_t p = 0; p < pPart->m_uiPartitions; p++) {
			NiSkinPartition::Partition& kPart = pPart->m_pkPartitions[p];
			if (kPart.m_usBones > kMaxBones) {
				static bool bLogged = false;
				if (!bLogged) {
					bLogged = true;
					_MESSAGE("Aviso: partição skinned com %u ossos (máx. %u) pulada (geometria %p); outras assim não são logadas.",
					         kPart.m_usBones, kMaxBones, pGeo);
				}
				continue;
			}
			if (!kPart.m_pkBuffData || !kPart.m_pusBones || !kPart.m_usBones)
				continue;
			if (pDismember && pDismember->pPartitions && int32_t(p) < pDismember->iPartitions &&
			    !pDismember->pPartitions[p].ucEnabled)
				continue;
			arStats.uiPalettes++;
			LARGE_INTEGER kP0, kP1;
			QueryPerformanceCounter(&kP0);
			const bool bPalette = ComputePalette(pSkin, &kPart, &arCamPos, fPalette, abRestored);
			QueryPerformanceCounter(&kP1);
			llPaletteTicks += kP1.QuadPart - kP0.QuadPart;
			if (!bPalette)
				return;  // osso podre ou não finito: a geometria inteira fica de fora neste frame, em todos os lotes
			if (!BindBuffer(kPart.m_pkBuffData))
				continue;
			pDevice->SetVertexShaderConstantF(9, fPalette, kPart.m_usBones * 3);
			for (uint32_t b = 0; b < auiCount; b++) {
				if (!(auiBatchMask & (1u << b)))
					continue;
				afnSetBatch(b);
				if (!bProbedSkin) {
					bProbedSkin = true;
					ProbeSkinned(pDevice, pRenderer, pGeo, &kPart);
				}
				else {
					ThisCall(kDrawPartition, pRenderer, kPart.m_pkBuffData, &kPart, nullptr);
				}
				uiDrawn++;
			}
		}
	};

	auto BindAlphaSampler = [&]() {
		if (bTouchedSampler)
			return;
		bTouchedSampler = true;
		for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
			pState->SetSamplerState(0, kSamplerStates[i], kSamplerValues[i], false);
	};

	const bool bAlpha = HasAlphaShaders();
	const bool bSkin  = HasSkinShaders();
	const bool bLeaf  = HasLeafShaders();
	const bool bLod   = HasLodShaders();
	D3DXVECTOR3 kBillboardRight, kBillboardUp;
	BillboardAxes(arSunDir, kBillboardRight, kBillboardUp);

	// Viewport, viewproj (c4), modo do depth (c129) e slope-scaled bias (PS c0, todos os PS do atlas) do lote. Ortho de 2R em xy e z:
	// 1 texel numa rampa de 45° varia 1/res em clip z; teto em tan θ = 8.
	auto SetBatch = [&](const Batch& arBatch) {
		pDevice->SetViewport(&arBatch.kViewport);
		pDevice->SetVertexShaderConstantF(4, reinterpret_cast<const float*>(arBatch.pViewProj), 4);
		const float fRaster[4] = { arBatch.bTrueZ ? 0.0f : 1.0f, arBatch.bTrueZ ? 1.0f : 0.0f, 0.0f, 0.0f };
		pDevice->SetVertexShaderConstantF(kRasterReg, fRaster, 1);
		// Com a faixa de z maior que 2R (olho recuado, D78), a mesma rampa varia menos em clip z: o teto escala junto.
		const float fRes = float(arBatch.kViewport.Width ? arBatch.kViewport.Width : 1);
		const float fSlopeBias[4] = { fmaxf(Settings::fSlopeBias.Float(), 0.0f), 8.0f / fRes * arBatch.fDepthScale, 0.0f, 0.0f };
		pDevice->SetPixelShaderConstantF(0, fSlopeBias, 1);
	};
	// Percorre os lotes e chama afnDraw para os casters aceitos por afnWant, ligando o lote só se houver algum.
	auto ForEach = [&](auto&& afnWant, auto&& afnDraw) {
		for (uint32_t b = 0; b < auiCount; b++) {
			bool bBound = false;
			for (const CasterWalk::Caster& kCaster : *apBatches[b].pCasters) {
				if (!afnWant(kCaster))
					continue;
				if (!bBound) {
					bBound = true;
					SetBatch(apBatches[b]);
				}
				afnDraw(kCaster);
			}
		}
	};
	// Estática que vai no pass das células: nem LOD nem peça rígida de ator.
	auto IsCell = [](const CasterWalk::Caster& c) {
		return c.eSource != CasterWalk::kSrc_LodObject && c.eSource != CasterWalk::kSrc_LodLand &&
		       c.eSource != CasterWalk::kSrc_Actor;
	};

	// Pass-major (v0.2, passo 1): cada pass percorre todos os lotes, para caber num par de timestamps. Os
	// quadrantes são independentes e o depth test decide a ordem, então o atlas é o mesmo da 0.1.7.
	LARGE_INTEGER kFreq, kT0, kT1;
	QueryPerformanceFrequency(&kFreq);
	auto BeginPass = [&](uint32_t auiPass) {
		if (abTimePasses)
			GpuTimer::Begin(GpuTimer::Segment(GpuTimer::kSeg_AtlasStatic + auiPass));
		QueryPerformanceCounter(&kT0);
		return uiDrawn;
	};
	auto EndPass = [&](uint32_t auiPass, uint32_t auiDrawnBefore) {
		QueryPerformanceCounter(&kT1);
		if (abTimePasses)
			GpuTimer::End(GpuTimer::Segment(GpuTimer::kSeg_AtlasStatic + auiPass));
		arStats.uiDraws[auiPass] = uiDrawn - auiDrawnBefore;
		arStats.fCpuMs[auiPass]  = float(double(kT1.QuadPart - kT0.QuadPart) * 1000.0 / double(kFreq.QuadPart));
	};
	auto SetAlphaShaders = [&]() {
		pState->SetVertexShader(spAlphaVertexShader->m_hShader, false);
		pState->SetPixelShader(spAlphaPixelShader->m_hShader, false);
		BindAlphaSampler();
	};

	// 1) Células (estáticos, dinâmicos, terreno, troncos): opacos sem discard (early-Z), depois o alpha test.
	// Sem os shaders de alpha, o alpha vai como opaco. As peças rígidas dos atores vão no pass 2.
	uint32_t uiBefore = BeginPass(kPass_Static);
	pState->SetVertexShader(spVertexShader->m_hShader, false);
	pState->SetPixelShader(spPixelShader->m_hShader, false);
	ForEach([&](const CasterWalk::Caster& c) {
		return c.eKind == CasterWalk::kKind_Static && IsCell(c) && (!c.pAlphaTexture || !bAlpha);
	}, [&](const CasterWalk::Caster& c) { DrawCaster(c); });
	if (bAlpha) {
		bool bAlphaPass = false;
		ForEach([&](const CasterWalk::Caster& c) {
			return c.eKind == CasterWalk::kKind_Static && IsCell(c) && c.pAlphaTexture;
		}, [&](const CasterWalk::Caster& c) {
			if (!bAlphaPass) {
				bAlphaPass = true;
				SetAlphaShaders();
			}
			pState->SetTexture(0, c.pAlphaTexture);
			DrawCaster(c);
		});
	}
	EndPass(kPass_Static, uiBefore);

	// 2) Atores: peças rígidas (arma na mão, chapéu) pelo caminho estático, depois o skinned, com PS opaco ou o
	// do alpha test (cabelo).
	uiBefore = BeginPass(kPass_Actors);
	pState->SetVertexShader(spVertexShader->m_hShader, false);
	pState->SetPixelShader(spPixelShader->m_hShader, false);
	ForEach([&](const CasterWalk::Caster& c) {
		return c.eKind == CasterWalk::kKind_Static && c.eSource == CasterWalk::kSrc_Actor && (!c.pAlphaTexture || !bAlpha);
	}, [&](const CasterWalk::Caster& c) { DrawCaster(c); });
	if (bAlpha) {
		bool bAlphaPass = false;
		ForEach([&](const CasterWalk::Caster& c) {
			return c.eKind == CasterWalk::kKind_Static && c.eSource == CasterWalk::kSrc_Actor && c.pAlphaTexture;
		}, [&](const CasterWalk::Caster& c) {
			if (!bAlphaPass) {
				bAlphaPass = true;
				SetAlphaShaders();
			}
			pState->SetTexture(0, c.pAlphaTexture);
			DrawCaster(c);
		});
	}
	if (bSkin) {
		// Junta as skinned de todos os lotes, uma entrada por (geometria, lote), e ordena por (alpha, geometria,
		// lote): opacos primeiro e cada geometria contígua, com a máscara dos lotes em que entra.
		struct SkinEntry {
			NiGeometry*            pGeo;
			IDirect3DBaseTexture9* pAlpha;
			uint32_t               uiBatch;
			bool                   bRestored;
		};
		static std::vector<SkinEntry> kSkin;  // reaproveitado entre frames (só o hook usa)
		kSkin.clear();
		for (uint32_t b = 0; b < auiCount; b++)
			for (const CasterWalk::Caster& c : *apBatches[b].pCasters)
				if (c.eKind == CasterWalk::kKind_Skinned)
					kSkin.push_back({ c.pGeometry, c.pAlphaTexture, b, (c.ucFlags & CasterWalk::kCasterFlag_Restored) != 0 });
		std::sort(kSkin.begin(), kSkin.end(), [](const SkinEntry& a, const SkinEntry& b) {
			if (a.pAlpha != b.pAlpha)
				return std::less<const void*>()(a.pAlpha, b.pAlpha);
			if (a.pGeo != b.pGeo)
				return std::less<const void*>()(a.pGeo, b.pGeo);
			return a.uiBatch < b.uiBatch;
		});
		uint32_t uiBoundBatch = UINT32_MAX;
		auto SetSkinBatch = [&](uint32_t b) {
			if (b != uiBoundBatch) {
				uiBoundBatch = b;
				SetBatch(apBatches[b]);
			}
		};
		if (!kSkin.empty())
			pState->SetVertexShader(spSkinVertexShader->m_hShader, false);
		int iCut = -1;  // PS ligado: -1 nenhum, 0 opaco, 1 alpha test
		for (size_t i = 0; i < kSkin.size();) {
			const SkinEntry& kFirst = kSkin[i];
			uint32_t uiMask = 0;
			size_t   j      = i;
			for (; j < kSkin.size() && kSkin[j].pGeo == kFirst.pGeo && kSkin[j].pAlpha == kFirst.pAlpha; j++)
				uiMask |= 1u << kSkin[j].uiBatch;
			const bool bCut = kFirst.pAlpha && bAlpha;
			if (int(bCut) != iCut) {
				iCut = int(bCut);
				pState->SetPixelShader(bCut ? spAlphaPixelShader->m_hShader : spPixelShader->m_hShader, false);
			}
			if (bCut) {
				BindAlphaSampler();
				pState->SetTexture(0, kFirst.pAlpha);
			}
			DrawSkinned(kFirst.pGeo, kFirst.bRestored, uiMask, SetSkinBatch);
			i = j;
		}
	}
	EndPass(kPass_Actors, uiBefore);
	arStats.fPaletteCpuMs = float(double(llPaletteTicks) * 1000.0 / double(kFreq.QuadPart));

	// 3) Folhas SpeedTree: cartões montados no VS, recorte pela textura das folhas. Vento uma vez por pass (o
	// skinned acima usa os mesmos registradores para os ossos); eixos e leafBase por geometria.
	uiBefore = BeginPass(kPass_Leaves);
	if (bLeaf) {
		bool bLeafPass = false;
		ForEach([](const CasterWalk::Caster& c) { return c.eKind == CasterWalk::kKind_Leaf; },
		        [&](const CasterWalk::Caster& c) {
			if (!bLeafPass) {
				bLeafPass = true;
				pState->SetVertexShader(spLeafVertexShader->m_hShader, false);
				pState->SetPixelShader(spAlphaPixelShader->m_hShader, false);
				BindAlphaSampler();
				pDevice->SetVertexShaderConstantF(kLeafConstBase + 2, World::SpeedTreeRockParams(), 1);
				pDevice->SetVertexShaderConstantF(kLeafConstBase + 3, World::SpeedTreeRustleParams(), 1);
				pDevice->SetVertexShaderConstantF(kLeafWindReg, World::SpeedTreeWindMatrices(), 16);
			}
			const NiTransform& kXf = c.pGeometry->m_kWorld;
			float fAxes[8];
			ToModel(kXf, kBillboardRight, &fAxes[0]);
			ToModel(kXf, kBillboardUp, &fAxes[4]);
			pDevice->SetVertexShaderConstantF(kLeafConstBase, fAxes, 2);
			pDevice->SetVertexShaderConstantF(kLeafBaseReg, c.pLeafBase, World::kLeafBaseCount);
			pState->SetTexture(0, c.pAlphaTexture);
			DrawCaster(c);
		});
	}
	EndPass(kPass_Leaves, uiBefore);

	// 4) LOD: objetos (opacos, depois alpha test) e terreno (morph e land drop no VS, PS opaco).
	uiBefore = BeginPass(kPass_Lod);
	pState->SetVertexShader(spVertexShader->m_hShader, false);
	pState->SetPixelShader(spPixelShader->m_hShader, false);
	ForEach([&](const CasterWalk::Caster& c) {
		return c.eSource == CasterWalk::kSrc_LodObject && c.eKind == CasterWalk::kKind_Static &&
		       (!c.pAlphaTexture || !bAlpha);
	}, [&](const CasterWalk::Caster& c) { DrawCaster(c); });
	if (bAlpha) {
		bool bAlphaPass = false;
		ForEach([&](const CasterWalk::Caster& c) {
			return c.eSource == CasterWalk::kSrc_LodObject && c.eKind == CasterWalk::kKind_Static && c.pAlphaTexture;
		}, [&](const CasterWalk::Caster& c) {
			if (!bAlphaPass) {
				bAlphaPass = true;
				SetAlphaShaders();
			}
			pState->SetTexture(0, c.pAlphaTexture);
			DrawCaster(c);
		});
	}
	if (bLod) {
		bool bLodPass = false;
		ForEach([](const CasterWalk::Caster& c) { return c.eKind == CasterWalk::kKind_LodLand; },
		        [&](const CasterWalk::Caster& c) {
			if (!bLodPass) {
				bLodPass = true;
				pState->SetVertexShader(spLodVertexShader->m_hShader, false);
				pState->SetPixelShader(spPixelShader->m_hShader, false);
				pDevice->SetVertexShaderConstantF(kLodRangeReg, arFrame.fLoadedRange, 1);
			}
			const float fLod[4] = { c.fMorph, arFrame.fLodLandDrop, 0.0f, 0.0f };
			pDevice->SetVertexShaderConstantF(kLodLandReg, fLod, 1);
			DrawCaster(c);
		});
	}
	EndPass(kPass_Lod, uiBefore);

	// Restaurar.
	if (bTouchedSampler) {
		pState->SetTexture(0, pOldTexture);
		for (uint32_t i = 0; i < _countof(kSamplerStates); i++)
			pState->SetSamplerState(0, kSamplerStates[i], dwOldSamplers[i], false);
	}
	pDevice->SetVertexShaderConstantF(0, fOldVSConst, kSavedVSConsts);
	pDevice->SetPixelShaderConstantF(0, fOldPSConst, 1);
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
