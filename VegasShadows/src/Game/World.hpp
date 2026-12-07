#pragma once
// Classes do mundo que faltam nos headers do DR/VPAO. Só os campos usados, com offsets conferidos
// por ASSERT_OFFSET. Layout portado do Vegas Shaders (NewVegas/nvse/Game.h, GameNi.h) e do xNVSE.
// Os objetos são do jogo: nunca construir nem copiar; só ler por ponteiro.

#include "Gamebryo/NiColor.hpp"
#include "Gamebryo/NiDirectionalLight.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"
#include "Gamebryo/NiNode.hpp"

#include <cstddef>

class BSFogProperty;
class NiTexture;

namespace World {

// Lista ligada do jogo (BSSimpleList / tList): a primeira entrada fica dentro do objeto.
template <class T>
struct TList {
	struct Entry {
		T*     pItem;
		Entry* pNext;
	};
	Entry kHead;
};

struct TESForm {
	enum : uint32_t { kFlag_NotCastShadows = 0x200, kFlag_Disabled = 0x800 };
	// VS NewVegas/nvse/Game.h:184-192 (fonte única; os tipos de item não têm valor confirmado nos fontes).
	enum : uint8_t {
		kType_Activator       = 0x15,
		kType_TalkActivator   = 0x16,
		kType_Terminal        = 0x17,
		kType_Container       = 0x1B,
		kType_Door            = 0x1C,
		kType_Light           = 0x1E,
		kType_Static          = 0x20,
		kType_StaticCollection = 0x21,
		kType_MoveableStatic  = 0x22,
		kType_PlaceableWater  = 0x23,
		kType_Grass           = 0x24,
		kType_Tree            = 0x25,
		kType_Flora           = 0x26,
		kType_Furniture       = 0x27,
		kType_IdleMarker      = 0x30,
		kType_NPC             = 0x2A,
		kType_Creature        = 0x2B,
		kType_LeveledCreature = 0x2C,
		kType_Land            = 0x42,
	};

	void*    pVTable;
	uint8_t  ucFormType;
	uint8_t  pad05[3];
	uint32_t uiFlags;
	uint32_t uiFormID;  // VS LayoutCheck.h:647-649
};
ASSERT_OFFSET(TESForm, ucFormType, 0x04);
ASSERT_OFFSET(TESForm, uiFlags, 0x08);
ASSERT_OFFSET(TESForm, uiFormID, 0x0C);

struct TESObjectCELL;

struct RefRenderData {
	uint8_t pad00[0x14];
	NiNode* pRoot;
};
ASSERT_OFFSET(RefRenderData, pRoot, 0x14);

struct TESObjectREFR : TESForm {
	uint8_t        pad10[0x20 - 0x10];
	TESForm*       pBaseForm;
	uint8_t        pad24[0x40 - 0x24];
	TESObjectCELL* pParentCell;
	uint8_t        pad44[0x64 - 0x44];
	RefRenderData* pRenderData;

	NiNode* GetNode() const { return pRenderData ? pRenderData->pRoot : nullptr; }
};
ASSERT_OFFSET(TESObjectREFR, pBaseForm, 0x20);
ASSERT_OFFSET(TESObjectREFR, pParentCell, 0x40);
ASSERT_OFFSET(TESObjectREFR, pRenderData, 0x64);

struct CellRenderData {
	NiNode* pRoot;
};

struct TESObjectCELL : TESForm {
	enum : uint8_t { kFlag0_Interior = 0x1 };
	enum : uint32_t { kNode_Land = 2 };  // filho do nó raiz da célula

	uint8_t              pad10[0x24 - 0x10];
	uint8_t              ucFlags0;
	uint8_t              pad25[0xAC - 0x25];
	TList<TESObjectREFR> kObjects;
	uint8_t              padB4[0xC0 - 0xB4];
	void*                pWorldSpace;
	CellRenderData*      pRenderData;

