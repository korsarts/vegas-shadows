// Mapa de sombra das folhas SpeedTree: cada vértice é o centro de um cartão; o canto vem de leafBase
// (índice da folha), girado pelo rustle (em Z) e pelo rock (em X), estendido pelos eixos de billboard
// (de frente para o sol) e levado pela matriz de vento, como os shaders de folha do jogo.
// Porte de VS Shaders/Includes/Speedtree.hlsl:9-62 com o layout de constantes próprio (CasterDraw.cpp).
// BLENDINDICES: x = peso do vento, y = índice da matriz de vento, z = índice da folha, w = escala.
// As saídas batem com o PS de VSShadowMapAlpha (discard pela textura das folhas).

struct VertexData {
    float4 position : POSITION;
    float2 uv : TEXCOORD0;
    float4 leaf : BLENDINDICES;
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

// Array único (indexado por registrador; arrays separados davam lixo no DXVK, ver o skinned):
// [0] right, [1] up (billboard, espaço do modelo), [2] rock, [3] rustle (x amplitude, y tempo,
// z frequência), [4..19] 4 matrizes de vento (4 linhas cada), [20..67] leafBase.
float4 Leaf[68] : register(c9);
#define BILLBOARD_RIGHT Leaf[0]
#define BILLBOARD_UP    Leaf[1]
#define ROCK_PARAMS     Leaf[2]
#define RUSTLE_PARAMS   Leaf[3]
#define WIND_BASE       4
#define LEAF_BASE       20

// Constantes arredondadas para float, como nos shaders compilados do jogo.
static const float PI = 3.14159274f, TWO_PI = 6.28318548f;
static const float ANGLE_SCALE = 0.499999583f, ANGLE_BIAS = 0.5f, ANGLE_TO_SINCOS = 0.159154937f;

// Fase deslocada por folha (48 cartões).
void AnimationRotation(float4 params, float leafIndex, out float s, out float c) {
    float phase = frac((leafIndex / 48.0f + params.y) * ANGLE_SCALE + ANGLE_BIAS);
    float swing = phase * TWO_PI - PI;
    float wrapped = frac((sin(swing) * params.x * params.z) * ANGLE_TO_SINCOS + ANGLE_BIAS);
    sincos(wrapped * TWO_PI - PI, s, c);
}

float4 LeafPosition(float4 position, float4 leaf) {
    float zs, zc;  // rustle: rotação em Z
    AnimationRotation(RUSTLE_PARAMS, leaf.z, zs, zc);
    float xs, xc;  // rock: rotação em X
    AnimationRotation(ROCK_PARAMS, leaf.z, xs, xc);

    float2 slot = leaf.zy - frac(leaf.zy);  // índices inteiros da folha e da matriz de vento
    float4 corner = Leaf[LEAF_BASE + slot.x] * leaf.w;

    // Z só gira x e y dos eixos; X só gira y e z do canto.
    float3 zRow0 = float3(zc, -zs, 0.0f), zRow1 = float3(zs, zc, 0.0f);
    float4 alongRight = float4(dot(zRow0, BILLBOARD_RIGHT.xyz), dot(zRow1, BILLBOARD_RIGHT.xyz), BILLBOARD_RIGHT.zw);
    float4 alongUp = float4(dot(zRow0, BILLBOARD_UP.xyz), dot(zRow1, BILLBOARD_UP.xyz), BILLBOARD_UP.zw);
    float cornerY = dot(float3(0.0f, xc, -xs), corner.xyz);
    float cornerZ = dot(float3(0.0f, xs, xc), corner.xyz);
    float4 placed = position + alongRight * cornerY + alongUp * cornerZ;

    float4 blown;
    blown.x = dot(Leaf[WIND_BASE + 0 + slot.y], placed);
    blown.y = dot(Leaf[WIND_BASE + 1 + slot.y], placed);
    blown.z = dot(Leaf[WIND_BASE + 2 + slot.y], placed);
    blown.w = dot(Leaf[WIND_BASE + 3 + slot.y], placed);
    return lerp(placed, blown, leaf.x);
}

VertexOutput Main(VertexData vertex) {
    VertexOutput output;
    float4 local = LeafPosition(float4(vertex.position.xyz, 1.0f), vertex.leaf);
    float4 pos = mul(float4(local.xyz, 1.0f), World);
    pos = mul(pos, ViewProj);
    output.depth = pos.zw;   // z verdadeiro (D77)
    pos.z = AtlasRasterZ(pos.z);  // como em VSShadowMap.hlsl
    output.position = pos;
    output.uv = vertex.uv;
    return output;
}

#else

// Não usado: as folhas desenham com o PS de VSShadowMapAlpha.
float4 Main(float2 depth : TEXCOORD0) : COLOR0 {
    return float4(depth.x / depth.y, 0.0f, 0.0f, 1.0f);
}

#endif
