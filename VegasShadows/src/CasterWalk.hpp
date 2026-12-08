#pragma once
// Travessia das células carregadas para as 4 cascatas, numa passada só: cada objeto carrega a máscara
// das cascatas cuja caixa o contém e em que ele não é pequeno demais. Porte de VS core/ShadowSunCascades.cpp:85-274.
// Geometria estática opaca e com alpha test, o terreno das células e os atores (NPCs e criaturas das
// ProcessLists, mais o jogador), com a geometria skinned, as árvores SpeedTree (troncos e folhas) e o LOD
// de terreno (raiz do BGSTerrainManager) e de objetos. Cada caster leva a origem (estático, dinâmico,
// terreno, ator, folha, LOD), para medir quanto uma camada estática cacheada cobriria (v0.2, passo 1).

#include "Settings.hpp"
#include "ShadowFrame.hpp"

#include <cstdint>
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
	kDyn_Controller,   // algum nó ou geometria com NiTimeController, de qualquer classe (critério da 0.1.10)
	kDyn_Moved,        // transform da raiz mudou nos últimos kMovedFrames frames (Havok, porta, script)
	kDyn_Count
};

// Classe de um NiTimeController pelo nome do RTTI (v0.2, passo 4), em ordem de força: a sub-árvore fica com a
// mais forte entre o nó e os ancestrais. Visibilidade, desconhecido e "move" tornam a geometria dinâmica.
enum ControllerClass : uint8_t {
	kCtl_None = 0,    // sem controlador
	kCtl_Static,      // textura, alpha, cor, emitância, refração, luz, extra data, partículas: não move a sombra
	kCtl_Visibility,  // NiVisController: liga e desliga a geometria
	kCtl_Unknown,     // nome fora das listas
	kCtl_Moves,       // transform, keyframe, controller manager, morph, path, look-at...
	kCtl_Count
};
constexpr uint8_t kCtl_FirstDynamic = kCtl_Visibility;

// Por que uma geometria de ref de célula é dinâmica (v0.2, passo 4); contada por cascata.
enum DynamicGeoReason : uint32_t {
	kDynGeo_Type = 0,   // tipo da ref (porta, MSTT, outro)
	kDynGeo_Moved,      // a raiz da ref moveu
	kDynGeo_CtlMoves,   // sob controlador que move
	kDynGeo_CtlVis,     // sob controlador de visibilidade
	kDynGeo_CtlUnknown, // sob controlador desconhecido
	kDynGeo_Count
};

// Eventos numa ref parada que sujam a camada estática das cascatas cuja caixa a contém (v0.2, passo 5; D48).
enum LayerEvent : uint32_t {
	kEvt_New = 0,    // ref nova (3D carregado, ref criada por script)
	kEvt_Moved,      // começou ou parou de se mover (transform da raiz, 60 frames)
	kEvt_Disabled,   // kFlag_Disabled trocou (Enable/Disable)
	kEvt_Culled,     // APP_CULLED da raiz trocou
	kEvt_Gone,       // sumiu da travessia (ref apagada ou 3D descarregado numa célula que continua carregada)
	kEvt_Count
};

// O que o corte pela vista da câmera tirou de uma cascata (v0.5, D64): raízes de ref e de ator, nós de terreno e de LOD,
// e nós dentro das refs.
enum ViewCullKind : uint32_t {
	kCull_StaticRef = 0,  // ref de célula parada (só nas cascatas sem camada)
	kCull_DynamicRef,     // ref de célula dinâmica
	kCull_Actor,          // raiz de ator ou do jogador
	kCull_Land,           // nó do terreno das células
	kCull_LodLand,        // nó do LOD de terreno
	kCull_LodObject,      // nó do LOD de objetos
	kCull_Node,           // nó ou geometria dentro de uma ref
	kCull_Count
};

