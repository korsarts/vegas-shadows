#include "CasterWalk.hpp"

#include "CasterDraw.hpp"
#include "FrameStats.hpp"
#include "PlayerBody.hpp"
#include "Settings.hpp"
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

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <unordered_map>

namespace CasterWalk {

namespace {

using World::TESObjectCELL;
using World::TESObjectREFR;

using Settings::kObj_Count;

// Linhas extras da tabela de raio mínimo, depois dos tipos (v0.3 passo 3, D56).
enum MinRadiusRow : uint32_t {
	kRow_Tree  = kObj_Count,      // nós de uma ref de árvore: o menor entre troncos e folhas
	kRow_Layer = kObj_Count + 1,  // eventos da camada estática: o menor entre estáticos, troncos e folhas
	kRow_Count
};

// Caixas das 4 cascatas em espaço relativo à câmera.
struct LightBoxes {
	const ShadowFrame* pFrame;
	// Raio mínimo (unidades) por linha (tipo de objeto ou kRow_*) e cascata: multiplicador do tipo × mínimo da
	// cascata (D40, D56).
	float fMinRadius[kRow_Count][kCascadeCount];

	// Máscara das cascatas (dentro de auiMask) cuja caixa contém a esfera e em que ela não é
	// pequena demais. Em z só corta o lado longe: o que fica entre o sol e o olho ainda faz
	// sombra (z verdadeiro no atlas, RasterZ no depth, D77). Exceção: a cascata 0 com a divisão 0/1 (D78) tira o bound
	// inteiro antes do near (a cascata 1 faz a sombra dele; o parcial é cortado por texel no VS). Sem bound, passa em todas. Cada cascata com o kCamPos
	// dela: com o cache (v0.2, passo 5) as cascatas congeladas foram calculadas noutra posição.
	// apMinRadius: linha de fMinRadius com o tamanho mínimo; nullptr = sem teste de tamanho.
	uint32_t Test(const NiBound* apBound, uint32_t auiMask, const float* apMinRadius, bool& arbSmall) const {
		arbSmall = false;
		if (!apBound)
			return auiMask;
		const float fR = apBound->m_fRadius;
		uint32_t uiOut = 0;
		bool     bAnyInside = false;
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			if (!(auiMask & (1u << i)))
				continue;
			const ShadowCascade& c = pFrame->kCascades[i];
			const NiPoint3& kCam = c.kCamPos;
			const D3DXVECTOR3 kRel(apBound->m_kCenter.x - kCam.x, apBound->m_kCenter.y - kCam.y,
			                       apBound->m_kCenter.z - kCam.z);
			D3DXVECTOR3 v;
			D3DXVec3TransformCoord(&v, &kRel, &c.kLightView);
			if (fabsf(v.x) > c.fRadius + fR || fabsf(v.y) > c.fRadius + fR || -v.z - fR > c.fDepthRange)
				continue;  // olhando para -z (RH)
			if (i == 0 && pFrame->bNearSplit && v.z - fR > 0.0f)
				continue;  // inteiro entre o sol e o near da cascata 0 (D78): não conta como pequeno
			bAnyInside = true;
			if (apMinRadius && fR < apMinRadius[i])
				continue;
			uiOut |= 1u << i;
		}
		arbSmall = bAnyInside && !uiOut;
		return uiOut;
	}

	// Corte pela vista da câmera (v0.5, D64, D65): tira de auiMask as cascatas em que a cápsula do bound (o centro varrido
	// na direção da luz até o fundo da caixa, z = −fDepthRange em espaço da luz, com o raio do bound) fica inteira atrás de um
	// dos 4 planos laterais da vista com que a cascata é desenhada (kView: margem e folga já nos planos). Sem bound,
	// raio não finito ou vista inválida: passa. NaN nas contas também passa (comparação falsa).
	uint32_t ViewMask(const NiBound* apBound, uint32_t auiMask) const {
		if (!apBound || !auiMask)
			return auiMask;
		const float fR = apBound->m_fRadius;
		if (!(fR >= 0.0f) || !std::isfinite(fR))
			return auiMask;
		uint32_t uiOut = auiMask;
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			if (!(auiMask & (1u << i)))
				continue;
			const ShadowCascade& c     = pFrame->kCascades[i];
			const CasterView&    kView = c.kView;
			if (!kView.bValid)
				continue;
			// Profundidade na caixa da luz (o olho fica no sol, a caixa vai de 0 a fDepthRange em -z): o comprimento até o fundo.
			const D3DXVECTOR3 kRel(apBound->m_kCenter.x - c.kCamPos.x, apBound->m_kCenter.y - c.kCamPos.y,
			                       apBound->m_kCenter.z - c.kCamPos.z);
			D3DXVECTOR3 v;
			D3DXVec3TransformCoord(&v, &kRel, &c.kLightView);
			if (!std::isfinite(v.z))
				continue;
			const float fLen = fmaxf(c.fDepthRange + v.z, 0.0f);
			// Extremos relativos à câmera da vista; a luz viaja em −kSunDir.
			const D3DXVECTOR3 kStart(apBound->m_kCenter.x - kView.kCamPos.x, apBound->m_kCenter.y - kView.kCamPos.y,
			                         apBound->m_kCenter.z - kView.kCamPos.z);
			const D3DXVECTOR3 kEnd(kStart.x - c.kSunDir.x * fLen, kStart.y - c.kSunDir.y * fLen,
			                       kStart.z - c.kSunDir.z * fLen);
			for (const D3DXPLANE& kPlane : kView.kPlanes) {
				if (D3DXPlaneDotCoord(&kPlane, &kStart) < -fR && D3DXPlaneDotCoord(&kPlane, &kEnd) < -fR) {
					uiOut &= ~(1u << i);
					break;
				}
			}
		}
		return uiOut;
	}

	// Peças de ator (D45): cascatas de auiMask em que o raio afR alcança o mínimo da linha apMinRadius. Raio não
	// finito passa (quem decide é o teste da geometria).
	uint32_t SizeMask(float afR, uint32_t auiMask, const float* apMinRadius) const {
		if (!std::isfinite(afR))
			return auiMask;
		uint32_t uiOut = 0;
		for (uint32_t i = 0; i < kCascadeCount; i++)
			if ((auiMask & (1u << i)) && afR >= apMinRadius[i])
				uiOut |= 1u << i;
		return uiOut;
	}
};

// Tipos de ref parados (VS core/ShadowManagerInternal.h:16-39, RefMovesByKind). TREE também: os troncos vão sem
// vento (D23) e as folhas têm origem própria.
bool IsStillType(uint8_t aucType) {
	using F = World::TESForm;
	switch (aucType) {
	case F::kType_Static: case F::kType_StaticCollection: case F::kType_Container: case F::kType_Furniture:
	case F::kType_Terminal: case F::kType_Flora: case F::kType_IdleMarker: case F::kType_Grass:
	case F::kType_PlaceableWater: case F::kType_Activator: case F::kType_TalkActivator: case F::kType_Light:
	case F::kType_Tree:
		return true;
	default:
		return false;
	}
}

// Movimento recente das refs de célula, pelo transform da raiz (só com iVSFrameStats). Pega o que o Havok,
// as portas e os scripts movem, sem ler o Havok (os fontes não têm os offsets do bhkRigidBody).
constexpr uint32_t kMovedFrames = 60;   // moveu há menos que isto: dinâmica
constexpr uint32_t kForgetFrames = 600; // sem visita há mais que isto: sai do mapa
struct RefMotion {
	float    fPos[3];
	float    fDir[3];      // coluna 0 da rotação
	uint32_t uiLastMoved;  // UINT32_MAX = nunca
	uint32_t uiLastSeen;
};
std::unordered_map<const void*, RefMotion> g_kRefMotion;
std::unordered_map<const void*, RefMotion> g_kGeoMotion;  // geometrias sob controlador (v0.2, passo 4)
uint32_t                                   g_uiLastPrune = 0;

// Atualiza a entrada de apKey no mapa e diz se o transform mudou nos últimos kMovedFrames frames.
bool Moved(std::unordered_map<const void*, RefMotion>& arMap, const void* apKey, const NiTransform& arXf,
           uint32_t auiFrame) {
	const float fPos[3] = { arXf.m_Translate.x, arXf.m_Translate.y, arXf.m_Translate.z };
	const float fDir[3] = { arXf.m_Rotate.m_pEntry[0][0], arXf.m_Rotate.m_pEntry[1][0], arXf.m_Rotate.m_pEntry[2][0] };
	auto [it, bNew] = arMap.try_emplace(apKey);
	RefMotion& m = it->second;
	if (!bNew) {
		bool bMoved = false;
		for (int i = 0; i < 3; i++)
			bMoved = bMoved || !(fabsf(fPos[i] - m.fPos[i]) <= 0.01f) || !(fabsf(fDir[i] - m.fDir[i]) <= 1e-4f);
		if (bMoved)
			m.uiLastMoved = auiFrame;
	}
	else {
		m.uiLastMoved = UINT32_MAX;
	}
	for (int i = 0; i < 3; i++) {
		m.fPos[i] = fPos[i];
		m.fDir[i] = fDir[i];
	}
	m.uiLastSeen = auiFrame;
	return m.uiLastMoved != UINT32_MAX && auiFrame - m.uiLastMoved < kMovedFrames;
}

bool RefMoved(const void* apRef, const NiTransform& arXf, uint32_t auiFrame) {
	return Moved(g_kRefMotion, apRef, arXf, auiFrame);
}

// Só consulta (a sonda não atualiza o mapa): a ref moveu há menos de kMovedFrames frames?
bool RefMovedRecently(const void* apRef, uint32_t auiFrame) {
	auto it = g_kRefMotion.find(apRef);
	return it != g_kRefMotion.end() && it->second.uiLastMoved != UINT32_MAX &&
	       auiFrame - it->second.uiLastMoved < kMovedFrames;
}

// Estado da ref para Enable/Disable e fade (v0.2, passo 4): bits do último frame em que foi vista.
enum : uint8_t { kRefState_Disabled = 1, kRefState_Culled = 2, kRefState_Faded = 4 };
struct RefState {
	uint8_t  ucState;
	uint32_t uiLastSeen;
};
std::unordered_map<const void*, RefState> g_kRefState;

// Refs paradas acompanhadas pelo cache da camada estática (v0.2, passo 5; D48), com ou sem iVSFrameStats:
// transform da raiz (movimento), estado que tira a ref da camada e as cascatas em que ela entrou.
enum : uint8_t { kLayer_Disabled = 1, kLayer_Culled = 2, kLayer_Moved = 4, kLayer_Gone = 8 };
struct LayerRef {
	float    fPos[3];
	float    fDir[3];       // coluna 0 da rotação
	NiBound  kBound;        // bound do mundo da raiz no último frame (posição antiga num evento)
	uint32_t uiLastMoved;   // UINT32_MAX = nunca
	uint32_t uiLastSeen;
	uint8_t  ucState;       // kLayer_*
	uint8_t  ucMask;        // cascatas com camada cuja caixa (com tamanho) continha a ref no último evento
	uint8_t  ucUnknown;     // cascatas ainda não percorridas desde a entrada nova (ucDynSub ligado por cautela)
	uint8_t  ucDynSub;      // cascatas em que a ref parada já teve sub-árvore não estática (controlador, folhas);
	                        // só cresce: um letreiro apagado no frame da travessia não pode zerar o bit
};
std::unordered_map<const void*, LayerRef> g_kLayerRefs;
uint32_t                                  g_uiLastLayerPrune = 0;

template <class Map>
void PruneMap(Map& arMap, uint32_t auiFrame) {
	for (auto it = arMap.begin(); it != arMap.end();)
		it = auiFrame - it->second.uiLastSeen > kForgetFrames ? arMap.erase(it) : std::next(it);
}

// Sem cache o mapa é solto; com cache, entradas sem visita há kForgetFrames frames saem.
void PruneLayerRefs(uint32_t auiFrame, bool abCache) {
	if (!abCache) {
		if (!g_kLayerRefs.empty())
			g_kLayerRefs = {};
		return;
	}
	if (auiFrame - g_uiLastLayerPrune < kForgetFrames)
		return;
	g_uiLastLayerPrune = auiFrame;
	PruneMap(g_kLayerRefs, auiFrame);
}

