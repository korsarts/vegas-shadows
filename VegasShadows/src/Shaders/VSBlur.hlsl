// Passes manuais 2 e 3: blur bilateral separável da máscara (H e depois V), 7 amostras por eixo
// (binomial 1-6-15-20-15-6-1), com peso pela diferença de profundidade relativa (G = depth linear / far):
// rejeição binária acima de BlurParams2.x (estilo DepthBlur do VS, Effects/Includes/BlurDepth.hlsl) e
// queda exponencial com a nitidez abaixo dela. Suaviza o PCF e os halos de MSAA sem vazar sombra entre
// objetos de profundidades diferentes.
// Canal B (raio da penumbra, D76): repassado do centro. O H grava em A16B16G16R16F; o V, em G16R16F, descarta.
// Modos debug, só no pass V (o H só repassa): 4 = atlas inteiro (4 cascatas, 2x2) no quadrado
// esquerdo da tela, 5 = máscara sem blur. O Apply só lê esta saída (luz em R, profundidade linear
// em G), por isso a visualização sai daqui.

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);
sampler2D ShadowAtlas : register(s1);

float4 BlurParams : register(c0);  // xy = passo (1 texel em x OU em y), z = nitidez, w = 1 no pass V (final)
float4 DebugParams : register(c1); // x = modo debug, y = aspecto da tela (w/h) × altura/largura do atlas, z = limiar de rejeição, w = 1 se há atlas

static const float Weights[4] = { 0.3125f, 0.234375f, 0.09375f, 0.015625f };

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float3 center = tex2Dlod(MaskBuffer, float4(input.uv, 0, 0)).rgb;
    output.color = float4(center.r, center.g, center.b, 1.0f);

    bool final = BlurParams.w > 0.5f;
    if (DebugParams.x == 4.0f || DebugParams.x == 5.0f || DebugParams.x >= 9.0f) {
        if (final && DebugParams.x == 4.0f) {
            float2 square = float2(input.uv.x * DebugParams.y, input.uv.y);
            float stored = tex2Dlod(ShadowAtlas, float4(square, 0, 0)).x;
            output.color.r = (square.x > 1.0f || DebugParams.w < 0.5f) ? 0.25f : stored;
        }
        return output;
    }
    if (center.g > 0.999f)
        return output;  // céu

    float sum = center.r * Weights[0];
    float weightSum = Weights[0];
    [unroll] for (int i = 1; i <= 3; i++) {
        [unroll] for (int side = -1; side <= 1; side += 2) {
            float2 s = tex2Dlod(MaskBuffer, float4(input.uv + BlurParams.xy * (i * side), 0, 0)).rg;
            float depthDiff = abs(s.g - center.g) / max(center.g, 1e-5f);
            float w = Weights[i] * exp(-depthDiff * BlurParams.z) * (depthDiff <= DebugParams.z ? 1.0f : 0.0f);
            sum += s.r * w;
            weightSum += w;
        }
    }
    output.color.r = sum / weightSum;
    return output;
}

#endif