// Histograma dos controladores por nome do RTTI (ponteiro estático do jogo).
constexpr uint32_t kCtlNameSlots = 24;
struct ControllerName {
	const char* pName;
	uint8_t     ucClass;
	uint32_t    uiCount;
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
	// Jogador em 1ª pessoa (v0.4 passo 2): geometrias aceitas com o mundo restaurado (uma vez cada).
	uint32_t uiPlayerRigid;                           // rígidas sob osso restaurado
	uint32_t uiPlayerBlend;                           // FaceGen do jogador com alpha blend desenhado com alpha test (cabelo; 1ª e 3ª pessoa)
	uint32_t uiPlayerSkinned;                         // skinned do jogador com a paleta restaurada
	uint32_t uiPlayerRoots[3];                        // raízes restauradas: cabeça, braços, arma (PlayerBody)
	uint32_t uiPlayerUnknownRoots;                    // colapsados de nome desconhecido (não restaurados)
	uint32_t uiPlayerNodes;                           // nós e geometrias na tabela do PlayerBody
	uint32_t uiPlayerIKSides;                         // D67: lados com IK nos braços (0–2)
	uint32_t uiPlayerIKFallback;                      // D67: lados com retarget que ficaram com o bloco
	float    fPlayerArmWidth[3];                      // D67: UpperArm L–R do corpo, do bloco e da sombra (0 = sem dado)
	float    fPlayerReach;                            // D67: maior d/(L1+L2) dos dois braços
	float    fPlayerHandGap;                          // D67: maior distância que o braço esticado não alcança
	// v0.2, passo 4 (só com iVSFrameStats; zero na sonda).
	uint32_t uiDynGeo[kCascadeCount][kDynGeo_Count];  // geometrias dinâmicas de refs de célula por motivo
	uint32_t uiStaticOld[kCascadeCount];              // estáticas pelo critério da 0.1.10 (qualquer controlador = dinâmica)
	uint32_t uiCtlPerClass[kCtl_Count];               // controladores lidos nas refs, por classe
	uint32_t uiRefCtl[kCtl_Count];                    // refs com controlador, pela classe mais forte
	uint32_t uiCtlGeo[kCtl_Count];                    // geometrias aceitas sob controlador (refs de tipo parado), pela classe
	uint32_t uiCtlGeoMoved[kCtl_Count];               // dessas, as que moveram nos últimos kMovedFrames frames
	ControllerName kCtlNames[kCtlNameSlots];
	uint32_t uiCtlNames;                              // slots usados
	uint32_t uiCtlNameOverflow;                       // controladores com nome fora dos slots
	uint32_t uiRefDisableToggles;                     // refs que trocaram kFlag_Disabled (Enable/Disable)
	uint32_t uiRefCulledToggles;                      // refs cuja raiz trocou APP_CULLED
	uint32_t uiRefFadeToggles;                        // refs cuja raiz (fade node) cruzou alpha 0,25
	uint32_t uiRefMidFade;                            // refs com a raiz no meio do fade (0 < alpha < 1)
	uint32_t uiRefDisabledVisible;                    // refs desabilitadas com a raiz não culled
	// v0.2, passo 5 (cache da camada estática; sempre preenchidos com o cache ligado).
	uint32_t uiLayerEventMask;                        // cascatas com camada sujas por evento de ref neste frame
	uint32_t uiLayerEvents[kEvt_Count];               // eventos por tipo (só os que caíram em alguma camada)
	uint32_t uiLayerRefs;                             // refs paradas no mapa do cache
	uint32_t uiLayerRefsSkipped;                      // refs paradas com a árvore pulada (só estáticas, camada congelada)
	// v0.5 (corte pela vista da câmera, D64): bits de cascata tirados, por cascata e tipo.
	uint32_t uiViewCulled[kCascadeCount][kCull_Count];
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
// ucFlags: kCasterFlag_*.
enum CasterFlag : uint8_t {
	kCasterFlag_Restored = 1,  // jogador em 1ª pessoa (v0.4): world ou ossos pelo PlayerBody (mundo restaurado)
};
struct Caster {
	NiGeometry*            pGeometry;
	IDirect3DBaseTexture9* pAlphaTexture;
	const float*           pLeafBase;
	CasterKind             eKind;
	float                  fMorph;
	const void*            pBuffer;
	CasterSource           eSource;
	uint8_t                ucFlags;
};

using CasterLists = std::vector<Caster>[kCascadeCount];

struct Options {
	float    fMinRadiusTexels[4];  // raio mínimo em texels de cada cascata (D40; um por cascata desde a 0.2.2, D55)
	uint32_t uiCascadeMask;        // cascatas redesenhadas neste frame (D39); as outras ficam de fora da travessia
	// Por tipo de objeto (v0.3 passo 3, D56), índice = Settings::ObjectType: cascatas em que o tipo entra (4 bits) e
	// multiplicador de fMinRadiusTexels (0 = sem teste de tamanho; ignorado no terreno e no LOD de terreno).
	uint32_t uiTypeMask[Settings::kObj_Count];
	float    fTypeScale[Settings::kObj_Count];
	// Cache da camada estática (v0.2, passo 5). Nas cascatas de uiLayerMask as origens estáticas (estático, terreno,
	// LOD) não vão para o atlas: vão para a lista da camada se a cascata está em uiLayerDrawMask, senão ficam de
	// fora (a camada congelada já as tem). 0 = sem cache, como antes.
	uint32_t uiLayerMask;
	uint32_t uiLayerDrawMask;    // camadas redesenhadas neste frame (dentro de uiCascadeMask)
	// Corte pela vista da câmera (v0.5, D64): casters cuja sombra não cai na vista com que cada cascata é desenhada
	// (ShadowCascade::kView) ficam de fora. Nunca nas origens estáticas das cascatas de uiLayerMask (a camada guarda o
	// entorno inteiro) nem na sonda.
	bool     bCulling;
};

// Preenche arCasters e, com cache, arLayerCasters (estáticos das camadas redesenhadas); listas reaproveitadas
// entre frames. arFrame pode ter cascatas congeladas (cada uma com o kCamPos dela).
void Collect(const ShadowFrame& arFrame, const Options& arOptions, CasterLists& arCasters, CasterLists& arLayerCasters,
             Stats& arStats);
// Assinatura da grade de células carregadas: centro, lado, células, nó do terreno de cada uma e raízes do LOD.
uint64_t GridSignature();

// Geometria da camada estática vista pela sonda (v0.2, passo 4). Tudo copiado: os ponteiros só servem de chave
// (e para ler o nome no mesmo frame em que a entrada foi colhida).
struct StaticEntry {
	const void* pGeometry;
	const void* pRef;        // nulo no terreno e no LOD
	const char* pRTTI;       // nome do RTTI da geometria (string estática do jogo)
	const void* pAlpha;      // textura do alpha test (troca de flipbook muda a silhueta)
	int32_t     iPos[3];     // translação do mundo em 0,1 u
	int16_t     sDir[3];     // coluna 0 da rotação × 10 000
	uint8_t     ucMorph;     // morph do LOD de terreno × 255
	uint8_t     ucSource;    // CasterSource (estático, terreno, LOD de terreno, LOD de objetos)
	uint8_t     ucRefType;   // tipo do form base da ref
	uint32_t    uiFormID;    // formID da ref
};

// Travessia só da camada estática na cascata auiCascade de arFrame (que pode ser uma cascata congelada, com o
// kCamPos dela): sem atores, refs e sub-árvores dinâmicas e folhas. Não emite casters nem mexe nos mapas de
// estado. Preenche arEntries e devolve o hash (soma, não depende da ordem).
uint64_t HashStatic(const ShadowFrame& arFrame, uint32_t auiCascade, const Options& arOptions,
                    std::vector<StaticEntry>& arEntries);
// Nome da geometria de uma entrada colhida neste frame (ou "-").
const char* GeometryName(const StaticEntry& arEntry);
// Layout do NiTimeController: 0 validando, 1 cadeia seguida, -1 só a cabeça.
int32_t ControllerLayout();
const char* ControllerClassName(uint8_t aucClass);

} // namespace CasterWalk