void PruneRefMotion(uint32_t auiFrame) {
	if (!Settings::bFrameStats.Bool()) {
		if (!g_kRefMotion.empty())
			g_kRefMotion = {};
		if (!g_kGeoMotion.empty())
			g_kGeoMotion = {};
		if (!g_kRefState.empty())
			g_kRefState = {};
		return;
	}
	if (auiFrame - g_uiLastPrune < kForgetFrames)
		return;
	g_uiLastPrune = auiFrame;
	PruneMap(g_kRefMotion, auiFrame);
	PruneMap(g_kGeoMotion, auiFrame);
	PruneMap(g_kRefState, auiFrame);
}

// --- Controladores (v0.2, passo 4) ------------------------------------------------------------------
// Classe pelo nome do RTTI. Os fontes de referência não têm nomes nem layout do NiTimeController: as listas
// são as classes conhecidas do Gamebryo 2.x, e o "moveram" do [controlador] confere na prática.
uint8_t ClassifyControllerName(const char* apName) {
	static const char* const kMoves[] = {
		"NiTransformController", "NiKeyframeController", "NiMultiTargetTransformController", "NiControllerManager",
		"NiGeomMorpherController", "NiPathController", "NiLookAtController", "NiRollController",
		"NiBoneLODController", "NiBSBoneLODController", "bhkBlendController", "BSLagBoneController",
		"BSKeyframeController", "BSProceduralLightningController",
	};
	static const char* const kStatic[] = {
		"NiAlphaController", "NiMaterialColorController", "NiTextureTransformController", "NiFlipController",
		"NiUVController", "BSMaterialEmittanceMultController", "NiLightColorController", "NiLightDimmerController",
		"NiFloatExtraDataController", "NiFloatsExtraDataController", "NiColorExtraDataController",
		"NiFloatInterpController", "BSFrustumFOVController",
	};
	if (!apName)
		return kCtl_Unknown;
	for (const char* p : kMoves)
		if (!strcmp(apName, p))
			return kCtl_Moves;
	if (!strcmp(apName, "NiVisController"))
		return kCtl_Visibility;
	for (const char* p : kStatic)
		if (!strcmp(apName, p))
			return kCtl_Static;
	if (!strncmp(apName, "NiPSys", 6) || !strncmp(apName, "BSPSys", 6) || !strncmp(apName, "BSRefraction", 12))
		return kCtl_Static;  // partículas (não fazem sombra) e refração
	return kCtl_Unknown;
}

// Cache nome → classe (o ponteiro do nome é estático no jogo).
uint8_t ClassOfName(const char* apName) {
	struct Slot { const char* pName; uint8_t ucClass; };
	static Slot     kSlots[64];
	static uint32_t uiSlots = 0;
	for (uint32_t i = 0; i < uiSlots; i++)
		if (kSlots[i].pName == apName)
			return kSlots[i].ucClass;
	const uint8_t ucClass = ClassifyControllerName(apName);
	if (uiSlots < _countof(kSlots))
		kSlots[uiSlots++] = { apName, ucClass };
	return ucClass;
}

// Validação do layout (pTarget 0x2C, pNext 0x30): os primeiros kCtlValidate controladores têm que apontar
// para o dono e ter próximo nulo ou objeto da engine. Até lá e se falhar, só a cabeça da lista é lida.
constexpr uint32_t kCtlValidate = 32;
constexpr uint32_t kCtlMaxChain = 8;
int32_t  g_iCtlLayout   = 0;
uint32_t g_uiCtlChecked = 0;

__declspec(noinline) uint32_t ReadControllersImpl(NiObjectNET* apOwner, const char** appNames, uint8_t* apClasses) {
	uint32_t n = 0;
	NiObject* pObject = reinterpret_cast<NiObject*>(apOwner->m_spControllers.m_pObject);
	while (pObject && n < kCtlMaxChain && World::IsGameObject(pObject)) {
		auto* pCtl = static_cast<World::NiTimeControllerView*>(pObject);
		const char* pName = pCtl->GetRTTIName();
		appNames[n]  = pName;
		apClasses[n] = ClassOfName(pName);
		n++;
		if (g_iCtlLayout == 0) {
			NiObject* pNext = pCtl->pNext;
			if (pCtl->pTarget != apOwner || (pNext && !World::IsGameObject(pNext))) {
				g_iCtlLayout = -1;
				_MESSAGE("[controlador] layout NÃO validado no %uº controlador (%s %p): alvo %p (dono %p), próximo %p."
				         " Só a cabeça da lista será lida.", g_uiCtlChecked + 1, pName ? pName : "?", pCtl,
				         pCtl->pTarget, apOwner, pNext);
			}
			else if (++g_uiCtlChecked >= kCtlValidate) {
				g_iCtlLayout = 1;
				_MESSAGE("[controlador] layout validado em %u controladores (alvo +0x2C = dono, próximo +0x30): a cadeia"
				         " será seguida (até %u).", kCtlValidate, kCtlMaxChain);
			}
		}
		if (g_iCtlLayout != 1)
			break;
		pObject = pCtl->pNext;
	}
	return n;
}

uint32_t ReadControllers(NiObjectNET* apOwner, const char** appNames, uint8_t* apClasses) {
	__try {
		return ReadControllersImpl(apOwner, appNames, apClasses);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		static bool bLogged = false;
		if (!bLogged) {
			bLogged = true;
			_MESSAGE("ERRO: leitura de controlador falhou em %p (uma vez); tratado como desconhecido.", apOwner);
		}
		appNames[0]  = nullptr;
		apClasses[0] = kCtl_Unknown;
		return 1;
	}
}

void AddControllerName(Stats& arStats, const char* apName, uint8_t aucClass) {
	for (uint32_t i = 0; i < arStats.uiCtlNames; i++) {
		if (arStats.kCtlNames[i].pName == apName) {
			arStats.kCtlNames[i].uiCount++;
			return;
		}
	}
	if (arStats.uiCtlNames < kCtlNameSlots)
		arStats.kCtlNames[arStats.uiCtlNames++] = { apName, aucClass, 1 };
	else
		arStats.uiCtlNameOverflow++;
}

bool HasFlag(const BSShaderProperty* apProp, uint32_t auiFlag) {
	return (apProp->ulFlags[auiFlag >> 5].GetField() & (1u << (auiFlag & 31))) != 0;
}

