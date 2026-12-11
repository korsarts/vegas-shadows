// Mapa de sombra do LOD de terreno: morph da altura e land drop dentro da área carregada, como o
// shader de LOD do jogo, para o LOD ficar escondido sob o terreno das células (sem sombra dupla).
// Porte do ramo "Terrain LOD" de VS Shaders/Shadows/ShadowMap.vso.hlsl (ShadowData.x == 3) e das
// constantes de VS core/RenderPass.cpp:703-729.
// O desenho usa o PS de VSShadowMap (slope bias, D28); o PS daqui só existe porque o CMake compila
// os dois estágios de cada arquivo.

struct VertexData {
    float4 position : POSITION;
    float4 lod : TEXCOORD1;  // x = altura do nível de LOD mais grosso (alvo do morph)
};

struct VertexOutput {
    float4 position : POSITION;
    float2 depth : TEXCOORD0;  // z, w
};

#include "ShadowDepth.hlsli"

#ifdef VS

row_major float4x4 World : register(c0);     // mundo relativo à câmera
row_major float4x4 ViewProj : register(c4);  // luz, relativa à câmera
float4 LoadedRange : register(c8);           // centro xy da área carregada relativo à câmera, meia-extensão zw (− 15)
float4 LodLand : register(c9);               // x = fMorphDistance da propriedade, y = fLODLandDrop

VertexOutput Main(VertexData vertex) {
    VertexOutput output;
    float4 pos = float4(vertex.position.xyz, 1.0f);
    pos.z = lerp(vertex.lod.x, vertex.position.z, LodLand.x);

    // Dentro da área carregada o LOD desce fLODLandDrop (em espaço do modelo, como o jogo).
    float2 world = mul(pos, World).xy;
    float2 inside = step(abs(world - LoadedRange.xy), LoadedRange.zw);  // 1 = dentro (borda incluída)
    pos.z -= inside.x * inside.y * LodLand.y;

    pos = mul(mul(pos, World), ViewProj);
    output.depth = pos.zw;   // z verdadeiro: cordilheiras entre o sol e a cascata ficam negativas (D77)
    pos.z = AtlasRasterZ(pos.z);  // como em VSShadowMap.hlsl
    output.position = pos;
    return output;
}

#else

float4 SlopeBias : register(c0);  // como em VSShadowMap.hlsl

float4 Main(float2 depth : TEXCOORD0) : COLOR0 {
    float z = depth.x / depth.y;
    float s = min(max(abs(ddx(z)), abs(ddy(z))), SlopeBias.y);
    return float4(z + SlopeBias.x * s, 0.0f, 0.0f, 1.0f);
}

#endif
