#pragma once
// Travessia das células carregadas para a cascata Near. Porte de VS core/ShadowSunCascades.cpp:85-274.
// Fase 2: só geometria estática opaca (sem terreno, LOD, árvores, atores nem alpha).

#include <vector>

class NiGeometry;
struct ShadowFrame;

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
	uint32_t uiGeometry;     // aceitas
	uint32_t uiRejected[kReject_Count];
};

// Preenche arCasters (reaproveitado entre frames). afMinRadius em unidades do jogo.
void Collect(const ShadowFrame& arFrame, float afMinRadius, std::vector<NiGeometry*>& arCasters, Stats& arStats);

} // namespace CasterWalk