bool IsFinite(const NiPoint3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

static_assert(offsetof(BSShaderPPLightingProperty, ppTextures) == 0xAC);  // VS LayoutCheck.h:70
static_assert(offsetof(BSShaderPPLightingProperty, fMorphDistance) == 0x80);  // VS LayoutCheck.h:68

// Bound que a engine não atualiza: centro na origem e raio <= 1 (nós de categoria da célula, 9º teste).
bool IsDegenerate(const NiBound* apBound) {
	return apBound && apBound->m_fRadius <= 1.0f && fabsf(apBound->m_kCenter.x) < 1.0f &&
	       fabsf(apBound->m_kCenter.y) < 1.0f && fabsf(apBound->m_kCenter.z) < 1.0f;
}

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
// abBlendAsTest: alpha blend sem alpha test vai com o alpha test (corte 0,5) se houver difusa; só nas peças
// restauradas do jogador em 1ª pessoa (cabelo FaceGenHairHat, v0.4 passo 2, D60). arbBlendAsTest = foi o caso.
int32_t TestGeometry(NiGeometry* apGeo, bool abLand, bool abBranches, IDirect3DBaseTexture9*& arpAlphaTexture,
                     bool& arbBranch, bool abBlendAsTest = false, bool* apbBlendAsTest = nullptr) {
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
		if (pAlpha->HasAlphaTest()) {
			arpAlphaTexture = DiffuseTexture(pShade);
		}
		else if (pAlpha->GetAlphaBlending()) {
			arpAlphaTexture = abBlendAsTest ? DiffuseTexture(pShade) : nullptr;
			if (!arpAlphaTexture)
				return kReject_Alpha;
			if (apbBlendAsTest)
				*apbBlendAsTest = true;
		}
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

// LOD de terreno (VS core/RenderPass.cpp:690-697): buffer e propriedade de lighting (uiShaderIndex 0x1,
// 0x1D ou 0xF, IsLightingProperty do VS). Sem o teste de explodidos (o VS isenta land e LOD), só bound
// finito. arfMorph = fMorphDistance (lerp do morph no VS do mapa), limitado a [0, 1].
int32_t TestLodLand(NiGeometry* apGeo, float& arfMorph) {
	arfMorph = 1.0f;
	NiGeometryData* pData = apGeo->GetModelData();
	if (!apGeo->GetShader() || !pData || !pData->m_pkBuffData || !pData->m_pkBuffData->m_uiVertCount)
		return kReject_NoBuffer;
	if (apGeo->GetSkinInstance())
		return kReject_Skinned;
	auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
	if (!pShade || !pShade->IsKindOf<BSShaderPPLightingProperty>())
		return kReject_ShaderType;
	const uint32_t uiIndex = pShade->uiShaderIndex;
	if (uiIndex != 0x1 && uiIndex != 0x1D && uiIndex != 0xF)
		return kReject_ShaderType;
	const float fMorph = static_cast<BSShaderPPLightingProperty*>(pShade)->fMorphDistance;
	arfMorph = std::isfinite(fMorph) ? fminf(fmaxf(fMorph, 0.0f), 1.0f) : 1.0f;
	if (const NiBound* pBound = apGeo->m_pWorldBound)
		if (!std::isfinite(pBound->m_fRadius) || !IsFinite(pBound->m_kCenter))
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

// --- Diagnóstico do LOD de terreno (0.0.20) --------------------------------------------------------
// Dump da estrutura sob a raiz do LOD: uma vez quando ela aparece e outra se, kLodDumpRetry frames
// depois, nenhuma geometria do LOD tiver sido aceita. Adaptado do dump do terreno da 0.0.14 (5759d57).
// A leitura toda fica num Impl noinline chamado de dentro do __try.
constexpr uint32_t kLodDumpLines    = 48;
constexpr uint32_t kLodDumpChildren = 6;   // filhos listados por nó
constexpr uint32_t kLodDumpRetry    = 300;

// Estado do dump e do "aceito" de cada raiz de LOD (terreno e objetos).
struct LodDumpState {
	const char* pTag;          // "lod" ou "lod obj"
	bool        bObjects;      // LOD de objetos: geometria testada por TestGeometry
	uint32_t    uiDumps;
	uint32_t    uiFirstFrame;
	bool        bAccepted;
};
LodDumpState g_kLodLandDump = { "lod", false, 0, 0, false };
LodDumpState g_kLodObjDump  = { "lod obj", true, 0, 0, false };

const char* RejectName(int32_t aiReject) {
	static const char* const kNames[kReject_Count] = { "sem buffer", "skinned", "alpha", "shader", "flags", "explodido", "árvore sem dados" };
	return aiReject < 0 ? "aceita" : aiReject < int32_t(kReject_Count) ? kNames[aiReject] : "?";
}

void DumpLodObject(const LodDumpState& arState, NiAVObject* apObject, const LightBoxes& arBoxes, uint32_t auiDepth,
                   uint32_t& aruiLines) {
	if (!apObject || aruiLines >= kLodDumpLines)
		return;
	aruiLines++;
	bool bSmall;
	const uint32_t uiMask = arBoxes.Test(apObject->m_pWorldBound, kAllCascades, nullptr, bSmall);
	const bool bCulled = (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) != 0;
	const NiBound* pBound = apObject->m_pWorldBound;
	const float fCx = pBound ? pBound->m_kCenter.x : 0.0f, fCy = pBound ? pBound->m_kCenter.y : 0.0f;
	const float fCz = pBound ? pBound->m_kCenter.z : 0.0f, fR = pBound ? pBound->m_fRadius : -1.0f;
	const float fFade = apObject->IsFadeNode() ? static_cast<World::BSFadeNodeView*>(apObject)->fFadeAlpha : -1.0f;

	if (NiGeometry* pGeo = apObject->IsGeometry()) {
		auto* pShade = pGeo->GetShadeProperty<BSShaderProperty>();
		NiGeometryData* pData = pGeo->GetModelData();
		NiGeometryBufferData* pBuff = pData ? pData->m_pkBuffData : nullptr;
		const bool bPP = pShade && pShade->IsKindOf<BSShaderPPLightingProperty>();
		float fMorph;
		IDirect3DBaseTexture9* pAlpha;
		bool bBranch;
		const int32_t iReject = arState.bObjects ? TestGeometry(pGeo, false, true, pAlpha, bBranch) : TestLodLand(pGeo, fMorph);
		_MESSAGE("[%s] %*s%s %p culled %s centro (%.0f, %.0f, %.0f) raio %.0f máscara %X | shade %s tipo %u índice 0x%X"
		         " flags %08X %08X morph %.3f | buffer %p verts %u streams %u | %s",
		         arState.pTag, int(auiDepth * 2), "", apObject->GetRTTIName(), apObject, bCulled ? "sim" : "não", fCx, fCy, fCz, fR, uiMask,
		         pShade ? pShade->GetRTTIName() : "-", pShade ? uint32_t(pShade->m_eShaderType) : 0u,
		         pShade ? pShade->uiShaderIndex : 0u, pShade ? pShade->ulFlags[0].GetField() : 0u,
		         pShade ? pShade->ulFlags[1].GetField() : 0u,
		         bPP ? static_cast<BSShaderPPLightingProperty*>(pShade)->fMorphDistance : -1.0f, pBuff,
		         pBuff ? pBuff->m_uiVertCount : 0u, pBuff ? pBuff->m_uiStreamCount : 0u, RejectName(iReject));
		return;
	}
	NiNode* pNode = apObject->IsNode();
	_MESSAGE("[%s] %*s%s %p culled %s centro (%.0f, %.0f, %.0f) raio %.0f máscara %X fade %.2f filhos %u",
	         arState.pTag, int(auiDepth * 2), "", apObject->GetRTTIName(), apObject, bCulled ? "sim" : "não", fCx, fCy, fCz, fR, uiMask,
	         fFade, pNode ? uint32_t(pNode->m_kChildren.m_usSize) : 0u);
	if (!pNode || auiDepth >= 4)
		return;
	uint32_t uiListed = 0;
	for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize && aruiLines < kLodDumpLines; i++) {
		NiAVObject* pChild = pNode->m_kChildren.m_pBase[i];
		if (!pChild)
			continue;
		if (uiListed++ >= kLodDumpChildren) {
			_MESSAGE("[%s] %*s(mais %u filhos)", arState.pTag, int((auiDepth + 1) * 2), "", uint32_t(pNode->m_kChildren.m_usSize) - i);
			aruiLines++;
			break;
		}
		DumpLodObject(arState, pChild, arBoxes, auiDepth + 1, aruiLines);
	}
}

__declspec(noinline) void DumpLodImpl(const LodDumpState& arState, NiNode* apRoot, const LightBoxes& arBoxes,
                                      uint32_t auiLodMask) {
	const float* pRange = World::LoadedRange();
	_MESSAGE("[%s] dump da raiz %p (máscara %X): fLODLandDrop %.1f, área carregada centro (%.0f, %.0f)"
	         " meia-extensão (%.0f, %.0f), câmera (%.0f, %.0f, %.0f)", arState.pTag, apRoot, auiLodMask, World::LodLandDrop(),
	         pRange[0], pRange[1], pRange[2], pRange[3], arBoxes.pFrame->kCamPos.x, arBoxes.pFrame->kCamPos.y,
	         arBoxes.pFrame->kCamPos.z);
	uint32_t uiLines = 0;
	DumpLodObject(arState, apRoot, arBoxes, 1, uiLines);
	if (uiLines >= kLodDumpLines)
		_MESSAGE("[%s] (dump cortado em %u linhas)", arState.pTag, kLodDumpLines);
}

void DumpLod(const LodDumpState& arState, NiNode* apRoot, const LightBoxes& arBoxes, uint32_t auiLodMask) {
	__try {
		DumpLodImpl(arState, apRoot, arBoxes, auiLodMask);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		_MESSAGE("[%s] ERRO: leitura da raiz %p falhou no meio do dump.", arState.pTag, apRoot);
	}
}

void MaybeDumpLod(LodDumpState& arState, NiNode* apRoot, const LightBoxes& arBoxes, uint32_t auiLodMask) {
	const uint32_t uiFrame = FrameStats::CurrentFrameID();
	if (arState.uiDumps == 0) {
		arState.uiDumps      = 1;
		arState.uiFirstFrame = uiFrame;
		DumpLod(arState, apRoot, arBoxes, auiLodMask);
	}
	else if (arState.uiDumps == 1 && !arState.bAccepted && uiFrame - arState.uiFirstFrame >= kLodDumpRetry) {
		arState.uiDumps = 2;
		_MESSAGE("[%s] nenhuma geometria aceita em %u frames; novo dump.", arState.pTag, kLodDumpRetry);
		DumpLod(arState, apRoot, arBoxes, auiLodMask);
	}
}

// --- Diagnóstico do jogador em 1ª pessoa (v0.4 passo 1) ---------------------------------------------
// SetGS iVSDumpPlayer 1: loga o viewmodel (pFirstPersonNode) e a árvore do corpo de 3ª pessoa (GetNode), para
// saber como o Enhanced Camera esconde cabeça e braços. Só leitura. 0.3.2: o EC colapsa a escala do MUNDO do
// osso (41º teste), então o colapso é detectado por mundo < 0,5 × (mundo do pai × local); subárvores B42BnB*
// e geometria rígida normal saem resumidas.
constexpr uint32_t kPlayerDumpLines = 1500;
constexpr uint32_t kPlayerDumpBones = 8;    // ossos colapsados listados por geometria skinned
using PlayerBody::kCollapsedScale;
using PlayerBody::ExpectedWorldScale;
using PlayerBody::IsCollapsed;

struct PlayerDumpState {
	uint32_t uiLines     = 0;
	uint32_t uiNodes     = 0;
	uint32_t uiSkinned   = 0;
	uint32_t uiRigid     = 0;
	uint32_t uiCollapsed = 0;  // nós colapsados pelo mundo
	uint32_t uiBnB       = 0;  // subárvores B42BnB* omitidas
	bool Full() const { return uiLines >= kPlayerDumpLines; }
};

const char* SafeName(const NiAVObject* apObject) {
	const char* pName = apObject ? apObject->GetName() : nullptr;
	return pName && *pName ? pName : "-";
}

// Primeiro nó, do próprio objeto para cima, colapsado pelo mundo (ou nullptr).
NiAVObject* FirstCollapsedAncestor(NiAVObject* apObject) {
	for (uint32_t i = 0; World::IsGameObject(apObject) && i < 64; i++, apObject = apObject->m_pkParent)
		if (IsCollapsed(apObject))
			return apObject;
	return nullptr;
}

// Nós, geometrias e colapsados pelo mundo de uma subárvore omitida (profundidade limitada).
void CountSubtree(NiAVObject* apObject, uint32_t auiDepth, uint32_t& aruiNodes, uint32_t& aruiGeos,
                  uint32_t& aruiCollapsed) {
	if (!World::IsGameObject(apObject) || auiDepth > 40)
		return;
	aruiCollapsed += IsCollapsed(apObject);
	if (apObject->IsGeometry()) {
		aruiGeos++;
		return;
	}
	aruiNodes++;
	if (NiNode* pNode = apObject->IsNode())
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++)
			CountSubtree(pNode->m_kChildren.m_pBase[i], auiDepth + 1, aruiNodes, aruiGeos, aruiCollapsed);
}

void DumpPlayerLine(PlayerDumpState& arState, NiAVObject* apObject, uint32_t auiDepth, const char* apSuffix) {
	const NiPoint3& p = apObject->m_kWorld.m_Translate;
	char szCollapsed[64] = "";
	if (IsCollapsed(apObject))
		snprintf(szCollapsed, sizeof(szCollapsed), " << colapsado pelo mundo (esperado %.3f)", ExpectedWorldScale(apObject));
	_MESSAGE("[jogador] %*s%s \"%s\" %p culled %s escala local %.3f mundo %.3f pos (%.0f, %.0f, %.0f)%s%s",
	         int(auiDepth * 2), "", apObject->GetRTTIName(), SafeName(apObject), apObject,
	         (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? "sim" : "não",
	         apObject->m_kLocal.m_fScale, apObject->m_kWorld.m_fScale, p.x, p.y, p.z, szCollapsed, apSuffix);
	arState.uiLines++;
}

void DumpPlayerGeometry(PlayerDumpState& arState, NiGeometry* apGeo, uint32_t auiDepth) {
	auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
	NiSkinInstance* pSkin = apGeo->GetSkinInstance();
	IDirect3DBaseTexture9* pAlpha;
	bool bBranch = false;
	const int32_t iReject = pSkin ? TestSkinned(apGeo, pAlpha) : TestGeometry(apGeo, false, false, pAlpha, bBranch);
	_MESSAGE("[jogador] %*s  | %s shade %s tipo %u flags %08X %08X 1ª pessoa %s | %s", int(auiDepth * 2), "",
	         pSkin ? "skinned" : "rígida", pShade ? pShade->GetRTTIName() : "-",
	         pShade ? uint32_t(pShade->m_eShaderType) : 0u, pShade ? pShade->ulFlags[0].GetField() : 0u,
	         pShade ? pShade->ulFlags[1].GetField() : 0u, pShade && HasFlag(pShade, BSSP_1ST_PERSON) ? "sim" : "não",
	         RejectName(iReject));
	arState.uiLines++;
	if (!pSkin)
		return;

	if (!arState.Full() && pSkin->IsKindOf(*reinterpret_cast<const NiRTTI*>(World::BSDismemberSkinInstanceView::kRTTI))) {
		auto* pDis = reinterpret_cast<World::BSDismemberSkinInstanceView*>(pSkin);
		char szParts[256];
		int iLen = 0;
		const int32_t iCount = pDis->pPartitions ? pDis->iPartitions : 0;
		for (int32_t i = 0; i < iCount && i < 24 && iLen < int(sizeof(szParts)) - 16; i++)
			iLen += snprintf(szParts + iLen, sizeof(szParts) - iLen, " %u:%u", uint32_t(pDis->pPartitions[i].usBodyPart),
			                 uint32_t(pDis->pPartitions[i].ucEnabled));
		szParts[iLen] = 0;
		_MESSAGE("[jogador] %*s  | desmembramento: visível %u, %d partições (parte:ligada)%s", int(auiDepth * 2), "",
		         uint32_t(pDis->ucIsRenderable), pDis->iPartitions, iLen ? szParts : " -");
		arState.uiLines++;
	}

	NiSkinData* pData = pSkin->m_spSkinData.m_pObject;
	if (!pData || !pSkin->m_ppkBones)
		return;
	uint32_t uiCollapsed = 0;
	for (uint32_t g = 0; g < pData->m_uiBones && g < 256; g++) {
		NiAVObject* pBone = pSkin->m_ppkBones[g];
		if (!World::IsGameObject(pBone) || !(pBone->m_kWorld.m_fScale < kCollapsedScale))
			continue;
		if (uiCollapsed++ >= kPlayerDumpBones || arState.Full())
			continue;
		NiAVObject* pAnc = FirstCollapsedAncestor(pBone);
		_MESSAGE("[jogador] %*s  | osso %u %s: escala do mundo %.3f, colapsado em %s", int(auiDepth * 2), "", g,
		         SafeName(pBone), pBone->m_kWorld.m_fScale, pAnc ? SafeName(pAnc) : "nenhum");
		arState.uiLines++;
	}
	if (arState.Full())
		return;
	_MESSAGE("[jogador] %*s  | ossos: %u, com escala do mundo < %.1f: %u", int(auiDepth * 2), "", pData->m_uiBones,
	         kCollapsedScale, uiCollapsed);
	arState.uiLines++;
}

// abUnderCollapsed: algum ancestral já está colapsado pelo mundo (a geometria rígida então é detalhada).
void DumpPlayerObject(PlayerDumpState& arState, NiAVObject* apObject, uint32_t auiDepth, bool abUnderCollapsed) {
	if (!World::IsGameObject(apObject) || arState.Full() || auiDepth > 40)
		return;
	const bool bCollapsed = IsCollapsed(apObject);
	arState.uiCollapsed += bCollapsed;
	const bool bUnder = abUnderCollapsed || bCollapsed;

	if (NiGeometry* pGeo = apObject->IsGeometry()) {
		const bool bSkinned = pGeo->GetSkinInstance() != nullptr;
		arState.uiSkinned += bSkinned;
		arState.uiRigid   += !bSkinned;
		if (!bSkinned && !bUnder && !(apObject->m_kWorld.m_fScale < kCollapsedScale))
			return;  // rígida normal: só na contagem do pai
		DumpPlayerLine(arState, apObject, auiDepth, "");
		DumpPlayerGeometry(arState, pGeo, auiDepth);
		return;
	}
	arState.uiNodes++;
	const char* pName = SafeName(apObject);
	if (strncmp(pName, "B42BnB", 6) == 0) {
		uint32_t uiNodes = 0, uiGeos = 0, uiSubCollapsed = 0;
		CountSubtree(apObject, 0, uiNodes, uiGeos, uiSubCollapsed);
		uiSubCollapsed -= bCollapsed;  // o próprio nó já entrou no total acima
		arState.uiCollapsed += uiSubCollapsed;
		char szSuffix[112];
		snprintf(szSuffix, sizeof(szSuffix), " | subárvore omitida: %u nós, %u geometrias, %u colapsados", uiNodes, uiGeos,
		         uiSubCollapsed);
		DumpPlayerLine(arState, apObject, auiDepth, szSuffix);
		arState.uiBnB++;
		return;
	}
	DumpPlayerLine(arState, apObject, auiDepth, "");
	NiNode* pNode = apObject->IsNode();
	if (!pNode)
		return;
	uint32_t uiRigidHidden = 0;
	for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize && !arState.Full(); i++) {
		NiAVObject* pChild = pNode->m_kChildren.m_pBase[i];
		if (!World::IsGameObject(pChild))
			continue;
		NiGeometry* pGeo = pChild->IsGeometry();
		if (pGeo && !pGeo->GetSkinInstance() && !bUnder && !IsCollapsed(pChild) &&
		    !(pChild->m_kWorld.m_fScale < kCollapsedScale))
			uiRigidHidden++;
		DumpPlayerObject(arState, pChild, auiDepth + 1, bUnder);
	}
	if (uiRigidHidden && !arState.Full()) {
		_MESSAGE("[jogador] %*s(+%u geometrias rígidas normais)", int((auiDepth + 1) * 2), "", uiRigidHidden);
		arState.uiLines++;
	}
}

__declspec(noinline) void DumpPlayerImpl(World::PlayerCharacter* apPlayer) {
	NiNode* pRoot = apPlayer->GetNode();
	NiNode* p1st  = apPlayer->pFirstPersonNode;
	const bool b1st = World::IsGameObject(p1st);
	_MESSAGE("[jogador] dump: jogador %p, isActuallyThirdPerson %u, isThirdPerson %u, raiz 3ª %p (culled %s),"
	         " nó 1ª %p %s \"%s\" (culled %s)", apPlayer, uint32_t(apPlayer->ucIsActuallyThirdPerson),
	         uint32_t(apPlayer->ucIsThirdPerson), pRoot,
	         pRoot ? ((pRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? "sim" : "não") : "-", p1st,
	         b1st ? p1st->GetRTTIName() : "?", b1st ? SafeName(p1st) : "-",
	         b1st ? ((p1st->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? "sim" : "não") : "-");
	PlayerDumpState kState;
	if (b1st) {
		_MESSAGE("[jogador] --- viewmodel ---");
		DumpPlayerObject(kState, p1st, 1, false);
	}
	if (!kState.Full()) {
		_MESSAGE("[jogador] --- corpo de 3ª pessoa ---");
		DumpPlayerObject(kState, pRoot, 1, false);
	}
	if (kState.Full())
		_MESSAGE("[jogador] (dump cortado em %u linhas)", kPlayerDumpLines);
	_MESSAGE("[jogador] fim do dump: %u nós, %u skinned, %u rígidas, %u colapsados pelo mundo, %u subárvores BnB omitidas",
	         kState.uiNodes, kState.uiSkinned, kState.uiRigid, kState.uiCollapsed, kState.uiBnB);
}

void DumpPlayer(World::PlayerCharacter* apPlayer) {
	__try {
		DumpPlayerImpl(apPlayer);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		_MESSAGE("[jogador] ERRO: leitura da árvore do jogador falhou no meio do dump.");
	}
}

// --- Fade node restaurado do jogador (0.3.4, 43º teste) ----------------------------------------------------------
constexpr uint32_t kFadeLogMax = 32;
const void* g_pFadeLogged[kFadeLogMax];
uint32_t    g_uiFadeLogged = 0;

// Fade node restaurado com alpha < 0,25 percorrido mesmo assim (uma linha por nó, até kFadeLogMax por sessão).
void LogRestoredFade(NiAVObject* apNode) {
	if (g_uiFadeLogged >= kFadeLogMax)
		return;
	for (uint32_t i = 0; i < g_uiFadeLogged; i++)
		if (g_pFadeLogged[i] == apNode)
			return;
	g_pFadeLogged[g_uiFadeLogged++] = apNode;
	_MESSAGE("[jogador] fade node restaurado \"%s\" com alpha %.2f: percorrido assim mesmo (a engine nunca o desenhou)",
	         SafeName(apNode), static_cast<World::BSFadeNodeView*>(apNode)->fFadeAlpha);
}

// Área carregada (BSShaderManager::kLoadedRange) lida crua uma vez por frame; extensão <= 0 ou valor não finito
// desliga o teste. VS IsLodInLoadedCells (core/ShadowManagerInternal.h:62-69): geometria pelo centro, nó pelo
// bound inteiro.
struct LoadedArea {
	float fX = 0.0f, fY = 0.0f, fHalfX = 0.0f, fHalfY = 0.0f;
	bool  bValid = false;

	void Read() {
		const float* p = World::LoadedRange();
		bValid = std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::isfinite(p[3]) && p[2] > 0.0f &&
		         p[3] > 0.0f;
		if (bValid) {
			fX = p[0]; fY = p[1]; fHalfX = p[2]; fHalfY = p[3];
		}
	}
	bool Contains(NiAVObject* apObject) const {
		const NiBound* pBound = apObject->m_pWorldBound;
		if (!bValid || !pBound || IsDegenerate(pBound))
			return false;
		const float fReach = apObject->IsGeometry() ? 0.0f : pBound->m_fRadius;
		return fabsf(pBound->m_kCenter.x - fX) + fReach < fHalfX && fabsf(pBound->m_kCenter.y - fY) + fReach < fHalfY;
	}
};

class Walker {
public:
	// apProbe: modo sonda (v0.2, passo 4): só a camada estática, em entradas de hash, sem casters nem mapas.
	Walker(const ShadowFrame& arFrame, const Options& arOptions, CasterLists& arOut, CasterLists* apLayerOut,
	       Stats& arStats, std::vector<StaticEntry>* apProbe = nullptr)
		: rOut(arOut), pLayerOut(apLayerOut), rStats(arStats), pProbe(apProbe) {
		// Por tipo de objeto (v0.3 passo 3, D56).
		for (uint32_t t = 0; t < kObj_Count; t++)
			uiTypeMask[t] = arOptions.uiTypeMask[t] & kAllCascades;
		uiLandMask   = uiTypeMask[Settings::kObj_Land];
		uiLodMask    = uiTypeMask[Settings::kObj_LodLand];
		uiLodObjMask = uiTypeMask[Settings::kObj_LodObject];
		// Só as cascatas redesenhadas neste frame entram nos testes (D39).
		uiActiveMask  = arOptions.uiCascadeMask & kAllCascades;
		// Cache (v0.2, passo 5): nas cascatas com camada, as origens estáticas só entram quando a camada é
		// redesenhada. Sem lista da camada (sonda), sem cache.
		uiLayerMask     = apLayerOut && !apProbe ? arOptions.uiLayerMask & kAllCascades : 0;
		uiLayerDrawMask = arOptions.uiLayerDrawMask & uiLayerMask & uiActiveMask;
		uiStaticMask    = uiActiveMask & (~uiLayerMask | uiLayerDrawMask);
		uiEventMask     = uiLayerMask & ~uiLayerDrawMask;
		uiLandMask   &= uiStaticMask;
		uiLodMask    &= uiStaticMask;
		uiLodObjMask &= uiStaticMask;
		kBoxes.pFrame = &arFrame;
		uiFrame       = arFrame.uiFrame;
		// Corte pela vista (v0.5, D64): nas origens estáticas, fora das cascatas com camada; nunca na sonda.
		uiCullDynamic = arOptions.bCulling && !apProbe ? uiActiveMask : 0u;
		uiCullStatic  = uiCullDynamic & ~uiLayerMask;
		bTrackMotion  = Settings::bFrameStats.Bool() && !apProbe;
		// Tamanho mínimo: multiplicador do tipo × mínimo da cascata, nas 4 cascatas (D56; os atores também, sem o
		// caso da cascata 0 do D45). Multiplicador 0 (ou NaN) = sem teste. Nas peças de ator, 0 desliga o teste
		// inteiro, como na 0.1.8.
		for (uint32_t t = 0; t < kObj_Count; t++) {
			const float fScale = arOptions.fTypeScale[t] > 0.0f ? arOptions.fTypeScale[t] : 0.0f;
			fTypeScale[t] = fScale;
			for (uint32_t i = 0; i < kCascadeCount; i++)
				kBoxes.fMinRadius[t][i] = fScale * fmaxf(arOptions.fMinRadiusTexels[i], 0.0f) *
				                          arFrame.kCascades[i].fTexelWorld;
		}
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			kBoxes.fMinRadius[kRow_Tree][i]  = fminf(kBoxes.fMinRadius[Settings::kObj_Trunk][i],
			                                         kBoxes.fMinRadius[Settings::kObj_Leaf][i]);
			// Folhas também: numa ref de árvore, a geometria comum vai para a camada podada pela linha kRow_Tree.
			kBoxes.fMinRadius[kRow_Layer][i] = fminf(kBoxes.fMinRadius[kRow_Tree][i],
			                                         kBoxes.fMinRadius[Settings::kObj_Static][i]);
		}
	}

	// Corte pela vista (v0.5, D64): auiMask sem as cascatas de auiCullable cuja cápsula fica fora da vista; conta os
	// bits tirados em auiKind (ViewCullKind).
	uint32_t Cull(const NiBound* apBound, uint32_t auiMask, uint32_t auiCullable, uint32_t auiKind) {
		const uint32_t uiTest = auiMask & auiCullable;
		if (!uiTest)
			return auiMask;
		const uint32_t uiCut = uiTest & ~kBoxes.ViewMask(apBound, uiTest);
		for (uint32_t i = 0; i < kCascadeCount; i++)
			rStats.uiViewCulled[i][auiKind] += (uiCut >> i) & 1u;
		return auiMask & ~uiCut;
	}

	// Ator: caixa pela raiz (o bound da geometria skinned fica velho); as peças passam pelo ActorChildMask (D45).
	// auiType: kObj_Npc ou kObj_Player (máscara e tamanho mínimo, D56). Retorna o número de geometrias skinned aceitas.
	uint32_t WalkActor(NiNode* apRoot, uint32_t auiType) {
		if (!apRoot || (apRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
			return 0;
		if (apRoot->IsFadeNode() && static_cast<World::BSFadeNodeView*>(apRoot)->fFadeAlpha < 0.25f)
			return 0;  // ator sumindo (fade) não faz sombra inteira
		bool bSmall;
		uint32_t uiMask = kBoxes.Test(apRoot->m_pWorldBound, uiActiveMask & uiTypeMask[auiType], nullptr, bSmall);
		uiMask = Cull(apRoot->m_pWorldBound, uiMask, uiCullDynamic, kCull_Actor);
		if (!uiMask)
			return 0;
		rStats.uiActors++;
		const uint32_t uiBefore = rStats.uiSkinned;
		uiActorType = auiType;
		bActorParts = fTypeScale[auiType] > 0.0f;
		bPlayerBody = auiType == Settings::kObj_Player && PlayerBody::Active();
		bActor = true;
		WalkTree(apRoot, uiMask, kSrc_Actor);
		bActor = false;
		bPlayerBody = false;
		return rStats.uiSkinned - uiBefore;
	}

	// LOD de terreno: a raiz do BGSTerrainManager, com a máscara direto (VS core/ShadowSunCascades.cpp:93-95).
	// APP_CULLED respeitado (níveis de LOD inativos); bound degenerado passa sem teste de caixa.
	void WalkLodLand() {
		WalkLodRoot(World::LodLandRoot(), uiLodMask, rStats.kLod, g_kLodLandDump, true);
	}

	// LOD de objetos (passo 3): mesma travessia, com raio mínimo e sem o que cai dentro das células carregadas
	// (lá os objetos completos já fazem sombra; VS LodSkipLoaded). Geometria pelo caminho normal (opaco/alpha).
	void WalkLodObjects() {
		kLoaded.Read();
		WalkLodRoot(World::LodObjectRoot(), uiLodObjMask, rStats.kLodObj, g_kLodObjDump, false);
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
			if (bTrackMotion && pRoot)
				TrackRefState(pRef, pRoot);
			const uint8_t ucType = pRef->pBaseForm ? pRef->pBaseForm->ucFormType : 0;
			// Cache (v0.2, passo 5): refs paradas acompanhadas antes do teste de culled (o culled troca o estado).
			LayerRef* pLayer      = nullptr;
			bool      bLayerMoved = false;
			if (uiLayerMask && pRoot && IsStillType(ucType))
				pLayer = TrackLayerRef(pRef, pRoot, bLayerMoved);
			if (!pRoot || (pRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
				continue;
			rStats.uiRefs++;
			// Movimento antes do teste de caixa: o mapa fica em dia também para as refs fora das cascatas deste
			// frame (a sonda o consulta com outra caixa). Com o cache, o das refs paradas vem do mapa dele.
			bool bMoved = bTrackMotion && RefMoved(pRef, pRoot->m_kWorld, uiFrame);
			if (pLayer)
				bMoved = bLayerMoved;
			bool bSmall;
			uint32_t uiMask = kBoxes.Test(pRoot->m_pWorldBound, uiActiveMask, nullptr, bSmall);
			if (!uiMask) {
				rStats.uiRefsCulled++;
				continue;
			}
			// Estático × dinâmico (v0.2, passo 1): tipo do form base e movimento recente da raiz.
			rStats.uiRefTypes[ucType]++;
			bool bDynamic = true;
			ucRefDynReason = kDynGeo_Type;
			if (ucType == World::TESForm::kType_Door)
				rStats.uiDynamicRefs[kDyn_Door]++;
			else if (ucType == World::TESForm::kType_MoveableStatic)
				rStats.uiDynamicRefs[kDyn_Moveable]++;
			else if (!IsStillType(ucType))
				rStats.uiDynamicRefs[kDyn_OtherType]++;
			else
				bDynamic = false;
			if (pProbe) {
				// Sonda: só consulta o mapa de movimento da travessia principal.
				if (bDynamic || RefMovedRecently(pRef, uiFrame))
					continue;
			}
			else if (bMoved) {
				rStats.uiDynamicRefs[kDyn_Moved]++;
				if (!bDynamic)
					ucRefDynReason = kDynGeo_Moved;
				bDynamic = true;
			}
			// Por tipo (v0.3 passo 3, D56): a ref só segue nas cascatas dos tipos que ela pode emitir. Árvore:
			// troncos e folhas; outra ref parada: estáticos e dinâmicos (sub-árvore com controlador); ref dinâmica:
			// dinâmicos. Os nós da ref são podados pelo tamanho mínimo do tipo dela (árvore: o menor entre troncos
			// e folhas); a sub-árvore com controlador de uma ref parada, pelo dos estáticos (aproximação, D56).
			const bool bTree = ucType == World::TESForm::kType_Tree;
			if (bTree) {
				uiMask &= uiTypeMask[Settings::kObj_Trunk] | uiTypeMask[Settings::kObj_Leaf];
				pNodeMinRadius = kBoxes.fMinRadius[kRow_Tree];
			}
			else if (bDynamic) {
				uiMask &= uiTypeMask[Settings::kObj_Dynamic];
				pNodeMinRadius = kBoxes.fMinRadius[Settings::kObj_Dynamic];
			}
			else {
				uiMask &= uiTypeMask[Settings::kObj_Static] | uiTypeMask[Settings::kObj_Dynamic];
				pNodeMinRadius = kBoxes.fMinRadius[Settings::kObj_Static];
			}
			if (!uiMask)
				continue;
			// Corte pela vista (v0.5, D64): ref parada só nas cascatas sem camada (a camada guarda a ref inteira, e o
			// ucDynSub continua com as cascatas da caixa); a dinâmica em todas. Os nós da ref seguem a mesma regra.
			uiNodeCull = bDynamic ? uiCullDynamic : uiCullStatic;
			uiMask = Cull(pRoot->m_pWorldBound, uiMask, uiNodeCull, bDynamic ? kCull_DynamicRef : kCull_StaticRef);
			if (!uiMask) {
				uiNodeCull = 0;
				continue;
			}
			// Cache: ref parada sem nada a emitir neste frame (as estáticas dela estão na camada congelada e ela não
			// tem sub-árvore dinâmica nessas cascatas): a árvore não é percorrida.
			if (pLayer && !bDynamic && !(uiMask & uiStaticMask) && !(uiMask & pLayer->ucDynSub)) {
				rStats.uiLayerRefsSkipped++;
				uiNodeCull = 0;
				continue;
			}
			ucRefCtl = kCtl_None;
			pCurRef  = pRef;
			bInRef   = true;
			uiRefDynFound = 0;
			WalkTree(pRoot, uiMask, bDynamic ? kSrc_Dynamic : kSrc_Static);
			bInRef   = false;
			pCurRef  = nullptr;
			uiNodeCull = 0;
			pNodeMinRadius = kBoxes.fMinRadius[Settings::kObj_Static];
			if (pLayer && !bDynamic) {
				// Controlador dinâmico visto na ref: todas as cascatas percorridas, mesmo com a geometria podada
				// (culled, pequena) neste frame. Na entrada nova, os bits de "desconhecido" saem.
				const uint32_t uiFound = uiRefDynFound | (ucRefCtl >= kCtl_FirstDynamic ? uiMask : 0u);
				pLayer->ucDynSub  = uint8_t((pLayer->ucDynSub & ~(pLayer->ucUnknown & uiMask)) | uiFound);
				pLayer->ucUnknown = uint8_t(pLayer->ucUnknown & ~uiMask);
			}
			rStats.uiDynamicRefs[kDyn_Controller] += ucRefCtl != kCtl_None;
			rStats.uiRefCtl[ucRefCtl] += ucRefCtl != kCtl_None;
		}
	}

private:
	struct Entry {
		NiAVObject* pObject;
		uint32_t    uiMask;
		uint8_t     ucCtl;  // classe de controlador mais forte entre ele e os ancestrais (ControllerClass)
	};

	CasterLists& rOut;
	CasterLists* pLayerOut;               // estáticos das camadas redesenhadas (v0.2, passo 5); nulo na sonda
	Stats&       rStats;
	LightBoxes   kBoxes;
	uint32_t     uiTypeMask[kObj_Count];  // cascatas de cada tipo de objeto (D56)
	float        fTypeScale[kObj_Count];  // multiplicador do tamanho mínimo de cada tipo (>= 0)
	const float* pNodeMinRadius = nullptr; // tamanho mínimo dos nós da ref percorrida (linha de kBoxes.fMinRadius)
	uint32_t     uiActorType = Settings::kObj_Npc;  // tipo do ator percorrido
	uint32_t     uiActiveMask = kAllCascades;
	uint32_t     uiLayerMask     = 0;     // cascatas com camada estática (cache ligado)
	uint32_t     uiLayerDrawMask = 0;     // camadas redesenhadas neste frame
	uint32_t     uiStaticMask    = kAllCascades;  // cascatas em que as origens estáticas são emitidas neste frame
	uint32_t     uiEventMask     = 0;     // camadas congeladas neste frame: as que um evento suja
	uint32_t     uiRefDynFound   = 0;     // cascatas em que a ref percorrida emitiu geometria não estática
	uint32_t     uiCullDynamic   = 0;     // cascatas com corte pela vista nas origens dinâmicas e nos atores (v0.5)
	uint32_t     uiCullStatic    = 0;     // idem nas origens estáticas (sem as cascatas com camada)
	uint32_t     uiNodeCull      = 0;     // cascatas com corte nos nós da árvore percorrida (ChildMask)
	uint32_t     uiLandMask = 0;
	uint32_t     uiLodMask  = 0;
	bool         bLand      = false;  // percorrendo o nó do terreno: sem raio mínimo
	bool         bInRef     = false;  // percorrendo uma ref de célula: controladores marcam dinâmico
	uint8_t      ucRefCtl   = kCtl_None;  // classe de controlador mais forte na ref percorrida
	uint8_t      ucRefDynReason = kDynGeo_Type;  // ref dinâmica: por tipo ou por movimento
	TESObjectREFR* pCurRef  = nullptr;    // ref percorrida (entradas da sonda)
	std::vector<StaticEntry>* pProbe = nullptr;  // modo sonda (v0.2, passo 4)
	bool         bTrackMotion = false;    // iVSFrameStats: mapa de movimento das refs
	uint32_t     uiFrame    = 0;
	uint32_t     uiLodObjMask = 0;
	bool         bLodLand   = false;  // percorrendo o LOD de terreno: sem raio mínimo, bound degenerado passa
	bool         bLodObject = false;  // percorrendo o LOD de objetos: bound degenerado passa, poda dentro da área carregada
	LodStats*    pLodStats  = nullptr;  // contadores do LOD percorrido (nullptr fora do LOD)
	LodDumpState* pLodDump  = nullptr;
	LoadedArea   kLoaded;

	// Enable/Disable, culled e fade da raiz (v0.2, passo 4), antes do teste de APP_CULLED.
	void TrackRefState(TESObjectREFR* apRef, NiNode* apRoot) {
		uint8_t ucState = 0;
		const bool bDisabled = (apRef->uiFlags & World::TESForm::kFlag_Disabled) != 0;
		const bool bCulled   = (apRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) != 0;
		ucState |= bDisabled ? kRefState_Disabled : 0;
		ucState |= bCulled ? kRefState_Culled : 0;
		if (!bCulled && apRoot->IsFadeNode()) {
			const float fFade = static_cast<World::BSFadeNodeView*>(apRoot)->fFadeAlpha;
			ucState |= fFade < 0.25f ? kRefState_Faded : 0;
			rStats.uiRefMidFade += fFade > 0.0f && fFade < 1.0f;
		}
		rStats.uiRefDisabledVisible += bDisabled && !bCulled;
		auto [it, bNew] = g_kRefState.try_emplace(apRef);
		if (!bNew) {
			const uint8_t ucDiff = it->second.ucState ^ ucState;
			rStats.uiRefDisableToggles += (ucDiff & kRefState_Disabled) != 0;
			rStats.uiRefCulledToggles  += (ucDiff & kRefState_Culled) != 0;
			rStats.uiRefFadeToggles    += (ucDiff & kRefState_Faded) != 0;
		}
		it->second = { ucState, uiFrame };
	}

	// Cache (v0.2, passo 5; D48): movimento, Enable/Disable e culled da raiz de uma ref parada. Entrada nova ou
	// estado mudado suja as camadas congeladas cuja caixa (com tamanho mínimo) contém a ref agora ou continha no
	// evento anterior. arbMoved: moveu nos últimos kMovedFrames frames (a ref vai como dinâmica).
	LayerRef* TrackLayerRef(TESObjectREFR* apRef, NiNode* apRoot, bool& arbMoved) {
		const NiTransform& x = apRoot->m_kWorld;
		const float fPos[3] = { x.m_Translate.x, x.m_Translate.y, x.m_Translate.z };
		const float fDir[3] = { x.m_Rotate.m_pEntry[0][0], x.m_Rotate.m_pEntry[1][0], x.m_Rotate.m_pEntry[2][0] };
		auto [it, bNew] = g_kLayerRefs.try_emplace(apRef);
		LayerRef& e = it->second;
		if (bNew) {
			e.uiLastMoved = UINT32_MAX;
			e.ucState     = 0;
			e.ucMask      = 0;
			e.ucDynSub    = uint8_t(kAllCascades);  // desconhecido: percorre até saber
			e.ucUnknown   = uint8_t(kAllCascades);
			e.kBound      = NiBound();
		}
		else {
			bool bMoved = false;
			for (int i = 0; i < 3; i++)
				bMoved = bMoved || !(fabsf(fPos[i] - e.fPos[i]) <= 0.01f) || !(fabsf(fDir[i] - e.fDir[i]) <= 1e-4f);
			if (bMoved)
				e.uiLastMoved = uiFrame;
		}
		for (int i = 0; i < 3; i++) {
			e.fPos[i] = fPos[i];
			e.fDir[i] = fDir[i];
		}
		e.uiLastSeen = uiFrame;
		arbMoved = e.uiLastMoved != UINT32_MAX && uiFrame - e.uiLastMoved < kMovedFrames;
		const NiBound kOldBound = e.kBound;
		const bool    bHadBound = !bNew && kOldBound.m_fRadius > 0.0f;
		if (const NiBound* pBound = apRoot->m_pWorldBound)
			e.kBound = *pBound;

		uint8_t ucState = arbMoved ? kLayer_Moved : 0;
		ucState |= (apRef->uiFlags & World::TESForm::kFlag_Disabled) ? kLayer_Disabled : 0;
		ucState |= (apRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? kLayer_Culled : 0;
		if (bNew || ucState != e.ucState) {
			bool bSmall;
			const uint32_t uiNow  = kBoxes.Test(apRoot->m_pWorldBound, uiLayerMask, kBoxes.fMinRadius[kRow_Layer], bSmall);
			// Posição antiga: o bound do frame anterior (teleporte por script) e as cascatas do evento anterior.
			const uint32_t uiOld  = bHadBound ? kBoxes.Test(&kOldBound, uiLayerMask, kBoxes.fMinRadius[kRow_Layer], bSmall)
			                                  : 0u;
			const uint32_t uiHit  = (uiNow | uiOld | e.ucMask) & uiEventMask;
			const uint8_t  ucDiff = bNew ? 0 : uint8_t(ucState ^ e.ucState);
			e.ucMask  = uint8_t(uiNow);
			e.ucState = ucState;
			if (uiHit) {
				rStats.uiLayerEventMask |= uiHit;
				if (bNew || (ucDiff & kLayer_Gone))
					rStats.uiLayerEvents[kEvt_New]++;
				rStats.uiLayerEvents[kEvt_Moved]    += (ucDiff & kLayer_Moved) != 0;
				rStats.uiLayerEvents[kEvt_Disabled] += (ucDiff & kLayer_Disabled) != 0;
				rStats.uiLayerEvents[kEvt_Culled]   += (ucDiff & kLayer_Culled) != 0;
			}
		}
		return &e;
	}

public:
	// Cache: refs paradas vistas no frame anterior e não neste (apagadas, 3D descarregado) sujam as camadas
	// congeladas pelo bound guardado. A chave não é desreferenciada. Quem volta acha o estado kLayer_Gone e gera
	// um evento de troca de estado.
	void SweepGoneRefs() {
		if (!uiLayerMask)
			return;
		for (auto& [pKey, e] : g_kLayerRefs) {
			if (e.uiLastSeen != uiFrame - 1 || (e.ucState & kLayer_Gone))
				continue;
			bool bSmall;
			const uint32_t uiOld = e.kBound.m_fRadius > 0.0f
			                           ? kBoxes.Test(&e.kBound, uiLayerMask, kBoxes.fMinRadius[kRow_Layer], bSmall) : 0u;
			const uint32_t uiHit = (uiOld | e.ucMask) & uiEventMask;
			e.ucState = kLayer_Gone;
			if (uiHit) {
				rStats.uiLayerEventMask |= uiHit;
				rStats.uiLayerEvents[kEvt_Gone]++;
			}
		}
	}
private:

	void WalkLodRoot(NiNode* apRoot, uint32_t auiMask, LodStats& arLod, LodDumpState& arDump, bool abLand) {
		if (!auiMask)
			return;
		if (!apRoot) {
			arLod.uiNoRoot++;
			return;
		}
		if (!World::IsGameObject(apRoot) || !apRoot->IsNode()) {
			arLod.uiBadRoot++;
			return;
		}
		if (!pProbe)  // a sonda usa a caixa congelada: o dump é da travessia principal
			MaybeDumpLod(arDump, apRoot, kBoxes, auiMask);
		if (apRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) {
			arLod.uiRootCulled++;
			return;
		}
		arLod.uiWalked++;
		bLodLand   = abLand;
		bLodObject = !abLand;
		pLodStats  = &arLod;
		pLodDump   = &arDump;
		uiNodeCull = uiCullStatic;
		WalkTree(apRoot, auiMask, abLand ? kSrc_LodLand : kSrc_LodObject);
		uiNodeCull = 0;
		bLodLand   = false;
		bLodObject = false;
		pLodStats  = nullptr;
		pLodDump   = nullptr;
	}

	// Poda do LOD de objetos dentro das células carregadas.
	bool SkipLoaded(NiAVObject* apChild) {
		if (!bLodObject || (apChild->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) || !kLoaded.Contains(apChild))
			return false;  // culled fica para o ChildMask (contador próprio)
		pLodStats->uiPrunedLoaded++;
		return true;
	}
	bool         bActor     = false;  // percorrendo um ator: nós herdam a máscara da raiz, peças passam pelo ActorChildMask
	bool         bActorParts = false; // multiplicador do tipo do ator > 0: peças de ator testadas (D45, D56)
	bool         bPlayerBody = false; // jogador em 1ª pessoa com ossos restaurados (PlayerBody, v0.4 passo 2)

	// Terreno: filho kNode_Land do nó raiz da célula (VS core/ShadowSunCascades.cpp:109-120), que também
	// passa a máscara direto para os filhos.
	void WalkLand(TESObjectCELL* apCell) {
		if (!uiLandMask)
			return;
		LandStats& rLand = rStats.kLand;
		rLand.uiCells++;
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
		uiNodeCull = uiCullStatic;
		WalkTree(pLandNode, uiLandMask, kSrc_Land);
		uiNodeCull = 0;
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

	// Uma vez: primeira geometria do LOD aceita, com a declaração (o morph lê TEXCOORD1), o morph, o drop
	// e a área carregada usados no VS do mapa.
	void LogLodOnce(NiGeometry* apGeo, float afMorph) {
		static bool bLogged = false;
		if (bLogged)
			return;
		bLogged = true;
		auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
		NiGeometryBufferData* pBuff = apGeo->GetModelData()->m_pkBuffData;
		const ShadowFrame& f = *kBoxes.pFrame;
		_MESSAGE("LOD de terreno: primeira geometria %p (%s), shader tipo %u índice 0x%X, verts %u, streams %u, FVF 0x%X,"
		         " raio %.0f, morph %.3f | drop %.1f, área carregada relativa (%.0f, %.0f) ± (%.0f, %.0f)", apGeo,
		         apGeo->IsTriStrips() ? "strips" : "shape", pShade ? uint32_t(pShade->m_eShaderType) : 0u,
		         pShade ? pShade->uiShaderIndex : 0u, pBuff->m_uiVertCount, pBuff->m_uiStreamCount, pBuff->m_uiFVF,
		         apGeo->m_pWorldBound ? apGeo->m_pWorldBound->m_fRadius : 0.0f, afMorph, f.fLodLandDrop,
		         f.fLoadedRange[0], f.fLoadedRange[1], f.fLoadedRange[2], f.fLoadedRange[3]);
		CasterDraw::LogDeclaration("LOD de terreno", pBuff->m_hDeclaration);
	}

	// Uma vez: primeira geometria do LOD de objetos aceita, com o shader e a declaração.
	static void LogLodObjectOnce(NiGeometry* apGeo, bool abAlpha) {
		static bool bLogged = false;
		if (bLogged)
			return;
		bLogged = true;
		auto* pShade = apGeo->GetShadeProperty<BSShaderProperty>();
		NiGeometryBufferData* pBuff = apGeo->GetModelData()->m_pkBuffData;
		_MESSAGE("LOD de objetos: primeira geometria %p (%s), shader %s tipo %u índice 0x%X, alpha test %s, verts %u,"
		         " streams %u, FVF 0x%X, raio %.0f.", apGeo, apGeo->IsTriStrips() ? "strips" : "shape",
		         pShade ? pShade->GetRTTIName() : "-", pShade ? uint32_t(pShade->m_eShaderType) : 0u,
		         pShade ? pShade->uiShaderIndex : 0u, abAlpha ? "sim" : "não", pBuff->m_uiVertCount, pBuff->m_uiStreamCount,
		         pBuff->m_uiFVF, apGeo->m_pWorldBound ? apGeo->m_pWorldBound->m_fRadius : 0.0f);
		CasterDraw::LogDeclaration("LOD de objetos", pBuff->m_hDeclaration);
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

	// Filho dentro de um ator (D45). Nós intermediários herdam a máscara (o bound deles pode ser velho).
	// Peça rígida: o bound do mundo é confiável, então posição e tamanho pelo mínimo das peças. Peça skinned:
	// o bound do mundo é velho; só o tamanho, pelo bound do modelo × escala do mundo, e a posição é a da raiz.
	// Bound sem conta (degenerado no mundo, raio do modelo <= 1: arma recém-equipada, NIF de mod sem bound)
	// passa sem teste, como na 0.1.8.
	uint32_t ActorChildMask(NiAVObject* apObject, uint32_t auiParentMask) {
		NiGeometry* pGeo = apObject->IsGeometry();
		if (!pGeo)
			return auiParentMask;
		uint32_t uiIn, uiOut;
		uint32_t uiKind;
		if (pGeo->GetSkinInstance()) {
			NiGeometryData* pData = pGeo->GetModelData();
			if (!pData || !(pData->m_kBound.m_fRadius > 1.0f))
				return auiParentMask;  // sem dados o TestSkinned descarta; sem bound, passa
			uiKind = 1;
			uiIn   = auiParentMask;
			uiOut  = kBoxes.SizeMask(pData->m_kBound.m_fRadius * pGeo->m_kWorld.m_fScale, uiIn,
			                         kBoxes.fMinRadius[uiActorType]);
		}
		else {
			if (IsDegenerate(apObject->m_pWorldBound))
				return auiParentMask;
			uiKind = 0;
			bool bSmall;
			uiIn = kBoxes.Test(apObject->m_pWorldBound, auiParentMask, nullptr, bSmall);
			uiOut = apObject->m_pWorldBound
			            ? kBoxes.SizeMask(apObject->m_pWorldBound->m_fRadius, uiIn, kBoxes.fMinRadius[uiActorType]) : uiIn;
		}
		const uint32_t uiPruned = uiIn & ~uiOut;
		for (uint32_t i = 0; i < kCascadeCount; i++)
			rStats.uiActorSmall[uiKind][i] += (uiPruned >> i) & 1u;
		return uiOut;
	}

	// Peça restaurada do jogador (v0.4 passo 2, D60): só o tamanho, pelo bound do modelo × escala restaurada (o do
	// mundo está colapsado); a posição é a da raiz. Nós e bound sem conta passam com a máscara do pai.
	uint32_t RestoredChildMask(NiAVObject* apObject, const NiTransform& arWorld, uint32_t auiParentMask) {
		NiGeometry* pGeo = apObject->IsGeometry();
		if (!pGeo || !bActorParts)
			return auiParentMask;
		NiGeometryData* pData = pGeo->GetModelData();
		if (!pData || !(pData->m_kBound.m_fRadius > 1.0f))
			return auiParentMask;
		const uint32_t uiOut = kBoxes.SizeMask(pData->m_kBound.m_fRadius * fabsf(arWorld.m_fScale), auiParentMask,
		                                       kBoxes.fMinRadius[uiActorType]);
		const uint32_t uiPruned = auiParentMask & ~uiOut;
		const uint32_t uiKind   = pGeo->GetSkinInstance() ? 1 : 0;
		for (uint32_t i = 0; i < kCascadeCount; i++)
			rStats.uiActorSmall[uiKind][i] += (uiPruned >> i) & 1u;
		return uiOut;
	}

	// Tipo de objeto de uma geometria aceita (D56): o contexto da travessia (LOD, terreno, ator) vem antes; numa
	// ref, folha e tronco pelo shader e o resto pela origem (estático ou dinâmico).
	uint32_t GeometryType(CasterKind aeKind, CasterSource aeSource, bool abBranch) const {
		if (bLodLand)
			return Settings::kObj_LodLand;
		if (bLodObject)
			return Settings::kObj_LodObject;
		if (bLand)
			return Settings::kObj_Land;
		if (bActor)
			return uiActorType;
		if (aeKind == kKind_Leaf)
			return Settings::kObj_Leaf;
		if (abBranch)
			return Settings::kObj_Trunk;
		return aeSource == kSrc_Dynamic ? Settings::kObj_Dynamic : Settings::kObj_Static;
	}

	// Tamanho mínimo do filho (D56): terreno e LOD de terreno sem teste; LOD de objetos pelo dele; numa ref, folha e
	// tronco pelo próprio tipo e o resto pelo tipo da ref (pNodeMinRadius).
	const float* ChildMinRadius(NiAVObject* apObject) const {
		if (bLand || bLodLand)
			return nullptr;
		if (bLodObject)
			return kBoxes.fMinRadius[Settings::kObj_LodObject];
		if (NiGeometry* pGeo = apObject->IsGeometry()) {
			auto* pShade = pGeo->GetShadeProperty<BSShaderProperty>();
			if (pShade && pShade->m_eShaderType == NiShadeProperty::PROP_SpeedTreeLeaf)
				return kBoxes.fMinRadius[Settings::kObj_Leaf];
			if (pShade && pShade->m_eShaderType == NiShadeProperty::PROP_SpeedTreeBranch)
				return kBoxes.fMinRadius[Settings::kObj_Trunk];
		}
		return pNodeMinRadius ? pNodeMinRadius : kBoxes.fMinRadius[Settings::kObj_Static];
	}

	// Máscara do filho dentro da do pai; 0 = desligado, pequeno demais ou fora de todas as caixas.
	uint32_t ChildMask(NiAVObject* apObject, uint32_t auiParentMask) {
		if (apObject->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) {
			rStats.kLand.uiPrunedCulled += bLand;
			if (pLodStats)
				pLodStats->uiPrunedCulled++;
			return 0;
		}
		// Peça sob osso restaurado do jogador: bound e escala do mundo colapsados, então sem caixa.
		if (bPlayerBody)
			if (const NiTransform* pRestored = PlayerBody::Find(apObject))
				return RestoredChildMask(apObject, *pRestored, auiParentMask);
		if (bActor)
			return bActorParts ? ActorChildMask(apObject, auiParentMask) : auiParentMask;
		if (bLodLand && IsDegenerate(apObject->m_pWorldBound)) {
			pLodStats->uiDegenerate++;
			return auiParentMask;
		}
		bool bSmall;
		uint32_t uiMask = kBoxes.Test(apObject->m_pWorldBound, auiParentMask, ChildMinRadius(apObject), bSmall);
		if (bSmall && !pLodStats)
			rStats.uiSmall++;  // o LOD conta em pLodStats->uiPrunedOutside
		if (uiMask && uiNodeCull) {
			// Corte pela vista (v0.5, D64): contado à parte, não em uiPrunedOutside.
			const uint32_t uiKind = bLand ? kCull_Land : bLodLand ? kCull_LodLand : bLodObject ? kCull_LodObject : kCull_Node;
			uiMask = Cull(apObject->m_pWorldBound, uiMask, uiNodeCull, uiKind);
			if (!uiMask)
				return 0;
		}
		if (!uiMask) {
			rStats.kLand.uiPrunedOutside += bLand;
			if (pLodStats)
				pLodStats->uiPrunedOutside++;
		}
		return uiMask;
	}

	// Estatística das geometrias de ref de célula (v0.2, passo 4): motivo da dinâmica, estáticas pelo critério
	// da 0.1.10 e movimento real das geometrias sob controlador nas refs de tipo parado.
	void CountRefGeometry(NiGeometry* apGeo, CasterSource aeRefSource, CasterSource aeSource, uint8_t aucCtl,
	                      uint32_t auiMask) {
		uint32_t uiReason = kDynGeo_Count;
		if (aeRefSource == kSrc_Dynamic)
			uiReason = ucRefDynReason;
		else if (aeSource == kSrc_Dynamic)
			uiReason = aucCtl == kCtl_Moves ? kDynGeo_CtlMoves : aucCtl == kCtl_Visibility ? kDynGeo_CtlVis : kDynGeo_CtlUnknown;
		const bool bOldStatic = aeRefSource == kSrc_Static && aucCtl == kCtl_None;
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			if (!(auiMask & (1u << i)))
				continue;
			if (uiReason < kDynGeo_Count)
				rStats.uiDynGeo[i][uiReason]++;
			rStats.uiStaticOld[i] += bOldStatic;
		}
		if (bTrackMotion && aeRefSource == kSrc_Static && aucCtl != kCtl_None) {
			rStats.uiCtlGeo[aucCtl]++;
			rStats.uiCtlGeoMoved[aucCtl] += Moved(g_kGeoMotion, apGeo, apGeo->m_kWorld, uiFrame);
		}
	}

	static int32_t Quantize(float afValue, float afScale, int32_t aiMax) {
		const float f = afValue * afScale;
		if (!(f > -float(aiMax)))
			return -aiMax;
		if (!(f < float(aiMax)))
			return aiMax;
		return int32_t(lrintf(f));
	}

	void AddProbeEntry(NiGeometry* apGeo, float afMorph, CasterSource aeSource, const void* apAlphaTexture) {
		const NiTransform& x = apGeo->m_kWorld;
		StaticEntry e;
		e.pGeometry = apGeo;
		e.pRef      = pCurRef;
		e.pRTTI     = apGeo->GetRTTIName();
		e.pAlpha    = apAlphaTexture;
		e.iPos[0]   = Quantize(x.m_Translate.x, 10.0f, INT32_MAX / 2);
		e.iPos[1]   = Quantize(x.m_Translate.y, 10.0f, INT32_MAX / 2);
		e.iPos[2]   = Quantize(x.m_Translate.z, 10.0f, INT32_MAX / 2);
		for (int k = 0; k < 3; k++)
			e.sDir[k] = int16_t(Quantize(x.m_Rotate.m_pEntry[k][0], 10000.0f, 32000));
		e.ucMorph   = uint8_t(Quantize(afMorph, 255.0f, 255) & 0xFF);
		e.ucSource  = uint8_t(aeSource);
		e.ucRefType = pCurRef && pCurRef->pBaseForm ? pCurRef->pBaseForm->ucFormType : 0;
		e.uiFormID  = pCurRef ? pCurRef->uiFormID : 0;
		pProbe->push_back(e);
	}

	// aeSource: origem das geometrias da árvore. Numa ref estática, a sub-árvore de um nó com controlador vira
	// dinâmica; as folhas sempre têm origem própria.
	void WalkTree(NiNode* apRoot, uint32_t auiMask, CasterSource aeSource) {
		kStack.clear();
		kStack.push_back({ apRoot, auiMask, kCtl_None });
		while (!kStack.empty()) {
			const Entry kEntry = kStack.back();
			kStack.pop_back();
			NiAVObject* pObject = kEntry.pObject;
			uint8_t ucCtl = kEntry.ucCtl;
			if (bInRef && pObject->m_spControllers.m_pObject) {
				const char* pNames[kCtlMaxChain];
				uint8_t     ucClasses[kCtlMaxChain];
				const uint32_t n = ReadControllers(pObject, pNames, ucClasses);
				for (uint32_t k = 0; k < n; k++) {
					ucCtl = ucClasses[k] > ucCtl ? ucClasses[k] : ucCtl;
					if (bTrackMotion) {
						rStats.uiCtlPerClass[ucClasses[k]]++;
						AddControllerName(rStats, pNames[k], ucClasses[k]);
					}
				}
				if (!n)
					ucCtl = ucCtl > kCtl_Unknown ? ucCtl : kCtl_Unknown;  // controlador podre: por cautela
				ucRefCtl = ucCtl > ucRefCtl ? ucCtl : ucRefCtl;
			}

			if (NiGeometry* pGeo = pObject->IsGeometry()) {
				IDirect3DBaseTexture9* pAlphaTexture = nullptr;
				const float*           pLeafBase     = nullptr;
				CasterKind             eKind         = kKind_Static;
				bool                   bBranch       = false;
				float                  fMorph        = 1.0f;
				uint8_t                ucFlags       = 0;
				bool                   bBlendAsTest  = false;
				int32_t                iReject;
				if (bLodLand) {
					eKind   = kKind_LodLand;
					iReject = TestLodLand(pGeo, fMorph);
				}
				else if (bActor && pGeo->GetSkinInstance()) {
					eKind   = kKind_Skinned;
					iReject = TestSkinned(pGeo, pAlphaTexture);
					ucFlags = bPlayerBody ? kCasterFlag_Restored : 0;
				}
				else if (!bLand && IsLeaf(pGeo)) {
					eKind   = kKind_Leaf;
					// Folha do LOD de objetos: segue a opção do LOD de objetos (D56).
					iReject = uiTypeMask[bLodObject ? Settings::kObj_LodObject : Settings::kObj_Leaf]
					              ? TestLeaf(pGeo, pAlphaTexture, pLeafBase) : kReject_ShaderType;
				}
				else {
					ucFlags = bPlayerBody && PlayerBody::Find(pGeo) ? kCasterFlag_Restored : 0;
					// Cabelo e acessórios FaceGen do jogador (alpha blend): com alpha test, em 1ª e 3ª pessoa (D60).
					const bool bFaceGen = bActor && uiActorType == Settings::kObj_Player &&
					                      !strncmp(SafeName(pGeo), "FaceGen", 7);
					iReject = TestGeometry(pGeo, bLand, bLodObject || uiTypeMask[Settings::kObj_Trunk] != 0, pAlphaTexture,
					                       bBranch, bFaceGen, &bBlendAsTest);
				}
				rStats.kLand.uiGeometry += bLand;
				if (pLodStats)
					pLodStats->uiGeometry++;
				if (iReject >= 0) {
					rStats.uiRejected[iReject]++;
					if (bLand)
						rStats.kLand.uiRejected[iReject]++;
					if (pLodStats)
						pLodStats->uiRejected[iReject]++;
				}
				else {
					CasterSource eSource = aeSource;
					if (eKind == kKind_Leaf)
						eSource = kSrc_Leaf;  // também no LOD de objetos: vai no pass das folhas
					else if (eSource == kSrc_Static && ucCtl >= kCtl_FirstDynamic)
						eSource = kSrc_Dynamic;
					const bool bStaticSrc = eSource == kSrc_Static || eSource == kSrc_Land || eSource == kSrc_LodLand ||
					                        eSource == kSrc_LodObject;
					// Cache: a ref tem sub-árvore não estática nessas cascatas (antes do filtro por tipo, para a
					// travessia da ref não depender da máscara do tipo).
					if (bInRef && !bStaticSrc && !pProbe)
						uiRefDynFound |= kEntry.uiMask;
					// Por tipo (v0.3 passo 3, D56): só nas cascatas do tipo da geometria.
					const uint32_t uiEmit = kEntry.uiMask & uiTypeMask[GeometryType(eKind, eSource, bBranch)];
					if (!uiEmit)
						continue;
					if (bLand)
						LogLandOnce(pGeo);
					if (bLodLand)
						LogLodOnce(pGeo, fMorph);
					if (bLodObject)
						LogLodObjectOnce(pGeo, pAlphaTexture != nullptr);
					if (pLodStats) {
						pLodDump->bAccepted = pLodDump->bAccepted || !pProbe;
						pLodStats->uiAccepted++;
					}
					if (bBranch)
						LogBranchOnce(pGeo);
					rStats.uiGeometry++;
					rStats.uiAlphaTested += eKind != kKind_Leaf && pAlphaTexture != nullptr;
					rStats.uiLand        += bLand;
					rStats.uiSkinned     += eKind == kKind_Skinned;
					rStats.uiBranches    += bBranch;
					rStats.uiLeaves      += eKind == kKind_Leaf;
					if (ucFlags) {
						rStats.uiPlayerSkinned += eKind == kKind_Skinned;
						rStats.uiPlayerRigid   += eKind != kKind_Skinned;
					}
					rStats.uiPlayerBlend += bBlendAsTest;
					NiGeometryData* pGeoData = eKind == kKind_Skinned ? nullptr : pGeo->GetModelData();
					const void*     pBuffer  = pGeoData ? pGeoData->m_pkBuffData : nullptr;
					if (pProbe) {
						if (eSource == kSrc_Static || eSource == kSrc_Land || eSource == kSrc_LodLand ||
						    eSource == kSrc_LodObject)
							AddProbeEntry(pGeo, fMorph, eSource, pAlphaTexture);
						continue;
					}
					if (bTrackMotion && bInRef && eKind != kKind_Leaf)
						CountRefGeometry(pGeo, aeSource, eSource, ucCtl, uiEmit);
					for (uint32_t i = 0; i < kCascadeCount; i++) {
						if (!(uiEmit & (1u << i)))
							continue;
						const Caster kCaster = { pGeo, pAlphaTexture, pLeafBase, eKind, fMorph, pBuffer, eSource, ucFlags };
						if (bStaticSrc && (uiLayerMask & (1u << i))) {
							// Cache: a estática vai para a camada redesenhada, ou fica de fora (camada congelada).
							if (!(uiLayerDrawMask & (1u << i)))
								continue;
							(*pLayerOut)[i].push_back(kCaster);
						}
						else {
							rOut[i].push_back(kCaster);
						}
						rStats.uiPerCascade[i]++;
						rStats.uiPerSource[i][eSource]++;
					}
				}
				continue;
			}

			NiNode* pNode = pObject->IsNode();
			if (!pNode)
				continue;
			rStats.uiNodes++;
			rStats.kLand.uiNodes += bLand;
			if (pLodStats)
				pLodStats->uiNodes++;

			if (pNode->IsKindOf(reinterpret_cast<const NiRTTI*>(World::NiSwitchNodeView::kRTTI))) {
				int32_t iIndex = static_cast<World::NiSwitchNodeView*>(pNode)->iIndex;
				if (iIndex >= 0 && iIndex < pNode->m_kChildren.m_usSize) {
					NiAVObject* pChild = pNode->m_kChildren.m_pBase[iIndex];
					if (pChild && !SkipLoaded(pChild))
						if (uint32_t uiMask = ChildMask(pChild, kEntry.uiMask))
							kStack.push_back({ pChild, uiMask, ucCtl });
				}
				continue;
			}

			for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++) {
				NiAVObject* pChild = pNode->m_kChildren.m_pBase[i];
				if (!pChild)
					continue;
				if (pChild->IsFadeNode() && static_cast<World::BSFadeNodeView*>(pChild)->fFadeAlpha < 0.25f) {  // VS CasterFadeMin
					// Fade node restaurado do jogador (a arma de 3ª pessoa, 0.3.4): a engine só sobe o alpha quando o
					// desenha, e colapsado ela nunca o desenha. O fade do ator já foi testado na raiz (WalkActor).
					if (bPlayerBody && PlayerBody::Find(pChild)) {
						LogRestoredFade(pChild);
					}
					else {
						rStats.kLand.uiPrunedFade += bLand;
						if (pLodStats)
							pLodStats->uiPrunedFade++;
						continue;
					}
				}
				if (SkipLoaded(pChild))
					continue;
				if (uint32_t uiMask = ChildMask(pChild, kEntry.uiMask))
					kStack.push_back({ pChild, uiMask, ucCtl });
			}
		}
	}
};

// Ordem de desenho dentro de cada pass (D42): tipo, textura do alpha test e buffer, para o driver ver menos
// trocas de textura e de buffer seguidas. O cache de binds da 0.1.6 saiu na 0.1.7 (0–1 % pulados).
void SortForDraw(CasterLists& arCasters) {
	for (std::vector<Caster>& rList : arCasters) {
		std::sort(rList.begin(), rList.end(), [](const Caster& a, const Caster& b) {
			if (a.eKind != b.eKind)
				return a.eKind < b.eKind;
			if (a.pAlphaTexture != b.pAlphaTexture)
				return std::less<const void*>()(a.pAlphaTexture, b.pAlphaTexture);
			return std::less<const void*>()(a.pBuffer, b.pBuffer);
		});
	}
}

// Células e LOD (o que não é ator), na travessia principal e na sonda.
void WalkWorld(Walker& arWalker, World::TES* apTes, World::TESObjectCELL* apPlayerCell) {
	World::GridCellArray* pGrid = apTes->pGridCells;
	if (apPlayerCell && !apPlayerCell->pWorldSpace) {
		// Sem worldspace (exterior isolado): só a célula do jogador.
		if (!apPlayerCell->IsInterior())
			arWalker.WalkCell(apPlayerCell);
		return;
	}
	// LOD só com a célula do jogador num worldspace: no exterior isolado, e na troca de worldspace ou no load
	// (célula nula), a raiz estática do LOD pode ser velha.
	if (apPlayerCell) {
		arWalker.WalkLodLand();
		arWalker.WalkLodObjects();
	}
	if (!pGrid || !pGrid->ppCells)
		return;
	const uint32_t uiCount = uint32_t(pGrid->ucSize) * pGrid->ucSize;
	for (uint32_t i = 0; i < uiCount; i++) {
		World::TESObjectCELL* pCell = pGrid->GetCell(i);
		if (pCell && !pCell->IsInterior())
			arWalker.WalkCell(pCell);
	}
}

uint64_t Mix(uint64_t x) {  // splitmix64
	x += 0x9E3779B97F4A7C15ull;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
	return x ^ (x >> 31);
}

} // namespace

void Collect(const ShadowFrame& arFrame, const Options& arOptions, CasterLists& arCasters, CasterLists& arLayerCasters,
             Stats& arStats) {
	for (std::vector<Caster>& rList : arCasters)
		rList.clear();
	for (std::vector<Caster>& rList : arLayerCasters)
		rList.clear();
	arStats = {};

	PruneRefMotion(arFrame.uiFrame);
	PruneLayerRefs(arFrame.uiFrame, arOptions.uiLayerMask != 0);
	World::TES* pTes = World::TES::Get();
	if (!pTes)
		return;

	Walker kWalker(arFrame, arOptions, arCasters, &arLayerCasters, arStats);
	// Ordena as listas em qualquer saída abaixo (D42).
	struct SortOnExit {
		CasterLists& r;
		CasterLists& rLayer;
		Stats&       rStats;
		~SortOnExit() {
			SortForDraw(r);
			SortForDraw(rLayer);
			rStats.uiLayerRefs = uint32_t(g_kLayerRefs.size());
		}
	} kSort{ arCasters, arLayerCasters, arStats };
	World::PlayerCharacter* pPlayer = World::PlayerCharacter::Get();
	World::TESObjectCELL* pPlayerCell = pPlayer ? pPlayer->pParentCell : nullptr;

	// Atores: ProcessLists (os persistentes não estão nas listas das células) e o jogador à parte.
	if (arOptions.uiTypeMask[Settings::kObj_Npc] & kAllCascades) {
		static NiNode* apNodes[512];
		const uint32_t uiNodes = CollectActorNodes(apNodes, _countof(apNodes), pPlayer);
		for (uint32_t i = 0; i < uiNodes; i++)
			kWalker.WalkActor(apNodes[i], Settings::kObj_Npc);
	}
	// Dump do jogador: antes do WalkActor, que sai cedo com a raiz culled, e fora da máscara do tipo.
	// 2 = pose de 1ª pessoa (passo 3a), depois do Update; outro valor ≠ 0 = árvore (v0.4 passo 1), aqui.
	const uint32_t uiDumpPlayer = pPlayer ? Settings::DumpPlayer() : 0u;
	if (uiDumpPlayer)
		Settings::ClearDumpPlayer();
	if (uiDumpPlayer && uiDumpPlayer != 2)
		DumpPlayer(pPlayer);
	// Esqueleto de sombra do jogador em 1ª pessoa (v0.4 passo 2): tabela do mundo restaurado, antes do WalkActor.
	if ((arOptions.uiTypeMask[Settings::kObj_Player] & kAllCascades) && pPlayer)
		PlayerBody::Update(pPlayer, Settings::FirstPersonBody(), Settings::FirstPersonPose());
	else
		PlayerBody::Clear();
	if (uiDumpPlayer == 2)
		PlayerBody::DumpPose(pPlayer, arFrame.kCamPos);
	else
		PlayerBody::ProbeCollect(pPlayer, arFrame.kCamPos);
	const PlayerBody::Stats& kBody = PlayerBody::GetStats();
	for (uint32_t i = 0; i < 3; i++)
		arStats.uiPlayerRoots[i] = kBody.uiRoots[i];
	arStats.uiPlayerUnknownRoots = kBody.uiUnknownRoots;
	arStats.uiPlayerNodes        = kBody.uiNodes;
	arStats.uiPlayerIKSides      = kBody.uiIKSides;
	arStats.uiPlayerIKFallback   = kBody.uiIKFallbackSides;
	for (uint32_t i = 0; i < 3; i++)
		arStats.fPlayerArmWidth[i] = kBody.fArmWidth[i];
	arStats.fPlayerReach   = std::max(kBody.fReach[0], kBody.fReach[1]);
	arStats.fPlayerHandGap = std::max(kBody.fHandGap[0], kBody.fHandGap[1]);
	if ((arOptions.uiTypeMask[Settings::kObj_Player] & kAllCascades) && pPlayer) {
		NiNode* pNode = pPlayer->GetNode();
		const uint32_t uiSkinned = kWalker.WalkActor(pNode, Settings::kObj_Player);
		static bool bLogged = false;
		if (!bLogged && pNode) {
			bLogged = true;
			// Campos de 1ª/3ª pessoa (v0.4): esperado 1/1 em 3ª pessoa e 0/0 em 1ª (validação em runtime, D9).
			_MESSAGE("Jogador: nó %p, raiz culled %s, %u geometrias skinned aceitas; isActuallyThirdPerson %u,"
			         " isThirdPerson %u, nó de 1ª pessoa %p.", pNode,
			         (pNode->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? "sim" : "não", uiSkinned,
			         uint32_t(pPlayer->ucIsActuallyThirdPerson), uint32_t(pPlayer->ucIsThirdPerson),
			         pPlayer->pFirstPersonNode);
		}
	}
	WalkWorld(kWalker, pTes, pPlayerCell);
	kWalker.SweepGoneRefs();
}

uint64_t HashStatic(const ShadowFrame& arFrame, uint32_t auiCascade, const Options& arOptions,
                    std::vector<StaticEntry>& arEntries) {
	arEntries.clear();
	World::TES* pTes = World::TES::Get();
	if (!pTes || auiCascade >= kCascadeCount)
		return 0;
	Options kOptions       = arOptions;
	kOptions.uiCascadeMask = 1u << auiCascade;
	kOptions.uiTypeMask[Settings::kObj_Npc]    = 0;
	kOptions.uiTypeMask[Settings::kObj_Player] = 0;
	static CasterLists kUnused;  // a sonda não emite casters
	static Stats       kStats;   // contadores da sonda: descartados
	kStats = {};
	kOptions.uiLayerMask     = 0;
	kOptions.uiLayerDrawMask = 0;
	kOptions.bCulling        = false;
	Walker kWalker(arFrame, kOptions, kUnused, nullptr, kStats, &arEntries);
	World::PlayerCharacter* pPlayer = World::PlayerCharacter::Get();
	WalkWorld(kWalker, pTes, pPlayer ? pPlayer->pParentCell : nullptr);

	uint64_t ullHash = 0;
	for (const StaticEntry& e : arEntries) {
		uint64_t h = Mix(uint64_t(uintptr_t(e.pGeometry)));
		h = Mix(h ^ (uint64_t(uint32_t(e.iPos[0])) | (uint64_t(uint32_t(e.iPos[1])) << 32)));
		h = Mix(h ^ (uint64_t(uint32_t(e.iPos[2])) | (uint64_t(uint16_t(e.sDir[0])) << 32) |
		             (uint64_t(uint16_t(e.sDir[1])) << 48)));
		h = Mix(h ^ (uint64_t(uint16_t(e.sDir[2])) | (uint64_t(e.ucMorph) << 16)));
		h = Mix(h ^ uint64_t(uintptr_t(e.pAlpha)));
		ullHash += h;
	}
	return ullHash;
}

uint64_t GridSignature() {
	World::TES* pTes = World::TES::Get();
	World::GridCellArray* pGrid = pTes ? pTes->pGridCells : nullptr;
	if (!pGrid)
		return 0;
	uint64_t h = 1469598103934665603ull;
	auto Add = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
	Add(uint32_t(pGrid->iWorldX));
	Add(uint32_t(pGrid->iWorldY));
	Add(pGrid->ucSize);
	if (pGrid->ppCells) {
		const uint32_t uiCount = uint32_t(pGrid->ucSize) * pGrid->ucSize;
		for (uint32_t i = 0; i < uiCount; i++) {
			World::TESObjectCELL* pCell = pGrid->GetCell(i);
			Add(uintptr_t(pCell));
			// Nó do terreno (v0.2, passo 5): o 3D da célula chega depois do ponteiro dela.
			NiNode* pRoot = pCell ? pCell->GetNode() : nullptr;
			Add(pRoot && pRoot->m_kChildren.m_usSize > TESObjectCELL::kNode_Land
			        ? uintptr_t(pRoot->m_kChildren.m_pBase[TESObjectCELL::kNode_Land]) : 0);
		}
	}
	Add(uintptr_t(World::LodLandRoot()));
	Add(uintptr_t(World::LodObjectRoot()));
	return h;
}

const char* GeometryName(const StaticEntry& arEntry) {
	const char* pName = static_cast<const NiGeometry*>(arEntry.pGeometry)->GetName();
	return pName && *pName ? pName : "-";
}

int32_t ControllerLayout() {
	return g_iCtlLayout;
}

const char* ControllerClassName(uint8_t aucClass) {
	static const char* const kNames[kCtl_Count] = { "nenhum", "não move", "visibilidade", "desconhecido", "move" };
	return aucClass < kCtl_Count ? kNames[aucClass] : "?";
}

} // namespace CasterWalk
