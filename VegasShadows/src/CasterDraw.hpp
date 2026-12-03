#pragma once
// Desenho dos casters no atlas com shaders próprios (ISVSShadowMap.vso/.pso) e as funções do jogo
// que só desenham (0xE745A0 shape / 0xE74840 strips). Porte de VS core/RenderPass.cpp:238-372.
// Shaders, declaração e render states passam pelo cache da engine; streams e índices são salvos
// e restaurados pelo device.

#include <vector>

class NiGeometry;
struct ShadowFrame;

namespace CasterDraw {

// Carrega (ou recarrega) os shaders do mapa pelo Shader Loader.
bool LoadShaders();
bool HasShaders();

// Desenha os casters no viewport atual (render target, depth e viewport já ligados pelo chamador).
// Retorna o número de geometrias desenhadas.
uint32_t Draw(const std::vector<NiGeometry*>& arCasters, const ShadowFrame& arFrame);

} // namespace CasterDraw
