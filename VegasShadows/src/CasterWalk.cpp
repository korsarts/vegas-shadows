#include "CasterWalk.hpp"

#include "CasterDraw.hpp"
#include "FrameStats.hpp"
#include "ShadowFrame.hpp"
#include "Game/World.hpp"

#include "Bethesda/BSShaderPPLightingProperty.hpp"
#include "Bethesda/BSShaderProperty.hpp"
#include "Gamebryo/NiAlphaProperty.hpp"
#include "Gamebryo/NiGeometry.hpp"
#include "Gamebryo/NiGeometryData.hpp"
#include "Gamebryo/NiGeometryBufferData.hpp"
#include "Gamebryo/NiDX9TextureData.hpp"
#include "Gamebryo/NiRTTI.hpp"
#include "Gamebryo/NiSkinInstance.hpp"
#include "Gamebryo/NiTexture.hpp"

#include <cmath>

namespace CasterWalk {

namespace {

using World::TESObjectCELL;
using World::TESObjectREFR;

// Caixas das 4 cascatas em espaço relativo à câmera.
struct LightBoxes {
	const ShadowFrame* pFrame;
	float              fMinRadius[kCascadeCount];

	// Máscara das cascatas (dentro de auiMask) cuja caixa contém a esfera e em que ela não é
	// pequena demais. Em z só corta o lado longe: o que fica entre o sol e o olho ainda faz
	// sombra (o VS do mapa achata em z = 0). Sem bound, passa em todas.
	uint32_t Test(const NiBound* apBound, uint32_t auiMask, bool abCheckSize, bool& arbSmall) const {
		arbSmall = false;
		if (!apBound)
			return auiMask;
		const float fR = apBound->m_fRadius;
		const NiPoint3& kCam = pFrame->kCamPos;
		const D3DXVECTOR3 kRel(apBound->m_kCenter.x - kCam.x, apBound->m_kCenter.y - kCam.y,
		                       apBound->m_kCenter.z - kCam.z);
		uint32_t uiOut = 0;
		bool     bAnyInside = false;
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			if (!(auiMask & (1u << i)))
				continue;
			const ShadowCascade& c = pFrame->kCascades[i];
			D3DXVECTOR3 v;
			D3DXVec3TransformCoord(&v, &kRel, &c.kLightView);
			if (fabsf(v.x) > c.fRadius + fR || fabsf(v.y) > c.fRadius + fR || -v.z - fR > 2.0f * c.fRadius)
				continue;  // olhando para -z (RH)
			bAnyInside = true;
			if (abCheckSize && fR < fMinRadius[i])
				continue;
			uiOut |= 1u << i;
		}
		arbSmall = bAnyInside && !uiOut;
		return uiOut;
	}
};

bool HasFlag(const BSShaderProperty* apProp, uint32_t auiFlag) {
	return (apProp->ulFlags[auiFlag >> 5].GetField() & (1u << (auiFlag & 31))) != 0;
}

bool IsFinite(const NiPoint3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

static_assert(offsetof(BSShaderPPLightingProperty, ppTextures) == 0xAC);  // VS LayoutCheck.h:70

// Difusa (ppTextures[0]) para o alpha test, ou nullptr (VS core/RenderPass.cpp:466-483).
// Só lê se a propriedade for mesmo um BSShaderPPLightingProperty (RTTI): um BSShaderLightingProperty
// (0x7C bytes) também pode ter m_eShaderType = PROP_Lighting, e +0xAC sairia do objeto.
IDirect3DBaseTexture9* DiffuseTexture(BSShaderProperty* apShade) {
	if (!apShade->IsKindOf<BSShaderPPLightingProperty>())
		return nullptr;
	auto* pLighting = static_cast<BSShaderPPLightingProperty*>(apShade);
	NiPointer<NiTexture>* pSlot = pLighting->ppTextures[0];
	NiTexture* pTexture = pSlot ? pSlot->m_pObject : nullptr;
	NiDX9TextureData* pData = pTexture ? pTexture->GetDX9RendererData() : nullptr;
	return pData ? pData->m_pkD3DTexture : nullptr;
}

// -1 = aceita (arpAlphaTexture com a difusa se houver alpha test); senão o motivo do descarte.
// Terreno: aceito pelo flag BSSP_LANDSCAPE, sem o teste de explodidos (VS isenta o land).
// abBranches: troncos e galhos SpeedTree aceitos (como estáticos opacos, sem vento). arbBranch = é um.
int32_t TestGeometry(NiGeometry* apGeo, bool abLand, bool abBranches, IDirect3DBaseTexture9*& arpAlphaTexture,
                     bool& arbBranch) {
	arpAlphaTexture = nullptr;
	arbBranch       = false;
	NiGeometryData* pData = apGeo->GetModelData();
	if (!apGeo->GetShader() || !pData || !pData->m_pkBuffData || !pData->m_pkBuffData->m_uiVertCount)
		return kReject_NoBuffer;
	if (apGeo->GetSkinInstance())
		return kReject_Skinned;

	auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
	if (!pShade)
		return kReject_ShaderType;
	if (abLand) {
		if (!HasFlag(pShade, BSSP_LANDSCAPE))
			return kReject_ShaderType;
		return -1;
	}
	switch (pShade->m_eShaderType) {
	case NiShadeProperty::PROP_Lighting:
	case NiShadeProperty::PROP_PPLighting:
	case NiShadeProperty::PROP_Lighting30:
		break;
	case NiShadeProperty::PROP_SpeedTreeBranch:
		if (!abBranches)
			return kReject_ShaderType;
		arbBranch = true;
		break;
	default:
		return kReject_ShaderType;
	}
	if (HasFlag(pShade, BSSP_SKINNED))
		return kReject_Skinned;
	if (HasFlag(pShade, BSSP_REFRACTION) || HasFlag(pShade, BSSP_FIRE_REFRACTION) || HasFlag(pShade, BSSP_DECAL) ||
	    HasFlag(pShade, BSSP_DYNAMIC_DECAL) || HasFlag(pShade, BSSP_ALPHA_DECAL) || HasFlag(pShade, BSSP_1ST_PERSON))
		return kReject_ShaderFlags;

	// Alpha test: discard pela difusa. Blend puro (vidro, poeira) não faz sombra. Sem difusa, opaco (VS).
	if (NiAlphaProperty* pAlpha = apGeo->GetAlphaProperty()) {
		if (pAlpha->HasAlphaTest())
			arpAlphaTexture = DiffuseTexture(pShade);
		else if (pAlpha->GetAlphaBlending())
			return kReject_Alpha;
	}

	// Atores explodidos e afins (VS core/ShadowManagerInternal.h:46-54).
	const float fScale = apGeo->m_kWorld.m_fScale;
	if (!std::isfinite(fScale) || fabsf(fScale) > 1000.0f)
		return kReject_Exploded;
	if (const NiBound* pBound = apGeo->m_pWorldBound)
		if (!std::isfinite(pBound->m_fRadius) || pBound->m_fRadius > 1e6f || !IsFinite(pBound->m_kCenter))
			return kReject_Exploded;
	return -1;
}

bool IsLeaf(NiGeometry* apGeo) {
	auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
	return pShade && pShade->m_eShaderType == NiShadeProperty::PROP_SpeedTreeLeaf;
}

// Dados da folha: leafBase da propriedade e textura das folhas do BSTreeNode (avô da geometria),
// como o VS (core/RenderPass.cpp:666-680). Offsets de uma fonte só: o nó tem que ser um objeto da
// engine (vtable no .rdata) e um fade node. noinline e chamada de dentro do __try de ReadLeafData:
// o clang-cl só protege as chamadas feitas dentro do __try (lição da 0.0.12).
__declspec(noinline) bool ReadLeafDataImpl(NiGeometry* apGeo, const float*& arpLeafBase, IDirect3DBaseTexture9*& arpTexture,
                                           World::BSTreeNodeView*& arpNode) {
	auto* pShade = reinterpret_cast<World::SpeedTreeLeafShaderPropertyView*>(apGeo->GetShadeProperty<BSShaderProperty>());
	World::SpeedTreeLeafData* pLeafData = pShade ? pShade->pLeafData : nullptr;
	arpLeafBase = pLeafData ? pLeafData->pLeafBase : nullptr;
	NiNode* pLeaves = apGeo->m_pkParent;
	NiNode* pTree   = pLeaves ? pLeaves->m_pkParent : nullptr;
	if (!arpLeafBase || !World::IsGameObject(pTree) || !pTree->IsFadeNode())
		return false;
	// O nó das folhas é o 2º filho do BSTreeNode (VS Hooks/Shadows.cpp:35-38): sem RTTI do BSTreeNode,
	// isso separa a árvore de um BSFadeNode comum (menor que 0xE4).
	if (pTree->m_kChildren.m_usSize < 2 || pTree->m_kChildren.m_pBase[1] != pLeaves)
		return false;
	// O Draw copia os 48 float4 para o device fora do __try: as duas pontas têm que ser legíveis aqui.
	volatile float fProbe = arpLeafBase[0] + arpLeafBase[World::kLeafBaseCount * 4 - 1];
	(void)fProbe;
	arpNode = static_cast<World::BSTreeNodeView*>(pTree);
	World::BSTreeModelView* pModel = arpNode->pTreeModel;
	if (!World::IsGameObject(pModel))
		return false;
	NiTexture* pTexture = pModel->pLeavesTexture;
	NiDX9TextureData* pData = World::IsGameObject(pTexture) ? pTexture->GetDX9RendererData() : nullptr;
	if (!World::IsGameObject(pData))
		return false;
	arpTexture = pData ? pData->m_pkD3DTexture : nullptr;
	return arpTexture != nullptr;
}

bool ReadLeafData(NiGeometry* apGeo, const float*& arpLeafBase, IDirect3DBaseTexture9*& arpTexture,
                  World::BSTreeNodeView*& arpNode) {
	arpLeafBase = nullptr;
	arpTexture  = nullptr;
	arpNode     = nullptr;
	__try {
		return ReadLeafDataImpl(apGeo, arpLeafBase, arpTexture, arpNode);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// Folha SpeedTree: buffer próprio, sem flags que a excluam, com leafBase e textura (sem textura não há
// recorte e o cartão sairia em bloco: fica de fora).
int32_t TestLeaf(NiGeometry* apGeo, IDirect3DBaseTexture9*& arpTexture, const float*& arpLeafBase) {
	NiGeometryData* pData = apGeo->GetModelData();
	if (!apGeo->GetShader() || !pData || !pData->m_pkBuffData || !pData->m_pkBuffData->m_uiVertCount)
		return kReject_NoBuffer;
	World::BSTreeNodeView* pNode = nullptr;
	const bool bOk = ReadLeafData(apGeo, arpLeafBase, arpTexture, pNode);

	static bool bLogged = false;  // uma vez: ponteiros e declaração da primeira folha
	if (!bLogged) {
		bLogged = true;
		_MESSAGE("Folha SpeedTree: primeira geometria %p (%s), nó da árvore %p, leafBase %p, textura %p, verts %u,"
		         " streams %u, FVF 0x%X -> %s", apGeo, apGeo->IsTriStrips() ? "strips" : "shape", pNode, arpLeafBase,
		         arpTexture, pData->m_pkBuffData->m_uiVertCount, pData->m_pkBuffData->m_uiStreamCount,
		         pData->m_pkBuffData->m_uiFVF, bOk ? "aceita" : "descartada");
		CasterDraw::LogDeclaration("Folha SpeedTree", pData->m_pkBuffData->m_hDeclaration);
		if (arpLeafBase && bOk)
			_MESSAGE("Folha SpeedTree: leafBase[0] (%.2f, %.2f, %.2f, %.2f), [1] (%.2f, %.2f, %.2f, %.2f)", arpLeafBase[0],
			         arpLeafBase[1], arpLeafBase[2], arpLeafBase[3], arpLeafBase[4], arpLeafBase[5], arpLeafBase[6],
			         arpLeafBase[7]);
	}
	if (!bOk)
		return kReject_TreeData;

	if (const NiBound* pBound = apGeo->m_pWorldBound)
		if (!std::isfinite(pBound->m_fRadius) || pBound->m_fRadius > 1e6f || !IsFinite(pBound->m_kCenter))
			return kReject_Exploded;
	return -1;
}

// Geometria skinned de um ator: mesmos filtros de material, sem exigir o buffer da própria geometria
// (cada partição tem o seu). Cabelo (PROP_Hair) entra.
int32_t TestSkinned(NiGeometry* apGeo, IDirect3DBaseTexture9*& arpAlphaTexture) {
	arpAlphaTexture = nullptr;
	NiSkinInstance* pSkin = apGeo->GetSkinInstance();
	NiSkinPartition* pPartition = pSkin->m_spSkinPartition.m_pObject;
	if (!apGeo->GetShader() || !pSkin->m_spSkinData.m_pObject || !pSkin->m_ppkBones || !pPartition ||
	    !pPartition->m_uiPartitions || !pPartition->m_pkPartitions)
		return kReject_NoBuffer;

	auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
	if (!pShade)
		return kReject_ShaderType;
	switch (pShade->m_eShaderType) {
	case NiShadeProperty::PROP_Lighting:
	case NiShadeProperty::PROP_PPLighting:
	case NiShadeProperty::PROP_Lighting30:
	case NiShadeProperty::PROP_Hair:
		break;
	default:
		return kReject_ShaderType;
	}
	if (HasFlag(pShade, BSSP_REFRACTION) || HasFlag(pShade, BSSP_FIRE_REFRACTION) || HasFlag(pShade, BSSP_DECAL) ||
	    HasFlag(pShade, BSSP_DYNAMIC_DECAL) || HasFlag(pShade, BSSP_ALPHA_DECAL) || HasFlag(pShade, BSSP_1ST_PERSON))
		return kReject_ShaderFlags;

	// Desmembrado sem nenhuma partição visível.
	if (pSkin->IsKindOf(*reinterpret_cast<const NiRTTI*>(World::BSDismemberSkinInstanceView::kRTTI)) &&
	    !reinterpret_cast<World::BSDismemberSkinInstanceView*>(pSkin)->ucIsRenderable)
		return kReject_NoBuffer;

	if (NiAlphaProperty* pAlpha = apGeo->GetAlphaProperty()) {
		if (pAlpha->HasAlphaTest())
			arpAlphaTexture = DiffuseTexture(pShade);
		else if (pAlpha->GetAlphaBlending())
			return kReject_Alpha;
	}

	const float fScale = apGeo->m_kWorld.m_fScale;
	if (!std::isfinite(fScale) || fabsf(fScale) > 1000.0f)
		return kReject_Exploded;
	return -1;
}

// Nós 3D dos atores das ProcessLists (high e middle-high), sem o jogador (VS ShadowCharacterAndRefl.cpp:38-58).
// noinline e chamada de dentro do __try de CollectActorNodes: o clang-cl (/EHsc) só protege as chamadas
// feitas dentro do __try, não os acessos do próprio corpo.
__declspec(noinline) uint32_t CollectActorNodesImpl(NiNode** appOut, uint32_t auiMax, World::TESObjectREFR* apPlayer) {
	uint32_t n = 0;
	{
		World::ProcessLists* pLists = World::ProcessLists::Get();
		World::TESObjectREFR** ppActors = pLists->ppActors;
		for (uint32_t uiLevel = 0; ppActors && uiLevel < 2; uiLevel++) {
			const uint32_t uiBegin = pLists->uiBegin[uiLevel], uiEnd = pLists->uiEnd[uiLevel];
			if (uiEnd < uiBegin || uiEnd - uiBegin > 4096)
				continue;
			for (uint32_t i = uiBegin; i < uiEnd && n < auiMax; i++) {
				World::TESObjectREFR* pActor = ppActors[i];
				if (!pActor || pActor == apPlayer ||
				    (pActor->uiFlags & (World::TESForm::kFlag_Disabled | World::TESForm::kFlag_NotCastShadows)))
					continue;
				World::TESForm* pBase = pActor->pBaseForm;
				if (!pBase || (pBase->ucFormType != World::TESForm::kType_NPC &&
				               pBase->ucFormType != World::TESForm::kType_Creature))
					continue;
				if (NiNode* pNode = pActor->GetNode())
					appOut[n++] = pNode;
			}
		}
	}
	return n;
}

uint32_t CollectActorNodes(NiNode** appOut, uint32_t auiMax, World::TESObjectREFR* apPlayer) {
	uint32_t n = 0;
	__try {
		n = CollectActorNodesImpl(appOut, auiMax, apPlayer);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		static bool bLogged = false;
		if (!bLogged) {
			bLogged = true;
			_MESSAGE("ERRO: leitura das ProcessLists falhou (uma vez); atores deste frame ignorados.");
		}
		n = 0;
	}
	return n;
}

constexpr uint32_t kAllCascades = (1u << kCascadeCount) - 1;

// --- Diagnóstico do terreno (0.0.14) ---------------------------------------------------------------
// Enquanto nenhum terreno foi aceito, despeja a estrutura do nó raiz de uma célula nova a cada
// kLandDumpEvery frames, até kLandDumpMax células. A leitura toda fica num Impl noinline chamado de
// dentro do __try (a estrutura é justamente o que está em dúvida).
constexpr uint32_t kLandDumpMax   = 12;
constexpr uint32_t kLandDumpEvery = 120;
constexpr uint32_t kLandDumpLines = 40;  // linhas da subárvore do terreno por célula

bool g_bLandAccepted = false;  // algum terreno já foi aceito: para os dumps

const char* RejectName(int32_t aiReject) {
	static const char* const kNames[kReject_Count] = { "sem buffer", "skinned", "alpha", "shader", "flags", "explodido", "árvore sem dados" };
	return aiReject < 0 ? "aceita" : aiReject < int32_t(kReject_Count) ? kNames[aiReject] : "?";
}

void DumpLandObject(NiAVObject* apObject, const LightBoxes& arBoxes, uint32_t auiDepth, uint32_t& aruiLines) {
	if (!apObject || aruiLines >= kLandDumpLines)
		return;
	aruiLines++;
	bool bSmall;
	const uint32_t uiMask = arBoxes.Test(apObject->m_pWorldBound, kAllCascades, false, bSmall);
	const bool bCulled = (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) != 0;
	const float fRadius = apObject->m_pWorldBound ? apObject->m_pWorldBound->m_fRadius : -1.0f;
	NiNode* pNode = apObject->IsNode();

	if (NiGeometry* pGeo = apObject->IsGeometry()) {
		auto* pShade = pGeo->GetShadeProperty<BSShaderProperty>();
		NiGeometryData* pData = pGeo->GetModelData();
		NiGeometryBufferData* pBuff = pData ? pData->m_pkBuffData : nullptr;
		IDirect3DBaseTexture9* pAlpha = nullptr;
		bool bBranch = false;
		const int32_t iAsLand   = TestGeometry(pGeo, true, false, pAlpha, bBranch);
		const int32_t iAsStatic = TestGeometry(pGeo, false, false, pAlpha, bBranch);
		_MESSAGE("[terreno] %*s%s %p culled %s raio %.0f máscara %X | shade %p (%s) tipo %u índice %u flags %08X %08X landscape %s"
		         " | dados %p buffer %p verts %u streams %u skin %p | como terreno: %s, como estático: %s",
		         int(auiDepth * 2), "", apObject->GetRTTIName(), apObject, bCulled ? "sim" : "não", fRadius, uiMask, pShade,
		         pShade ? pShade->GetRTTIName() : "-", pShade ? uint32_t(pShade->m_eShaderType) : 0u,
		         pShade ? pShade->uiShaderIndex : 0u, pShade ? pShade->ulFlags[0].GetField() : 0u,
		         pShade ? pShade->ulFlags[1].GetField() : 0u, pShade && HasFlag(pShade, BSSP_LANDSCAPE) ? "sim" : "não",
		         pData, pBuff, pBuff ? pBuff->m_uiVertCount : 0u, pBuff ? pBuff->m_uiStreamCount : 0u,
		         pGeo->GetSkinInstance(), RejectName(iAsLand), RejectName(iAsStatic));
		return;
	}
	_MESSAGE("[terreno] %*s%s %p culled %s raio %.0f máscara %X filhos %u", int(auiDepth * 2), "",
	         apObject->GetRTTIName(), apObject, bCulled ? "sim" : "não", fRadius, uiMask,
	         pNode ? uint32_t(pNode->m_kChildren.m_usSize) : 0u);
	if (!pNode || auiDepth >= 4)
		return;
	for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize && aruiLines < kLandDumpLines; i++)
		DumpLandObject(pNode->m_kChildren.m_pBase[i], arBoxes, auiDepth + 1, aruiLines);
}

__declspec(noinline) void DumpLandCellImpl(TESObjectCELL* apCell, const LightBoxes& arBoxes, uint32_t auiLandMask) {
	const uint32_t uiFormID = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(apCell) + 0x0C);
	NiNode* pRoot = apCell->GetNode();
	_MESSAGE("[terreno] célula %p form %08X: renderData %p, raiz %p (%s), filhos size %u esize %u max %u, máscara do terreno %X",
	         apCell, uiFormID, apCell->pRenderData, pRoot, pRoot ? pRoot->GetRTTIName() : "-",
	         pRoot ? uint32_t(pRoot->m_kChildren.m_usSize) : 0u, pRoot ? uint32_t(pRoot->m_kChildren.m_usESize) : 0u,
	         pRoot ? uint32_t(pRoot->m_kChildren.m_usMaxSize) : 0u, auiLandMask);
	if (!pRoot)
		return;
	const uint32_t uiChildren = pRoot->m_kChildren.m_usSize < 16 ? pRoot->m_kChildren.m_usSize : 16;
	for (uint32_t i = 0; i < uiChildren; i++) {
		NiAVObject* pChild = pRoot->m_kChildren.m_pBase[i];
		if (!pChild) {
			_MESSAGE("[terreno]   filho %u: nulo", i);
			continue;
		}
		bool bSmall;
		const uint32_t uiMask = arBoxes.Test(pChild->m_pWorldBound, kAllCascades, false, bSmall);
		NiNode* pNode = pChild->IsNode();
		const NiBound* pBound = pChild->m_pWorldBound;
		_MESSAGE("[terreno]   filho %u: %s %p culled %s filhos %u centro (%.0f, %.0f, %.0f) raio %.0f máscara %X", i,
		         pChild->GetRTTIName(), pChild, (pChild->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? "sim" : "não",
		         pNode ? uint32_t(pNode->m_kChildren.m_usSize) : 0u, pBound ? pBound->m_kCenter.x : 0.0f,
		         pBound ? pBound->m_kCenter.y : 0.0f, pBound ? pBound->m_kCenter.z : 0.0f, pBound ? pBound->m_fRadius : -1.0f,
		         uiMask);
	}
	if (pRoot->m_kChildren.m_usSize > TESObjectCELL::kNode_Land) {
		_MESSAGE("[terreno]   subárvore do filho %u:", TESObjectCELL::kNode_Land);
		uint32_t uiLines = 0;
		DumpLandObject(pRoot->m_kChildren.m_pBase[TESObjectCELL::kNode_Land], arBoxes, 2, uiLines);
		if (uiLines >= kLandDumpLines)
			_MESSAGE("[terreno]   (subárvore cortada em %u linhas)", kLandDumpLines);
	}
}

void DumpLandCell(TESObjectCELL* apCell, const LightBoxes& arBoxes, uint32_t auiLandMask) {
	__try {
		DumpLandCellImpl(apCell, arBoxes, auiLandMask);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		_MESSAGE("[terreno] ERRO: leitura da célula %p falhou no meio do dump.", apCell);
	}
}

// Uma célula nova a cada kLandDumpEvery frames, enquanto nenhum terreno foi aceito.
void MaybeDumpLand(TESObjectCELL* apCell, const LightBoxes& arBoxes, uint32_t auiLandMask) {
	static TESObjectCELL* apDumped[kLandDumpMax];
	static uint32_t       uiDumped    = 0;
	static uint32_t       uiLastFrame = 0;
	if (g_bLandAccepted || uiDumped >= kLandDumpMax)
		return;
	const uint32_t uiFrame = FrameStats::CurrentFrameID();
	if (uiDumped && uiFrame - uiLastFrame < kLandDumpEvery)
		return;
	for (uint32_t i = 0; i < uiDumped; i++)
		if (apDumped[i] == apCell)
			return;
	apDumped[uiDumped++] = apCell;
	uiLastFrame = uiFrame;
	DumpLandCell(apCell, arBoxes, auiLandMask);
}

class Walker {
public:
	Walker(const ShadowFrame& arFrame, const Options& arOptions, CasterLists& arOut, Stats& arStats)
		: rOut(arOut), rStats(arStats), uiTreeBits(arOptions.uiTreeBits) {
		const uint32_t uiTerrain = arOptions.uiTerrainCascades > kCascadeCount ? kCascadeCount : arOptions.uiTerrainCascades;
		uiLandMask = kAllCascades & ~((1u << (kCascadeCount - uiTerrain)) - 1);
		kBoxes.pFrame = &arFrame;
		for (uint32_t i = 0; i < kCascadeCount; i++)
			kBoxes.fMinRadius[i] = arOptions.fMinRadiusTexels * arFrame.kCascades[i].fTexelWorld * (i >= 2 ? 10.0f : 1.0f);
	}

	// Ator: culling só pela raiz (o bound da geometria skinned fica velho); os filhos herdam a máscara.
	// Retorna o número de geometrias skinned aceitas.
	uint32_t WalkActor(NiNode* apRoot) {
		if (!apRoot || (apRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
			return 0;
		if (apRoot->IsFadeNode() && static_cast<World::BSFadeNodeView*>(apRoot)->fFadeAlpha < 0.25f)
			return 0;  // ator sumindo (fade) não faz sombra inteira
		bool bSmall;
		const uint32_t uiMask = kBoxes.Test(apRoot->m_pWorldBound, kAllCascades, false, bSmall);
		if (!uiMask)
			return 0;
		rStats.uiActors++;
		const uint32_t uiBefore = rStats.uiSkinned;
		bActor = true;
		WalkTree(apRoot, uiMask);
		bActor = false;
		return rStats.uiSkinned - uiBefore;
	}

	void WalkCell(TESObjectCELL* apCell) {
		if (!apCell)
			return;
		rStats.uiCells++;
		WalkLand(apCell);
		for (auto* pEntry = &apCell->kObjects.kHead; pEntry; pEntry = pEntry->pNext) {
			TESObjectREFR* pRef = pEntry->pItem;
			if (!pRef || (pRef->uiFlags & World::TESForm::kFlag_NotCastShadows))
				continue;
			if (World::TESForm* pBase = pRef->pBaseForm) {
				uint8_t ucType = pBase->ucFormType;
				if (ucType == World::TESForm::kType_NPC || ucType == World::TESForm::kType_Creature ||
				    ucType == World::TESForm::kType_LeveledCreature)
					continue;  // atores: passo 4
				if (ucType == World::TESForm::kType_Land)
					continue;  // o terreno vem do nó da célula (WalkLand)
			}
			NiNode* pRoot = pRef->GetNode();
			if (!pRoot || (pRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
				continue;
			rStats.uiRefs++;
			bool bSmall;
			uint32_t uiMask = kBoxes.Test(pRoot->m_pWorldBound, kAllCascades, false, bSmall);
			if (!uiMask) {
				rStats.uiRefsCulled++;
				continue;
			}
			WalkTree(pRoot, uiMask);
		}
	}

private:
	struct Entry {
		NiAVObject* pObject;
		uint32_t    uiMask;
	};

	CasterLists& rOut;
	Stats&       rStats;
	LightBoxes   kBoxes;
	uint32_t     uiTreeBits;
	uint32_t     uiLandMask = 0;
	bool         bLand      = false;  // percorrendo o nó do terreno: sem raio mínimo
	bool         bActor     = false;  // percorrendo um ator: filhos herdam a máscara da raiz

	// Terreno: filho kNode_Land do nó raiz da célula (VS core/ShadowSunCascades.cpp:109-120), que também
	// passa a máscara direto para os filhos.
	void WalkLand(TESObjectCELL* apCell) {
		if (!uiLandMask)
			return;
		LandStats& rLand = rStats.kLand;
		rLand.uiCells++;
		MaybeDumpLand(apCell, kBoxes, uiLandMask);
		NiNode* pRoot = apCell->GetNode();
		if (!pRoot) {
			rLand.uiNoRoot++;
			return;
		}
		if (pRoot->m_kChildren.m_usSize <= TESObjectCELL::kNode_Land) {
			rLand.uiFewChildren++;
			return;
		}
		NiAVObject* pLand = pRoot->m_kChildren.m_pBase[TESObjectCELL::kNode_Land];
		NiNode* pLandNode = pLand ? pLand->IsNode() : nullptr;
		if (!pLandNode) {
			rLand.uiNoLandNode++;
			return;
		}
		if (pLandNode->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) {
			rLand.uiCulled++;
			return;
		}
		// Sem teste de caixa aqui: o bound dos nós de categoria da célula fica em (0,0,0) com raio 1
		// (9º teste, 0.0.14). Os BSMultiBoundNode filhos têm bound certo e são podados em ChildMask.
		rLand.uiWalked++;
		bLand = true;
		WalkTree(pLandNode, uiLandMask);
		bLand = false;
	}

	static inline std::vector<Entry> kStack;  // reaproveitada entre frames (só o hook usa)

	// Uma vez: tipo de shader e flags do primeiro terreno aceito (conferir em runtime).
	// Uma vez: declaração do primeiro tronco/galho SpeedTree aceito.
	static void LogBranchOnce(NiGeometry* apGeo) {
		static bool bLogged = false;
		if (bLogged)
			return;
		bLogged = true;
		NiGeometryBufferData* pBuff = apGeo->GetModelData()->m_pkBuffData;
		_MESSAGE("Tronco SpeedTree: primeira geometria %p (%s), verts %u, streams %u, FVF 0x%X, raio %.0f.", apGeo,
		         apGeo->IsTriStrips() ? "strips" : "shape", pBuff->m_uiVertCount, pBuff->m_uiStreamCount, pBuff->m_uiFVF,
		         apGeo->m_pWorldBound ? apGeo->m_pWorldBound->m_fRadius : 0.0f);
		CasterDraw::LogDeclaration("Tronco SpeedTree", pBuff->m_hDeclaration);
	}

	static void LogLandOnce(NiGeometry* apGeo) {
		static bool bLogged = false;
		if (bLogged)
			return;
		bLogged = true;
		auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
		NiGeometryBufferData* pBuff = apGeo->GetModelData()->m_pkBuffData;
		_MESSAGE("Terreno: primeira geometria %p (%s), shader tipo %u índice %u, verts %u, streams %u, raio %.0f.", apGeo,
		         apGeo->IsTriStrips() ? "strips" : "shape", pShade ? uint32_t(pShade->m_eShaderType) : 0u,
		         pShade ? pShade->uiShaderIndex : 0u, pBuff->m_uiVertCount, pBuff->m_uiStreamCount,
		         apGeo->m_pWorldBound ? apGeo->m_pWorldBound->m_fRadius : 0.0f);
	}

	// Máscara do filho dentro da do pai; 0 = desligado, pequeno demais ou fora de todas as caixas.
	uint32_t ChildMask(NiAVObject* apObject, uint32_t auiParentMask) {
		if (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) {
			rStats.kLand.uiPrunedCulled += bLand;
			return 0;
		}
		if (bActor)
			return auiParentMask;
		bool bSmall;
		uint32_t uiMask = kBoxes.Test(apObject->m_pWorldBound, auiParentMask, !bLand, bSmall);
		if (bSmall)
			rStats.uiSmall++;
		if (!uiMask)
			rStats.kLand.uiPrunedOutside += bLand;
		return uiMask;
	}

	void WalkTree(NiNode* apRoot, uint32_t auiMask) {
		kStack.clear();
		kStack.push_back({ apRoot, auiMask });
		while (!kStack.empty()) {
			const Entry kEntry = kStack.back();
			kStack.pop_back();
			NiAVObject* pObject = kEntry.pObject;

			if (NiGeometry* pGeo = pObject->IsGeometry()) {
				IDirect3DBaseTexture9* pAlphaTexture = nullptr;
				const float*           pLeafBase     = nullptr;
				CasterKind             eKind         = kKind_Static;
				bool                   bBranch       = false;
				int32_t                iReject;
				if (bActor && pGeo->GetSkinInstance()) {
					eKind   = kKind_Skinned;
					iReject = TestSkinned(pGeo, pAlphaTexture);
				}
				else if (!bLand && IsLeaf(pGeo)) {
					eKind   = kKind_Leaf;
					iReject = (uiTreeBits & kTrees_Leaves) ? TestLeaf(pGeo, pAlphaTexture, pLeafBase) : kReject_ShaderType;
				}
				else {
					iReject = TestGeometry(pGeo, bLand, (uiTreeBits & kTrees_Branches) != 0, pAlphaTexture, bBranch);
				}
				rStats.kLand.uiGeometry += bLand;
				if (iReject >= 0) {
					rStats.uiRejected[iReject]++;
					if (bLand)
						rStats.kLand.uiRejected[iReject]++;
				}
				else {
					if (bLand) {
						LogLandOnce(pGeo);
						g_bLandAccepted = true;
					}
					if (bBranch)
						LogBranchOnce(pGeo);
					rStats.uiGeometry++;
					rStats.uiAlphaTested += eKind != kKind_Leaf && pAlphaTexture != nullptr;
					rStats.uiLand        += bLand;
					rStats.uiSkinned     += eKind == kKind_Skinned;
					rStats.uiBranches    += bBranch;
					rStats.uiLeaves      += eKind == kKind_Leaf;
					for (uint32_t i = 0; i < kCascadeCount; i++) {
						if (kEntry.uiMask & (1u << i)) {
							rOut[i].push_back({ pGeo, pAlphaTexture, pLeafBase, eKind });
							rStats.uiPerCascade[i]++;
						}
					}
				}
				continue;
			}

			NiNode* pNode = pObject->IsNode();
			if (!pNode)
				continue;
			rStats.uiNodes++;
			rStats.kLand.uiNodes += bLand;

			if (pNode->IsKindOf(reinterpret_cast<const NiRTTI*>(World::NiSwitchNodeView::kRTTI))) {
				int32_t iIndex = static_cast<World::NiSwitchNodeView*>(pNode)->iIndex;
				if (iIndex >= 0 && iIndex < pNode->m_kChildren.m_usSize) {
					NiAVObject* pChild = pNode->m_kChildren.m_pBase[iIndex];
					if (pChild)
						if (uint32_t uiMask = ChildMask(pChild, kEntry.uiMask))
							kStack.push_back({ pChild, uiMask });
				}
				continue;
			}

			for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++) {
				NiAVObject* pChild = pNode->m_kChildren.m_pBase[i];
				if (!pChild)
					continue;
				if (pChild->IsFadeNode() && static_cast<World::BSFadeNodeView*>(pChild)->fFadeAlpha < 0.25f) {  // VS CasterFadeMin
					rStats.kLand.uiPrunedFade += bLand;
					continue;
				}
				if (uint32_t uiMask = ChildMask(pChild, kEntry.uiMask))
					kStack.push_back({ pChild, uiMask });
			}
		}
	}
};

} // namespace

void Collect(const ShadowFrame& arFrame, const Options& arOptions, CasterLists& arCasters, Stats& arStats) {
	const uint32_t uiActorBits = arOptions.uiActorBits;
	for (std::vector<Caster>& rList : arCasters)
		rList.clear();
	arStats = {};

	World::TES* pTes = World::TES::Get();
	if (!pTes)
		return;

	Walker kWalker(arFrame, arOptions, arCasters, arStats);
	World::PlayerCharacter* pPlayer = World::PlayerCharacter::Get();
	World::GridCellArray* pGrid = pTes->pGridCells;
	World::TESObjectCELL* pPlayerCell = pPlayer ? pPlayer->pParentCell : nullptr;

	// Atores: ProcessLists (os persistentes não estão nas listas das células) e o jogador à parte.
	if (uiActorBits & kActors_Npcs) {
		static NiNode* apNodes[512];
		const uint32_t uiNodes = CollectActorNodes(apNodes, _countof(apNodes), pPlayer);
		for (uint32_t i = 0; i < uiNodes; i++)
			kWalker.WalkActor(apNodes[i]);
	}
	if ((uiActorBits & kActors_Player) && pPlayer) {
		NiNode* pNode = pPlayer->GetNode();
		const uint32_t uiSkinned = kWalker.WalkActor(pNode);
		static bool bLogged = false;
		if (!bLogged && pNode) {
			bLogged = true;
			_MESSAGE("Jogador: nó %p, raiz culled %s, %u geometrias skinned aceitas.", pNode,
			         (pNode->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? "sim" : "não", uiSkinned);
		}
	}

	if (pPlayerCell && !pPlayerCell->pWorldSpace) {
		// Sem worldspace (exterior isolado): só a célula do jogador.
		if (!pPlayerCell->IsInterior())
			kWalker.WalkCell(pPlayerCell);
		return;
	}
	if (!pGrid || !pGrid->ppCells)
		return;
	const uint32_t uiCount = uint32_t(pGrid->ucSize) * pGrid->ucSize;
	for (uint32_t i = 0; i < uiCount; i++) {
		World::TESObjectCELL* pCell = pGrid->GetCell(i);
		if (pCell && !pCell->IsInterior())
			kWalker.WalkCell(pCell);
	}
}

} // namespace CasterWalk
