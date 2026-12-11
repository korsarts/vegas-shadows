// Cópia da camada estática (cache R32F, mesmos quadrantes do atlas) para o atlas (v0.2, passo 5).
// Grava a cor e refaz o depth (oDepth) com o mesmo valor, para os dinâmicos desenhados depois passarem pelo
// depth test contra as estáticas. O valor é o z do mapa já com o slope bias (VSShadowMap.hlsl), e o depth passa
// pela compressão de ShadowDepth.hlsli.

#include "ShadowDepth.hlsli"

#ifdef VS

// Quads já em clip space (um por quadrante copiado).
float4 Main(float4 position : POSITION) : POSITION {
    return position;
}

#else

float4 InvSize : register(c0);  // xy = 1 / largura e 1 / altura do atlas (D55)
sampler2D Layer : register(s0);  // cache, POINT/CLAMP

struct PixelOutput {
    float4 color : COLOR0;
    float  depth : DEPTH;
};

PixelOutput Main(float2 vpos : VPOS) {
    // VPOS no D3D9 é o índice inteiro do pixel: floor + 0,5 cai no centro do texel do cache (mesma resolução), e
    // continua certo se alguma implementação entregar o centro (x,5).
    const float d = tex2D(Layer, (floor(vpos) + 0.5f) * InvSize.xy).r;
    PixelOutput output;
    output.color = float4(d, 0.0f, 0.0f, 1.0f);
    output.depth = min(RasterZ(d), 1.0f);  // mesma compressão dos shaders de atlas (D77); o slope bias pode passar de 1
    return output;
}

#endif
