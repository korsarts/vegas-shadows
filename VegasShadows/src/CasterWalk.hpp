#pragma once
// Travessia das células carregadas para as 4 cascatas, numa passada só: cada objeto carrega a máscara
// das cascatas cuja caixa o contém e em que ele não é pequeno demais. Porte de VS core/ShadowSunCascades.cpp:85-274.
// Geometria estática opaca e com alpha test, e o terreno das células (sem LOD, árvores nem atores).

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
	kReject_Count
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
	uint32_t uiPerCascade[kCascadeCount];
	uint32_t uiRejected[kReject_Count];
};

// pAlphaTexture: difusa para o alpha test; nullptr = opaco.
struct Caster {
	NiGeometry*            pGeometry;
	IDirect3DBaseTexture9* pAlphaTexture;
};

using CasterLists = std::vector<Caster>[kCascadeCount];

// Preenche arCasters (reaproveitadas entre frames). O raio mínimo da cascata i é
// afMinRadiusTexels × texel_i, ×10 nas duas de longe (VS ShadowsExterior.cpp:327).
// auiTerrainCascades: em quantas cascatas, contando da última, o terreno entra (0 = nenhuma, 4 = todas).
void Collect(const ShadowFrame& arFrame, float afMinRadiusTexels, uint32_t auiTerrainCascades, CasterLists& arCasters,
             Stats& arStats);

} // namespace CasterWalk
