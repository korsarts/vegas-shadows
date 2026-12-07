#pragma once
// Esqueleto de sombra do jogador em 1ª pessoa com o Enhanced Camera (v0.4 passo 2, D59, D60).
// O EC escreve 0,001 na escala do MUNDO de Bip01 Head e de Bip01 L/R Clavicle e deixa a local em 1,0; os filhos
// herdam o colapso. Aqui o mundo dessas subárvores é refeito (mundo restaurado do pai ∘ local) numa tabela nossa,
// refeita por frame, que a travessia e o desenho consultam. Nada é escrito no jogo (D13, D22).

#include "Gamebryo/NiTransform.hpp"

#include <cstdint>

class NiAVObject;
namespace World { struct PlayerCharacter; }

namespace PlayerBody {

// Partes restauradas = bits de iVSFirstPersonBody.
enum Part : uint8_t {
	kPart_Head   = 1,  // Bip01 Head: rosto, cabelo, chapéu
	kPart_Arms   = 2,  // Bip01 L/R Clavicle
	kPart_Weapon = 4,  // nó Weapon sob a clavícula direita (arma de 3ª pessoa)
	kPart_All    = 7,
};

constexpr float kCollapsedScale = 0.5f;

// Escala do mundo esperada (mundo do pai × local), ou a local sem pai válido.
float ExpectedWorldScale(const NiAVObject* apObject);
// Colapso pelo mundo: escala do mundo < kCollapsedScale × esperada (41º teste).
bool IsCollapsed(const NiAVObject* apObject);

struct Stats {
	uint32_t uiRoots[3];      // raízes restauradas por parte (cabeça, braços, arma = nós Weapon)
	uint32_t uiUnknownRoots;  // colapsados com nome desconhecido (não restaurados)
	uint32_t uiNodes;         // entradas da tabela (nós e geometrias restaurados)
	uint32_t uiPosePaired;    // pose de 1ª pessoa (D62): clavículas e nós com par no viewmodel
	uint32_t uiPoseUnpaired;  // nós sob as clavículas sem par (ficam com o local de 3ª pessoa)
	float    fShoulderShift[2];  // D63: distância da clavícula L/R da sombra à do corpo (bloco do viewmodel)
};

// Uma vez por frame, antes da travessia: refaz a tabela. Só age em 1ª pessoa, com auiParts != 0 e a raiz de
// 3ª pessoa sem APP_CULLED (EC ativo); senão a tabela fica vazia. auiPose = iVSFirstPersonPose (D62): 0 = braços e
// arma com a animação de 3ª pessoa; 1/2 = com a de 1ª pessoa (viewmodel), clavícula presa à câmera/ao tronco.
void Update(World::PlayerCharacter* apPlayer, uint32_t auiParts, uint32_t auiPose);
void Clear();
bool Active();
// Mundo restaurado do objeto neste frame, ou nullptr. Ponteiro válido até o próximo Update/Clear.
const NiTransform* Find(const NiAVObject* apObject);
const Stats& GetStats();

// v0.4 passo 3a (D61), SetGS iVSDumpPlayer 2: pares de ossos e nós da arma corpo × viewmodel, repouso, âncoras
// candidatas; depois do Update (usa as raízes deste frame). Liga a sonda de atraso do viewmodel por 120 frames.
void DumpPose(World::PlayerCharacter* apPlayer, const NiPoint3& arCamPos);
// Sonda: ProbeCollect no Collect de cada frame, ProbeLate no apply do mesmo frame. Não fazem nada com ela desligada.
void ProbeCollect(World::PlayerCharacter* apPlayer, const NiPoint3& arCamPos);
void ProbeLate();

} // namespace PlayerBody