	bool    IsInterior() const { return (ucFlags0 & kFlag0_Interior) != 0; }
	NiNode* GetNode() const { return pRenderData ? pRenderData->pRoot : nullptr; }
};
ASSERT_OFFSET(TESObjectCELL, ucFlags0, 0x24);
ASSERT_OFFSET(TESObjectCELL, kObjects, 0xAC);
ASSERT_OFFSET(TESObjectCELL, pWorldSpace, 0xC0);
ASSERT_OFFSET(TESObjectCELL, pRenderData, 0xC4);

struct GridCellArray {
	void*           pVTable;
	int32_t         iWorldX;
	int32_t         iWorldY;
	uint8_t         ucSize;  // lado da grade (uGridsToLoad)
	uint8_t         pad0D[3];
	TESObjectCELL** ppCells;

	TESObjectCELL* GetCell(uint32_t i) const { return ppCells ? ppCells[i] : nullptr; }
};
ASSERT_OFFSET(GridCellArray, ucSize, 0x0C);
ASSERT_OFFSET(GridCellArray, ppCells, 0x10);

// Disco do sol / da lua: SkyObject::RootNode.
struct SkyObject {
	void*   pVTable;
	NiNode* pRootNode;
};
ASSERT_OFFSET(SkyObject, pRootNode, 0x04);

// Lua (VS Game.h:647-652, LayoutCheck.h:195-199). Disco = MoonMesh, ou ShadowMesh na falta dele.
struct Moon : SkyObject {
	NiNode*     pMoonNode;    // APP_CULLED = lua escondida
	NiNode*     pShadowNode;
	NiAVObject* pMoonMesh;
	NiAVObject* pShadowMesh;
};
ASSERT_OFFSET(Moon, pMoonNode, 0x08);
ASSERT_OFFSET(Moon, pMoonMesh, 0x10);
ASSERT_OFFSET(Moon, pShadowMesh, 0x14);

struct Sky {
	void*      pVTable;
	NiNode*    pSkyRoot;      // centro do domo do céu
	uint8_t    pad08[0x28 - 0x08];
	SkyObject* pSun;
	void*      pClouds;
	Moon*      pMasserMoon;
	uint8_t    pad34[0x3C - 0x34];
	NiColor    kSkyUpper;
	uint8_t    pad48[0x60 - 0x48];
	NiColor    kSunAmbient;
	NiColor    kSunDirectional;

	static Sky* Get() { return *reinterpret_cast<Sky**>(0x11DEA20); }

	// Horário em horas do jogo (thiscall, retornam float).
	float GetSunriseBegin() { return ThisCall<float>(0x595EA0, this); }
	float GetSunriseEnd() { return ThisCall<float>(0x595F50, this); }
	float GetSunsetBegin() { return ThisCall<float>(0x595FC0, this); }
	float GetSunsetEnd() { return ThisCall<float>(0x596030, this); }
};
ASSERT_OFFSET(Sky, pSkyRoot, 0x04);
ASSERT_OFFSET(Sky, pSun, 0x28);
ASSERT_OFFSET(Sky, pMasserMoon, 0x30);
ASSERT_OFFSET(Sky, kSkyUpper, 0x3C);
ASSERT_OFFSET(Sky, kSunAmbient, 0x60);
ASSERT_OFFSET(Sky, kSunDirectional, 0x6C);

struct TES {
	void*               pVTable;
	uint8_t             pad04[0x08 - 0x04];
	GridCellArray*      pGridCells;
	uint8_t             pad0C[0x1C - 0x0C];
	NiDirectionalLight* pDirectionalLight;
	uint8_t             pad20[0x68 - 0x20];
	Sky*                pSky;

	// Endereço estático do xNVSE (o VS captura pelo construtor). Validado em SunLight::Update.
	static TES* Get() { return *reinterpret_cast<TES**>(0x11DEA10); }
};
ASSERT_OFFSET(TES, pGridCells, 0x08);
ASSERT_OFFSET(TES, pDirectionalLight, 0x1C);
ASSERT_OFFSET(TES, pSky, 0x68);

// Campos de 1ª/3ª pessoa (v0.4): VS NewVegas/nvse/Game.h:570-590, static_assert em LayoutCheck.h:538-543.
// isActuallyThirdPerson = o que está desenhado; isThirdPerson = o "quer 3ª pessoa" (GetWant3rdPerson 0x5737E0);
// pFirstPersonNode = nó do viewmodel (braços e arma). Validados em runtime pelo log do jogador (CasterWalk).
struct PlayerCharacter : TESObjectREFR {
	uint8_t pad68[0x64B - 0x68];
	uint8_t ucIsActuallyThirdPerson;
	uint8_t ucIsThirdPerson;
	uint8_t pad64D[0x694 - 0x64D];
	NiNode* pFirstPersonNode;

