#pragma once
// Travessia das células carregadas para as 4 cascatas, numa passada só: cada objeto carrega a máscara
// das cascatas cuja caixa o contém e em que ele não é pequeno demais. Porte de VS core/ShadowSunCascades.cpp:85-274.
// Geometria estática opaca e com alpha test, o terreno das células e os atores (NPCs e criaturas das
// ProcessLists, mais o jogador), com a geometria skinned, as árvores SpeedTree (troncos e folhas) e o LOD
// de terreno (raiz do BGSTerrainManager) e de objetos. Cada caster leva a origem (estático, dinâmico,
// terreno, ator, folha, LOD), para medir quanto uma camada estática cacheada cobriria (v0.2, passo 1).

#include "ShadowFrame.hpp"

#include <vector>

class NiGeometry;
struct IDirect3DBaseTexture9;

namespace CasterWalk {

enum Reject : uint32_t {
	kReject_NoBuffer = 0,   // sem shader, sem dados ou buffer ainda não empacotado
	kReject_Skinned,
	kReject_Alpha,          // alpha blend sem alpha test (vidro, poeira)
	kReject_ShaderType,     // SpeedTree, água, partículas, LOD...
	kReject_ShaderFlags,    // refração, decal, 1ª pessoa
	kReject_Exploded,       // escala ou bound absurdos
	kReject_TreeData,       // folha SpeedTree sem leafBase, BSTreeNode ou textura válidos
	kReject_Count
};

// Caminho do terreno das células: onde ele se perde, por frame (linha [terreno]).
struct LandStats {
	uint32_t uiCells;          // células em que WalkLand rodou com cascatas de terreno ligadas
	uint32_t uiNoRoot;         // célula sem nó raiz
	uint32_t uiFewChildren;    // raiz com filhos <= kNode_Land
	uint32_t uiNoLandNode;     // filho kNode_Land nulo ou que não é NiNode
	uint32_t uiCulled;         // nó do terreno com APP_CULLED
	uint32_t uiOutside;        // 0.0.14: nó fora das caixas (bound (0,0,0)/1); desde a 0.0.15 não é mais testado
	uint32_t uiWalked;         // nó do terreno percorrido
	uint32_t uiNodes;          // nós dentro do terreno
	uint32_t uiGeometry;       // geometrias vistas dentro do terreno (aceitas ou não)
	uint32_t uiPrunedCulled;   // filhos podados por APP_CULLED
	uint32_t uiPrunedOutside;  // filhos podados pelas caixas
	uint32_t uiPrunedFade;     // filhos podados pelo fade < 0.25
	uint32_t uiRejected[kReject_Count];
};

// Caminho do LOD de terreno, por frame (linha [lod]).
struct LodStats {
	uint32_t uiNoRoot;         // raiz nula
	uint32_t uiBadRoot;        // raiz que não é objeto da engine ou não é nó
	uint32_t uiRootCulled;     // raiz com APP_CULLED (LOD desligado, p. ex. por outro plugin)
	uint32_t uiWalked;         // raiz percorrida
	uint32_t uiNodes;          // nós dentro do LOD
	uint32_t uiGeometry;       // geometrias vistas (aceitas ou não)
	uint32_t uiAccepted;       // geometrias aceitas
	uint32_t uiDegenerate;     // filhos com bound degenerado ((0,0,0)/≤1), passados sem teste de caixa
	uint32_t uiPrunedCulled;   // filhos podados por APP_CULLED
	uint32_t uiPrunedOutside;  // filhos podados pelas caixas
	uint32_t uiPrunedFade;     // filhos podados pelo fade < 0.25
	uint32_t uiPrunedLoaded;   // só objetos: filhos dentro das células carregadas (VS LodSkipLoaded)
	uint32_t uiRejected[kReject_Count];
};
constexpr uint32_t kLodPathCount = 12;  // campos de LodStats antes de uiRejected

// De onde vem cada caster (v0.2, passo 1): mede quanto do atlas uma camada estática cacheada cobriria.
enum CasterSource : uint8_t {
	kSrc_Static = 0,  // ref de célula de tipo parado, sem controlador nem movimento recente
	kSrc_Dynamic,     // ref de célula que se move: porta, MSTT, item, controlador ou transform mudou
	kSrc_Land,        // terreno das células
	kSrc_Actor,       // atores (skinned e o resto do nó, p. ex. a arma na mão)
	kSrc_Leaf,        // folhas SpeedTree (o vento as move no shader)
	kSrc_LodLand,     // LOD de terreno
	kSrc_LodObject,   // LOD de objetos
	kSrc_Count
};

// Por que uma ref de célula conta como dinâmica (contados à parte: uma ref pode ter vários).
enum DynamicReason : uint32_t {
	kDyn_Door = 0,     // DOOR
	kDyn_Moveable,     // MSTT (Moveable Static: animado)
	kDyn_OtherType,    // tipo fora da lista de parados do VS (itens, projéteis...)
	kDyn_Controller,   // algum nó ou geometria com NiTimeController (só ele fica dinâmico, com os filhos)
	kDyn_Moved,        // transform da raiz mudou nos últimos kMovedFrames frames (Havok, porta, script)
	kDyn_Count
};

struct Stats {
	uint32_t uiCells;
	uint32_t uiRefs;
	uint32_t uiRefsCulled;   // fora da caixa
	uint32_t uiNodes;
	uint32_t uiSmall;        // abaixo do raio mínimo
	uint32_t uiGeometry;     // aceitas (uma vez, mesmo que entrem em várias cascatas)
	uint32_t uiAlphaTested;  // das aceitas, com alpha test (desenhadas com discard)
	uint32_t uiLand;         // das aceitas, terreno
	uint32_t uiSkinned;      // das aceitas, skinned (atores)
	uint32_t uiActors;       // atores percorridos (raiz dentro de alguma caixa)
	uint32_t uiBranches;     // das aceitas, troncos e galhos SpeedTree (desenhados como estáticos)
	uint32_t uiLeaves;       // das aceitas, folhas SpeedTree
	uint32_t uiPerCascade[kCascadeCount];
	uint32_t uiPerSource[kCascadeCount][kSrc_Count];  // geometrias por cascata e origem
	uint32_t uiDynamicRefs[kDyn_Count];               // refs de célula percorridas, por motivo de dinâmica
	uint32_t uiRefTypes[256];                         // refs de célula percorridas, por tipo do form base
	uint32_t uiActorSmall[2][kCascadeCount];          // peças de ator podadas por tamanho, por cascata: [0] rígidas, [1] skinned
	uint32_t uiRejected[kReject_Count];
	LandStats kLand;
	LodStats  kLod;
	LodStats  kLodObj;
};

enum CasterKind : uint8_t {
	kKind_Static  = 0,  // estática (inclui troncos e galhos SpeedTree e o terreno)
	kKind_Skinned = 1,  // desenhada por partição, com os ossos calculados na CPU (D22)
	kKind_Leaf    = 2,  // folhas SpeedTree: cartões montados no VS a partir de pLeafBase, com discard
	kKind_LodLand = 3,  // LOD de terreno: morph e land drop no VS (fMorph)
};

// pAlphaTexture: difusa para o alpha test (folhas: textura das folhas do BSTreeModel); nullptr = opaco.
// pLeafBase: só nas folhas, float4[48] da SpeedTreeLeafShaderProperty.
// fMorph: só no LOD de terreno, fMorphDistance da BSShaderPPLightingProperty.
// pBuffer: NiGeometryBufferData da geometria (chave de ordenação, D42); nulo no skinned (partições).
// eSource: origem (estatística e pass de LOD do CasterDraw).
struct Caster {
	NiGeometry*            pGeometry;
	IDirect3DBaseTexture9* pAlphaTexture;
	const float*           pLeafBase;
	CasterKind             eKind;
	float                  fMorph;
	const void*            pBuffer;
	CasterSource           eSource;
};

enum ActorBits : uint32_t {
	kActors_Npcs   = 1,  // NPCs e criaturas das ProcessLists (high e middle-high)
	kActors_Player = 2,  // o jogador (em 1ª pessoa só com o corpo visível, p. ex. Enhanced Camera)
};

enum TreeBits : uint32_t {
	kTrees_Branches = 1,  // troncos e galhos (PROP_SpeedTreeBranch), sem vento
	kTrees_Leaves   = 2,  // folhas (PROP_SpeedTreeLeaf), com vento
};

using CasterLists = std::vector<Caster>[kCascadeCount];

struct Options {
	float    fMinRadiusTexels[3];  // raio mínimo em texels da cascata: [0] cascata 0, [1] cascata 1, [2] cascatas 2 e 3 (D40)
	float    fActorMinRadiusTexels; // peças de ator, cascatas 1 a 3 (D45); na cascata 0 vale fMinRadiusTexels[0]
	uint32_t uiCascadeMask;        // cascatas redesenhadas neste frame (D39); as outras ficam de fora da travessia
	uint32_t uiTerrainCascades;  // em quantas cascatas, contando da última, o terreno entra (0 = nenhuma, 4 = todas)
	uint32_t uiActorBits;        // ActorBits
	uint32_t uiTreeBits;         // TreeBits
	uint32_t uiLodTerrainCascades;  // em quantas cascatas, contando da última, o LOD de terreno entra (0 = nenhuma)
	uint32_t uiLodObjectCascades;   // idem, LOD de objetos (fora das células carregadas)
};

// Preenche arCasters (reaproveitadas entre frames).
void Collect(const ShadowFrame& arFrame, const Options& arOptions, CasterLists& arCasters, Stats& arStats);

} // namespace CasterWalk
