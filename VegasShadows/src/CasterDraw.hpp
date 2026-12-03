#pragma once
// Desenho dos casters no atlas com shaders próprios (ISVSShadowMap, e ISVSShadowMapAlpha para o
// alpha test com a difusa em s0) e as funções do jogo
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
// no do último lote e o chamador o restaura). Retorna o número de desenhos feitos.
uint32_t Draw(const Batch* apBatches, uint32_t auiCount, const NiPoint3& arCamPos);

} // namespace CasterDraw
