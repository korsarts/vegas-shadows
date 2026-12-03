#pragma once
// Travessia das células carregadas para as 4 cascatas, numa passada só: cada objeto carrega a máscara
// das cascatas cuja caixa o contém e em que ele não é pequeno demais. Porte de VS core/ShadowSunCascades.cpp:85-274.
// Até aqui: só geometria estática opaca (sem terreno, LOD, árvores, atores nem alpha).

#include "ShadowFrame.hpp"

#include <vector>

class NiGeometry;

namespace CasterWalk {

enum Reject : uint32_t {
	kReject_NoBuffer = 0,   // sem shader, sem dados ou buffer ainda não empacotado
	kReject_Skinned,
	kReject_Alpha,          // alpha test/blend (Fase 3)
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
	uint32_t uiPerCascade[kCascadeCount];
	uint32_t uiRejected[kReject_Count];
};

using CasterLists = std::vector<NiGeometry*>[kCascadeCount];

// Preenche arCasters (reaproveitadas entre frames). O raio mínimo da cascata i é
// afMinRadiusTexels × texel_i, ×10 nas duas de longe (VS ShadowsExterior.cpp:327).
void Collect(const ShadowFrame& arFrame, float afMinRadiusTexels, CasterLists& arCasters, Stats& arStats);

} // namespace CasterWalk
