#include "CasterWalk.hpp"

#include "ShadowFrame.hpp"
#include "Game/World.hpp"

#include "Bethesda/BSShaderProperty.hpp"
#include "Gamebryo/NiAlphaProperty.hpp"
#include "Gamebryo/NiGeometry.hpp"
#include "Gamebryo/NiGeometryData.hpp"
#include "Gamebryo/NiGeometryBufferData.hpp"
#include "Gamebryo/NiRTTI.hpp"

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

int32_t TestGeometry(NiGeometry* apGeo) {
	NiGeometryData* pData = apGeo->GetModelData();
	if (!apGeo->GetShader() || !pData || !pData->m_pkBuffData || !pData->m_pkBuffData->m_uiVertCount)
		return kReject_NoBuffer;
	if (apGeo->GetSkinInstance())
		return kReject_Skinned;

	if (NiAlphaProperty* pAlpha = apGeo->GetAlphaProperty())
		if (pAlpha->HasAlphaTest() || pAlpha->GetAlphaBlending())
			return kReject_Alpha;

	auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
	if (!pShade)
		return kReject_ShaderType;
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

	// Atores explodidos e afins (VS core/ShadowManagerInternal.h:46-54).
	const float fScale = apGeo->m_kWorld.m_fScale;
	if (!std::isfinite(fScale) || fabsf(fScale) > 1000.0f)
		return kReject_Exploded;
	if (const NiBound* pBound = apGeo->m_pWorldBound)
		if (!std::isfinite(pBound->m_fRadius) || pBound->m_fRadius > 1e6f || !IsFinite(pBound->m_kCenter))
			return kReject_Exploded;
	return -1;
}

constexpr uint32_t kAllCascades = (1u << kCascadeCount) - 1;

class Walker {
public:
	Walker(const ShadowFrame& arFrame, float afMinRadiusTexels, CasterLists& arOut, Stats& arStats)
		: rOut(arOut), rStats(arStats) {
		kBoxes.pFrame = &arFrame;
		for (uint32_t i = 0; i < kCascadeCount; i++)
			kBoxes.fMinRadius[i] = afMinRadiusTexels * arFrame.kCascades[i].fTexelWorld * (i >= 2 ? 10.0f : 1.0f);
	}

	void WalkCell(TESObjectCELL* apCell) {
		if (!apCell)
			return;
		rStats.uiCells++;
		for (auto* pEntry = &apCell->kObjects.kHead; pEntry; pEntry = pEntry->pNext) {
			TESObjectREFR* pRef = pEntry->pItem;
			if (!pRef || (pRef->uiFlags & World::TESForm::kFlag_NotCastShadows))
				continue;
			if (World::TESForm* pBase = pRef->pBaseForm) {
				uint8_t ucType = pBase->ucFormType;
				if (ucType == World::TESForm::kType_NPC || ucType == World::TESForm::kType_Creature ||
				    ucType == World::TESForm::kType_LeveledCreature)
					continue;  // atores: passo 4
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

	static inline std::vector<Entry> kStack;  // reaproveitada entre frames (só o hook usa)

	// Máscara do filho dentro da do pai; 0 = desligado, pequeno demais ou fora de todas as caixas.
	uint32_t ChildMask(NiAVObject* apObject, uint32_t auiParentMask) {
		if (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED)
			return 0;
		bool bSmall;
		uint32_t uiMask = kBoxes.Test(apObject->m_pWorldBound, auiParentMask, true, bSmall);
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
				int32_t iReject = TestGeometry(pGeo);
				if (iReject >= 0) {
					rStats.uiRejected[iReject]++;
				}
				else {
					rStats.uiGeometry++;
					for (uint32_t i = 0; i < kCascadeCount; i++) {
						if (kEntry.uiMask & (1u << i)) {
							rOut[i].push_back(pGeo);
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
				if (pChild->IsFadeNode() && static_cast<World::BSFadeNodeView*>(pChild)->fFadeAlpha < 0.5f)
					continue;
				if (uint32_t uiMask = ChildMask(pChild, kEntry.uiMask))
					kStack.push_back({ pChild, uiMask });
			}
		}
	}
};

} // namespace

void Collect(const ShadowFrame& arFrame, float afMinRadiusTexels, CasterLists& arCasters, Stats& arStats) {
	for (std::vector<NiGeometry*>& rList : arCasters)
		rList.clear();
	arStats = {};

	World::TES* pTes = World::TES::Get();
	if (!pTes)
		return;

	Walker kWalker(arFrame, afMinRadiusTexels, arCasters, arStats);
	World::GridCellArray* pGrid = pTes->pGridCells;
	World::PlayerCharacter* pPlayer = World::PlayerCharacter::Get();
	World::TESObjectCELL* pPlayerCell = pPlayer ? pPlayer->pParentCell : nullptr;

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