	static PlayerCharacter* Get() { return *reinterpret_cast<PlayerCharacter**>(0x11DEA3C); }
};
ASSERT_OFFSET(PlayerCharacter, ucIsActuallyThirdPerson, 0x64B);
ASSERT_OFFSET(PlayerCharacter, ucIsThirdPerson, 0x64C);
ASSERT_OFFSET(PlayerCharacter, pFirstPersonNode, 0x694);

// Listas de processamento dos atores (objeto estático em 0x11E0E80; VS ShadowCharacterAndRefl.cpp:38-58).
// Nível n: ppActors[uiBegin[n] .. uiEnd[n]); 0 = high, 1 = middle-high, 2 = middle-low, 3 = low.
// Atores persistentes não estão nas listas das células: os casters de atores vêm daqui.
struct ProcessLists {
	uint8_t         pad00[0x08];
	TESObjectREFR** ppActors;
	uint8_t         pad0C[0x14 - 0x0C];
	uint32_t        uiBegin[4];
	uint32_t        uiEnd[4];

	static ProcessLists* Get() { return reinterpret_cast<ProcessLists*>(0x11E0E80); }
};
ASSERT_OFFSET(ProcessLists, ppActors, 0x08);
ASSERT_OFFSET(ProcessLists, uiBegin, 0x14);
ASSERT_OFFSET(ProcessLists, uiEnd, 0x24);

// BSDismemberSkinInstance: NiSkinInstance (0x34) + partições de desmembramento (VS GameNi.h:618-633).
struct DismemberPartition {
	uint8_t  ucEnabled;
	uint8_t  ucStartCap;
	uint16_t usBodyPart;
};
struct BSDismemberSkinInstanceView {
	uint8_t             pad00[0x34];
	int32_t             iPartitions;
	DismemberPartition* pPartitions;
	uint8_t             ucIsRenderable;  // OR de todos os ucEnabled

	static constexpr uint32_t kRTTI = 0x11F49D8;
};
ASSERT_OFFSET(BSDismemberSkinInstanceView, iPartitions, 0x34);
ASSERT_OFFSET(BSDismemberSkinInstanceView, pPartitions, 0x38);
ASSERT_OFFSET(BSDismemberSkinInstanceView, ucIsRenderable, 0x3C);

struct TESGlobal {
	uint8_t pad00[0x24];
	float   fData;
};
ASSERT_OFFSET(TESGlobal, fData, 0x24);

struct TimeGlobals {
	TESGlobal* pGameYear;
	TESGlobal* pGameMonth;
	TESGlobal* pGameDay;
	TESGlobal* pGameHour;

	static TimeGlobals* Get() { return reinterpret_cast<TimeGlobals*>(0x11DE7B8); }
};
ASSERT_OFFSET(TimeGlobals, pGameHour, 0x0C);

// BSFadeNode: só o alpha do fade (sem RTTI no jogo; testar com IsFadeNode, vslot 4).
struct BSFadeNodeView : NiNode {
	uint8_t padAC[0xB8 - 0xAC];
	float   fFadeAlpha;
};
ASSERT_OFFSET(BSFadeNodeView, fFadeAlpha, 0xB8);

// NiTimeController (cabeça da lista em NiObjectNET::m_spControllers, 0x0C). pTarget e pNext são do layout do
// Gamebryo 2.x de memória, SEM FONTE (nenhum header de referência tem a classe): só se segue a cadeia depois de
// validar em runtime que pTarget aponta para o dono (CasterWalk, v0.2 passo 4).
struct NiTimeControllerView : NiObject {
	uint8_t      pad08[0x2C - 0x08];
	NiObjectNET* pTarget;
	NiObject*    pNext;
};
ASSERT_OFFSET(NiTimeControllerView, pTarget, 0x2C);
ASSERT_OFFSET(NiTimeControllerView, pNext, 0x30);

struct NiSwitchNodeView : NiNode {
	uint16_t usFlags;
	uint8_t  padAE[2];
	int32_t  iIndex;

