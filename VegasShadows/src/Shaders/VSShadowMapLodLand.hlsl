// Mapa de sombra do LOD de terreno: morph da altura como o shader de LOD do jogo. Dentro da área
// carregada o terreno das células é quem faz sombra; lá o LOD é cortado por pixel (padrão, iVSLodClip 1)
// ou rebaixado fLODLandDrop como no jogo (iVSLodClip 0; o C++ manda drop 0 no modo de corte).
// Porte do ramo "Terrain LOD" de VS Shaders/Shadows/ShadowMap.vso.hlsl (ShadowData.x == 3) e das
// constantes de VS core/RenderPass.cpp:703-729; o corte é nosso.

struct VertexData {
    float4 position : POSITION;
    float4 lod : TEXCOORD1;  // x = altura do nível de LOD mais grosso (alvo do morph)
};

struct VertexOutput {
    float4 position : POSITION;
    float2 depth : TEXCOORD0;   // z, w
    float2 loaded : TEXCOORD1;  // xy no mundo relativo ao centro da área carregada (linear: corte exato por pixel)
};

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
    float2 loaded = mul(pos, World).xy - LoadedRange.xy;
    float2 inside = step(abs(loaded), LoadedRange.zw);  // 1 = dentro (borda incluída)
    pos.z -= inside.x * inside.y * LodLand.y;
    output.loaded = loaded;

    pos = mul(mul(pos, World), ViewProj);
    pos.z = max(pos.z, 0.0f);  // pancaking: cordilheiras entre o sol e a cascata ficam no plano near
    output.position = pos;
    output.depth = pos.zw;
    return output;
}

#else

float4 SlopeBias : register(c0);  // como em VSShadowMap.hlsl
float4 LodClip : register(c1);    // xy = meia-extensão da área carregada (− 15), z = 1 corta o LOD dentro dela

float4 Main(float2 depth : TEXCOORD0, float2 loaded : TEXCOORD1) : COLOR0 {
    float z = depth.x / depth.y;
    float s = min(max(abs(ddx(z)), abs(ddy(z))), SlopeBias.y);
    // Dentro: as duas distâncias à borda negativas. Sem corte (z = 0) ou sem área (extensão 0), nunca < 0.
    float2 d = abs(loaded) - LodClip.xy;
    clip(max(max(d.x, d.y), 0.5f - LodClip.z));
    return float4(z + SlopeBias.x * s, 0.0f, 0.0f, 1.0f);
}

#endif
