// Mapa de sombra dos atores (skinned): paleta de ossos em c9 (calculada na CPU, D22), já no mundo
// relativo à câmera, então não há World. Até 4 ossos por vértice: pesos em xyz, o 4º = 1 - soma;
// índices em D3DCOLOR (zyxw desfaz o BGRA; 765,01 = 255 × 3 registradores por osso), como os shaders
// skinned do jogo (VS Shaders/Shadows/ShadowMap.vso.hlsl:108-117).
// As saídas batem com os PS de VSShadowMap (opaco) e VSShadowMapAlpha (cabelo, com discard).

struct VertexData {
    float4 position : POSITION;
    float4 weights : BLENDWEIGHT;
    float4 indices : BLENDINDICES;
    float2 uv : TEXCOORD0;
};

struct VertexOutput {
    float4 position : POSITION;
    float2 depth : TEXCOORD0;  // z, w
    float2 uv : TEXCOORD1;
};

#include "ShadowDepth.hlsli"

#ifdef VS

row_major float4x4 ViewProj : register(c4);  // luz, relativa à câmera
float4 Bones[120] : register(c9);            // array único: com arrays separados o DXVK lia lixo além do 18º osso

float3 SkinPoint(int i, float4 pos) {
    return float3(dot(Bones[i], pos), dot(Bones[i + 1], pos), dot(Bones[i + 2], pos));
}

VertexOutput Main(VertexData vertex) {
    VertexOutput output;
    float4 pos = float4(vertex.position.xyz, 1.0f);  // a posição pode vir em FLOAT16_4: w forçado a 1
    int4 idx = (int4)(vertex.indices.zyxw * 765.01f);
    float w3 = 1.0f - (vertex.weights.x + vertex.weights.y + vertex.weights.z);
    float3 skinned = vertex.weights.x * SkinPoint(idx.x, pos) + vertex.weights.y * SkinPoint(idx.y, pos) +
                     vertex.weights.z * SkinPoint(idx.z, pos) + w3 * SkinPoint(idx.w, pos);
    float4 clip = mul(float4(skinned, 1.0f), ViewProj);
    output.depth = clip.zw;    // z verdadeiro (D77)
    clip.z = AtlasRasterZ(clip.z);  // como em VSShadowMap.hlsl
    output.position = clip;
    output.uv = vertex.uv;
    return output;
}

#else

float4 Main(float2 depth : TEXCOORD0) : COLOR0 {
    return float4(depth.x / depth.y, 0.0f, 0.0f, 1.0f);
}

#endif
