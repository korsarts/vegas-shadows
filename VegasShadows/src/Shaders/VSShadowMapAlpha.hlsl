// Mapa de sombra com alpha test (folhagem, cercas): igual ao VSShadowMap, mais a UV da difusa.
// O PS descarta texels com alpha < 0,5 (corte fixo, como o VS: Shaders/Shadows/ShadowMap.pso.hlsl:46-51).
// Os opacos continuam no VSShadowMap, sem discard, para manter o early-Z.

struct VertexData {
    float4 position : POSITION;
    float2 uv : TEXCOORD0;
};

struct VertexOutput {
    float4 position : POSITION;
    float2 depth : TEXCOORD0;  // z, w
    float2 uv : TEXCOORD1;
};

#include "ShadowDepth.hlsli"

#ifdef VS

row_major float4x4 World : register(c0);     // mundo relativo à câmera
row_major float4x4 ViewProj : register(c4);  // luz, relativa à câmera

VertexOutput Main(VertexData vertex) {
    VertexOutput output;
    float4 pos = mul(float4(vertex.position.xyz, 1.0f), World);
    pos = mul(pos, ViewProj);
    output.depth = pos.zw;   // z verdadeiro (D77)
    pos.z = AtlasRasterZ(pos.z);  // como em VSShadowMap.hlsl
    output.position = pos;
    output.uv = vertex.uv;
    return output;
}

#else

sampler2D Diffuse : register(s0);

float4 SlopeBias : register(c0);  // como em VSShadowMap.hlsl: x = k (texels), y = teto da variação

float4 Main(float2 depth : TEXCOORD0, float2 uv : TEXCOORD1) : COLOR0 {
    // Derivadas antes do discard (fluxo uniforme).
    float z = depth.x / depth.y;
    float s = min(max(abs(ddx(z)), abs(ddy(z))), SlopeBias.y);
    if (tex2D(Diffuse, uv).a < 0.5f)
        discard;
    return float4(z + SlopeBias.x * s, 0.0f, 0.0f, 1.0f);
}

#endif
