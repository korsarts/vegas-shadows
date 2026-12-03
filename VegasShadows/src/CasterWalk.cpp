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

// Caixa da luz em espaço relativo à câmera.
struct LightBox {
	const D3DXMATRIX* pView;
	float             fHalf;   // meia largura da caixa (raio da cascata)
	float             fDepth;  // 2r: profundidade da caixa a partir do olho

	// Esfera dentro da caixa? Só corta o lado longe em z: o que fica entre o sol e o olho
	// ainda faz sombra (o VS do mapa achata em z = 0).
	bool Contains(const NiBound* apBound, const NiPoint3& arCamPos) const {
		if (!apBound)
			return true;
		const float fR = apBound->m_fRadius;
		D3DXVECTOR3 kRel(apBound->m_kCenter.x - arCamPos.x, apBound->m_kCenter.y - arCamPos.y,
		                 apBound->m_kCenter.z - arCamPos.z);
		D3DXVECTOR3 v;
		D3DXVec3TransformCoord(&v, &kRel, pView);
		if (fabsf(v.x) > fHalf + fR || fabsf(v.y) > fHalf + fR)
			return false;
		return -v.z - fR <= fDepth;  // olhando para -z (RH)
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

class Walker {
public:
	Walker(const ShadowFrame& arFrame, float afMinRadius, std::vector<NiGeometry*>& arOut, Stats& arStats)
		: kFrame(arFrame), fMinRadius(afMinRadius), rOut(arOut), rStats(arStats) {
		kBox.pView  = &arFrame.kLightView;
		kBox.fHalf  = arFrame.fRadius;
		kBox.fDepth = 2.0f * arFrame.fRadius;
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
					continue;  // atores: Fase 3
			}
			NiNode* pRoot = pRef->GetNode();
			if (!pRoot || (pRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
				continue;
			rStats.uiRefs++;
			if (!kBox.Contains(pRoot->m_pWorldBound, kFrame.kCamPos)) {
				rStats.uiRefsCulled++;
				continue;
			}
			WalkTree(pRoot);
		}
	}

private:
	const ShadowFrame&        kFrame;
	float                     fMinRadius;
	std::vector<NiGeometry*>& rOut;
	Stats&                    rStats;
	LightBox                  kBox;

	static inline std::vector<NiAVObject*> kStack;  // reaproveitada entre frames (só o hook usa)

	// Objeto pequeno demais, fora da caixa ou desligado.
	bool Skip(NiAVObject* apObject) {
		if (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED)
			return true;
		const NiBound* pBound = apObject->m_pWorldBound;
		if (pBound && pBound->m_fRadius < fMinRadius) {
			rStats.uiSmall++;
			return true;
		}
		return !kBox.Contains(pBound, kFrame.kCamPos);
	}

	void WalkTree(NiNode* apRoot) {
		kStack.clear();
		kStack.push_back(apRoot);
		while (!kStack.empty()) {
			NiAVObject* pObject = kStack.back();
			kStack.pop_back();

			if (NiGeometry* pGeo = pObject->IsGeometry()) {
				int32_t iReject = TestGeometry(pGeo);
				if (iReject >= 0) {
					rStats.uiRejected[iReject]++;
				}
				else {
					rStats.uiGeometry++;
					rOut.push_back(pGeo);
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
					if (pChild && !Skip(pChild))
						kStack.push_back(pChild);
				}
				continue;
			}

			for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++) {
				NiAVObject* pChild = pNode->m_kChildren.m_pBase[i];
				if (!pChild || Skip(pChild))
					continue;
				if (pChild->IsFadeNode() && static_cast<World::BSFadeNodeView*>(pChild)->fFadeAlpha < 0.5f)
					continue;
				kStack.push_back(pChild);
			}
		}
	}
};

} // namespace

void Collect(const ShadowFrame& arFrame, float afMinRadius, std::vector<NiGeometry*>& arCasters, Stats& arStats) {
	arCasters.clear();
	arStats = {};

	World::TES* pTes = World::TES::Get();
	if (!pTes)
		return;

	Walker kWalker(arFrame, afMinRadius, arCasters, arStats);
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
