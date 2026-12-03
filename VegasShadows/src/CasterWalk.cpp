#include "CasterWalk.hpp"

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
int32_t TestGeometry(NiGeometry* apGeo, bool abLand, IDirect3DBaseTexture9*& arpAlphaTexture) {
	arpAlphaTexture = nullptr;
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

class Walker {
public:
	Walker(const ShadowFrame& arFrame, float afMinRadiusTexels, uint32_t auiTerrainCascades, CasterLists& arOut,
	       Stats& arStats)
		: rOut(arOut), rStats(arStats) {
		const uint32_t uiTerrain = auiTerrainCascades > kCascadeCount ? kCascadeCount : auiTerrainCascades;
		uiLandMask = kAllCascades & ~((1u << (kCascadeCount - uiTerrain)) - 1);
		kBoxes.pFrame = &arFrame;
		for (uint32_t i = 0; i < kCascadeCount; i++)
			kBoxes.fMinRadius[i] = afMinRadiusTexels * arFrame.kCascades[i].fTexelWorld * (i >= 2 ? 10.0f : 1.0f);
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
	uint32_t     uiLandMask = 0;
	bool         bLand      = false;  // percorrendo o nó do terreno: sem raio mínimo
	bool         bActor     = false;  // percorrendo um ator: filhos herdam a máscara da raiz

	// Terreno: filho kNode_Land do nó raiz da célula (VS core/ShadowSunCascades.cpp:109-120).
	void WalkLand(TESObjectCELL* apCell) {
		NiNode* pRoot = apCell->GetNode();
		if (!uiLandMask || !pRoot || pRoot->m_kChildren.m_usSize <= TESObjectCELL::kNode_Land)
			return;
		NiAVObject* pLand = pRoot->m_kChildren.m_pBase[TESObjectCELL::kNode_Land];
		NiNode* pLandNode = pLand ? pLand->IsNode() : nullptr;
		if (!pLandNode || (pLandNode->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
			return;
		bool bSmall;
		const uint32_t uiMask = kBoxes.Test(pLandNode->m_pWorldBound, uiLandMask, false, bSmall);
		if (!uiMask)
			return;
		bLand = true;
		WalkTree(pLandNode, uiMask);
		bLand = false;
	}

	static inline std::vector<Entry> kStack;  // reaproveitada entre frames (só o hook usa)

	// Uma vez: tipo de shader e flags do primeiro terreno aceito (conferir em runtime).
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
		if (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED)
			return 0;
		if (bActor)
			return auiParentMask;
		bool bSmall;
		uint32_t uiMask = kBoxes.Test(apObject->m_pWorldBound, auiParentMask, !bLand, bSmall);
		if (bSmall)
			rStats.uiSmall++;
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
				const bool bSkinned = bActor && pGeo->GetSkinInstance();
				int32_t iReject = bSkinned ? TestSkinned(pGeo, pAlphaTexture) : TestGeometry(pGeo, bLand, pAlphaTexture);
				if (iReject >= 0) {
					rStats.uiRejected[iReject]++;
				}
				else {
					if (bLand)
						LogLandOnce(pGeo);
					rStats.uiGeometry++;
					rStats.uiAlphaTested += pAlphaTexture != nullptr;
					rStats.uiLand        += bLand;
					rStats.uiSkinned     += bSkinned;
					for (uint32_t i = 0; i < kCascadeCount; i++) {
						if (kEntry.uiMask & (1u << i)) {
							rOut[i].push_back({ pGeo, pAlphaTexture, bSkinned });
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
				if (pChild->IsFadeNode() && static_cast<World::BSFadeNodeView*>(pChild)->fFadeAlpha < 0.25f)  // VS CasterFadeMin
					continue;
				if (uint32_t uiMask = ChildMask(pChild, kEntry.uiMask))
					kStack.push_back({ pChild, uiMask });
			}
		}
	}
};

} // namespace

void Collect(const ShadowFrame& arFrame, float afMinRadiusTexels, uint32_t auiTerrainCascades, uint32_t auiActorBits,
             CasterLists& arCasters, Stats& arStats) {
	for (std::vector<Caster>& rList : arCasters)
		rList.clear();
	arStats = {};

	World::TES* pTes = World::TES::Get();
	if (!pTes)
		return;

	Walker kWalker(arFrame, afMinRadiusTexels, auiTerrainCascades, arCasters, arStats);
	World::PlayerCharacter* pPlayer = World::PlayerCharacter::Get();
	World::GridCellArray* pGrid = pTes->pGridCells;
	World::TESObjectCELL* pPlayerCell = pPlayer ? pPlayer->pParentCell : nullptr;

	// Atores: ProcessLists (os persistentes não estão nas listas das células) e o jogador à parte.
	if (auiActorBits & kActors_Npcs) {
		static NiNode* apNodes[512];
		const uint32_t uiNodes = CollectActorNodes(apNodes, _countof(apNodes), pPlayer);
		for (uint32_t i = 0; i < uiNodes; i++)
			kWalker.WalkActor(apNodes[i]);
	}
	if ((auiActorBits & kActors_Player) && pPlayer) {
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
