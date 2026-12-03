#pragma once
// Passes de tela feitos direto pelo device, fora do ImageSpaceEffect do jogo (padrão do VPAO,
// main.cpp:270-330). Medido na Fase 2: o Render da engine só liga 2 entradas por pass e não aceita
// índices altos em kTextures; os passes com mais entradas (máscara, blur) ficam aqui.
// Shaders e texturas passam pelo cache da engine; render states pelo BSRenderState. Todo o estado
// tocado é restaurado no fim de cada Draw.

#include "Gamebryo/NiD3DPixelShader.hpp"
#include "Gamebryo/NiD3DVertexShader.hpp"

namespace FullscreenPass {

// Par VS/PS carregado pelo Shader Loader: Shaders\Loose\VegasShadows\IS<nome>.vso/.pso.
struct Shader {
	const char*          pName;
	NiD3DVertexShaderPtr spVertex = nullptr;
	NiD3DPixelShaderPtr  spPixel  = nullptr;

	bool Load();
	bool IsValid() const;
};

// Desenha um quad de tela em apTarget (auiWidth × auiHeight) com até 2 texturas (POINT/CLAMP)
// e auiConstCount registradores de constantes do PS a partir de c0.
void Draw(const Shader& arShader, IDirect3DSurface9* apTarget, uint32_t auiWidth, uint32_t auiHeight,
          IDirect3DBaseTexture9* apTex0, IDirect3DBaseTexture9* apTex1, const float* apConstants,
          uint32_t auiConstCount);

// Salva um render target (D3DPOOL_DEFAULT) em .dds, via cópia para memória do sistema.
bool DumpRenderTarget(IDirect3DSurface9* apSurface, const char* apPath);

} // namespace FullscreenPass
