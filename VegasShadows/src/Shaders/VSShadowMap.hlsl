// Mapa de sombra (atlas R32F): grava z/w da projeção ortográfica da luz.
// Fase 2: só geometria estática opaca (sem skinning, SpeedTree, morph de LOD nem alpha test).
// Porte do caminho essencial de VS Shaders/Shadows/ShadowMap.vso/.pso.

struct VertexData {
    float4 position : POSITION;
};

struct VertexOutput {
    float4 position : POSITION;
    float2 depth : TEXCOORD0;  // z, w
};

#ifdef VS

row_major float4x4 World : register(c0);     // mundo relativo à câmera
row_major float4x4 ViewProj : register(c4);  // luz, relativa à câmera

VertexOutput Main(VertexData vertex) {
    VertexOutput output;
    float4 pos = mul(float4(vertex.position.xyz, 1.0f), World);
    pos = mul(pos, ViewProj);
    pos.z = max(pos.z, 0.0f);  // pancaking: casters entre o sol e o olho ficam no plano near
    output.position = pos;
    output.depth = pos.zw;
    return output;
}

#else

float4 Main(float2 depth : TEXCOORD0) : COLOR0 {
    return float4(depth.x / depth.y, 0.0f, 0.0f, 1.0f);
}

#endif