	static constexpr uint32_t kRTTI = 0x11F5EB4;
};
ASSERT_OFFSET(NiSwitchNodeView, iIndex, 0xB0);

// SpeedTree (VS GameNi.h:1109-1120, Game.h:1105-1114, LayoutCheck.h:89-91,629-634; uma fonte só:
// as leituras passam por validação em runtime). Folha: geometria com m_eShaderType = PROP_SpeedTreeLeaf,
// neta do BSTreeNode (BSTreeNode -> nó das folhas, 2º filho -> geometria).
struct BSTreeModelView {
	uint8_t     pad00[0x30];
	NiTexture*  pLeavesTexture;  // NiSourceTexture
};
ASSERT_OFFSET(BSTreeModelView, pLeavesTexture, 0x30);

struct BSTreeNodeView : NiNode {
	uint8_t          padAC[0xE4 - 0xAC];
	BSTreeModelView* pTreeModel;
};
ASSERT_OFFSET(BSTreeNodeView, pTreeModel, 0xE4);

struct SpeedTreeLeafData {
	uint32_t     unk00;
	uint32_t     unk04;
	const float* pLeafBase;  // float4[48]: cantos dos cartões
};
ASSERT_OFFSET(SpeedTreeLeafData, pLeafBase, 0x08);

struct SpeedTreeLeafShaderPropertyView {
	uint8_t            pad00[0x88];
	SpeedTreeLeafData* pLeafData;
};
ASSERT_OFFSET(SpeedTreeLeafShaderPropertyView, pLeafData, 0x88);

constexpr uint32_t kLeafBaseCount = 48;

// Constantes do vento das árvores, atualizadas pelo jogo (VS Game.h:1045-1047). Só leitura.
inline const float* SpeedTreeRockParams() { return reinterpret_cast<const float*>(0x01200658); }    // 1 float4
inline const float* SpeedTreeRustleParams() { return reinterpret_cast<const float*>(0x01200668); }  // 1 float4
inline const float* SpeedTreeWindMatrices() { return reinterpret_cast<const float*>(0x01200688); }  // 16 float4

// LOD de terreno (VS Game.h:1136-1140, GameNi.h BSShaderManager; uma fonte só: a raiz é validada em
// runtime com IsGameObject + IsNode). Só leitura.
inline NiNode* LodLandRoot() { return *reinterpret_cast<NiNode**>(0x011D86A8); }  // BGSTerrainManager
inline NiNode* LodObjectRoot() { return *reinterpret_cast<NiNode**>(0x011D8690); }  // BGSTerrainManager (VS Game.h:1139)
inline float LodLandDrop() { return *reinterpret_cast<const float*>(0x011AD808); }  // BSShaderManager::fLODLandDrop
// BSShaderManager::kLoadedRange (NiPoint4): centro xy da área carregada, no mundo, e meia-extensão zw.
inline const float* LoadedRange() { return reinterpret_cast<const float*>(0x011F95F4); }

// Vtables da engine ficam no .rdata do jogo: ponteiro fora disso = objeto podre.
inline bool IsGameObject(const void* apObject) {
	if (!apObject)
		return false;
	const uintptr_t uiVTable = *reinterpret_cast<const uintptr_t*>(apObject);
	return uiVTable >= 0x00FDF000u && uiVTable < 0x01183000u;
}

// Névoa atual: ShadowSceneNode[BSShaderManager::GetFogIndex()]->spFog (+0x134). Acesso direto,
// sem os headers do ShadowSceneNode (que puxam BSSimpleArray/qsort do CRT).
inline BSFogProperty* GetFogProperty() {
	const uint8_t ucIndex = *reinterpret_cast<uint8_t*>(0x11F91C4);
	uint8_t* pSSN = reinterpret_cast<uint8_t**>(0x11F91C8)[ucIndex];
	return pSSN ? *reinterpret_cast<BSFogProperty**>(pSSN + 0x134) : nullptr;
}

// Campos do renderer sem offset conferido no header do VPAO.
static_assert(offsetof(NiDX9Renderer, m_fZClear) == 0x5E4, "NiDX9Renderer::m_fZClear");
static_assert(offsetof(NiDX9Renderer, m_pkRenderState) == 0x8B8, "NiDX9Renderer::m_pkRenderState");

} // namespace World
