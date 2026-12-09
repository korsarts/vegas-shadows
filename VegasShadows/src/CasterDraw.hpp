#pragma once
// Desenho dos casters no atlas com shaders próprios (ISVSShadowMap; ISVSShadowMapAlpha para o
// alpha test com a difusa em s0; ISVSShadowMapSkinned para os atores; ISVSShadowMapLeaf para as
// folhas SpeedTree; ISVSShadowMapLodLand para o LOD de terreno) e as funções do jogo
// que só desenham (0xE745A0 shape / 0xE74840 strips). Porte de VS core/RenderPass.cpp:238-372.
// Shaders, declaração e render states passam pelo cache da engine; streams e índices são salvos
// e restaurados pelo device.

#include <d3d9.h>
#include <d3dx9math.h>
#include <vector>

#include "CasterWalk.hpp"
#include "Gamebryo/NiPoint3.hpp"

namespace CasterDraw {

// Carrega (ou recarrega) os shaders do mapa pelo Shader Loader.
bool LoadShaders();
bool HasShaders();

// Um lote = uma cascata: casters, viewproj da luz (relativa à câmera) e viewport no atlas.
struct Batch {
	const std::vector<CasterWalk::Caster>* pCasters;
	const D3DXMATRIX*               pViewProj;
	D3DVIEWPORT9                    kViewport;
	bool                            bTrueZ      = false;  // z verdadeiro sem RasterZ: cascata 0 com a divisão 0/1 (D78)
	float                           fDepthScale = 1.0f;   // 2R / faixa de z da cascata (teto do slope bias)
};

// Passes do desenho, na ordem (cada um percorre todos os lotes). O tempo de GPU de cada um vai no segmento
// GpuTimer::kSeg_AtlasStatic + pass.
enum Pass : uint32_t {
	kPass_Static = 0,  // células: estáticos, dinâmicos e terreno, opacos e alpha test
	kPass_Actors,      // atores: peças rígidas e skinned
	kPass_Leaves,      // folhas SpeedTree
	kPass_Lod,         // LOD de objetos e de terreno
	kPass_Count
};

// Draws e tempo de CPU (ms) por pass, para o log (v0.2, passo 1), e as paletas do skinned.
struct DrawStats {
	uint32_t uiDraws[kPass_Count];
	float    fCpuMs[kPass_Count];
	uint32_t uiPalettes;  // paletas de ossos calculadas (uma por partição skinned, em todos os lotes: v0.2, passo 2)
	float    fPaletteCpuMs;  // CPU (ms) dentro das ComputePalette, parte do pass de atores (v0.2, passo 3)
};

// Desenha os lotes (render target e depth já ligados pelo chamador; o viewport fica no de um lote e o
// chamador o restaura). Do frame: kCamPos, kSunDir (eixos de billboard das folhas), área carregada e drop
// do LOD de terreno. Retorna o número de desenhos feitos. abTimePasses: emite os segmentos de GPU por pass (o
// redesenho da camada estática, v0.2 passo 5, é medido inteiro pelo chamador e não os emite).
uint32_t Draw(const Batch* apBatches, uint32_t auiCount, const ShadowFrame& arFrame, DrawStats& arStats,
              bool abTimePasses = true);

// Log dos elementos de uma declaração de vértices (sondas da travessia). ahDecl pode ser nulo.
void LogDeclaration(const char* apTag, void* ahDecl);

} // namespace CasterDraw
