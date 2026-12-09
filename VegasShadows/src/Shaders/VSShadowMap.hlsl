// Mapa de sombra (atlas R32F): grava z/w da projeção ortográfica da luz, sem clamp (D77, ShadowDepth.hlsli).
// Fase 2: só geometria estática opaca (sem skinning, SpeedTree, morph de LOD nem alpha test).
// Porte do caminho essencial de VS Shaders/Shadows/ShadowMap.vso/.pso.

struct VertexData {
    float4 position : POSITION;
};

struct VertexOutput {
    float4 position : POSITION;
    float2 depth : TEXCOORD0;  // z, w
};

#include "ShadowDepth.hlsli"

#ifdef VS

row_major float4x4 World : register(c0);     // mundo relativo à câmera
row_major float4x4 ViewProj : register(c4);  // luz, relativa à câmera

VertexOutput Main(VertexData vertex) {
    VertexOutput output;
    float4 pos = mul(float4(vertex.position.xyz, 1.0f), World);
    pos = mul(pos, ViewProj);
    output.depth = pos.zw;     // z verdadeiro: negativo entre o sol e o plano near (D77)
    pos.z = AtlasRasterZ(pos.z);    // o D24 recebe o z comprimido (antes: pancaking em 0), ou o verdadeiro na cascata 0 com a divisão 0/1 (D78)
    output.position = pos;
    return output;
}

#else

// Slope-scaled bias: o hardware não aplica D3DRS_SLOPESCALEDEPTHBIAS ao R32F (o valor vem do PS),
// então somamos aqui k × (variação de z por texel da luz), com teto para paredes quase paralelas ao sol.
float4 SlopeBias : register(c0);  // x = k (texels), y = teto da variação (clip z por texel)

float BiasedDepth(float2 depth) {
    float z = depth.x / depth.y;
    float s = min(max(abs(ddx(z)), abs(ddy(z))), SlopeBias.y);
    return z + SlopeBias.x * s;
}

float4 Main(float2 depth : TEXCOORD0) : COLOR0 {
    return float4(BiasedDepth(depth), 0.0f, 0.0f, 1.0f);
}

#endif
