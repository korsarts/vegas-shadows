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
};

// Desenha os lotes em sequência (render target e depth já ligados pelo chamador; o viewport fica
// no do último lote e o chamador o restaura). Do frame: kCamPos, kSunDir (eixos de billboard das
// folhas), área carregada e drop do LOD de terreno. Retorna o número de desenhos feitos.
uint32_t Draw(const Batch* apBatches, uint32_t auiCount, const ShadowFrame& arFrame);
// Buffers ligados no último Draw e quantos deles pularam os binds por serem iguais ao anterior (D42).
void GetBindStats(uint32_t& aruiBinds, uint32_t& aruiSkipped);

// Log dos elementos de uma declaração de vértices (sondas da travessia). ahDecl pode ser nulo.
void LogDeclaration(const char* apTag, void* ahDecl);

} // namespace CasterDraw
