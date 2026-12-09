// Passes manuais 2 e 3: blur bilateral separável da máscara (H e depois V), 7 amostras por eixo
// (binomial 1-6-15-20-15-6-1), com peso pela diferença de profundidade relativa (G = depth linear / far):
// rejeição binária acima de BlurParams2.x (estilo DepthBlur do VS, Effects/Includes/BlurDepth.hlsl) e
// queda exponencial com a nitidez abaixo dela. Suaviza o PCF e os halos de MSAA sem vazar sombra entre
// objetos de profundidades diferentes.
// Canal B (raio da penumbra em unidades do mundo, D76): repassado do centro. O H grava em A16B16G16R16F; o V, em
// G16R16F, descarta.
// Modos debug, só no pass V (o H só repassa): 4 = atlas inteiro (4 cascatas, 2x2) no quadrado
// esquerdo da tela, 5 = máscara sem blur, 12 = raio da penumbra em px / MaxPx (provisório, sem dilatação até a Fase 4). O Apply só lê esta saída (luz em R, profundidade linear
// em G), por isso a visualização sai daqui.

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);
sampler2D ShadowAtlas : register(s1);

float4 BlurParams : register(c0);  // xy = passo (1 texel em x OU em y), z = nitidez, w = 1 no pass V (final)
float4 DebugParams : register(c1); // x = modo debug, y = aspecto da tela (w/h) × altura/largura do atlas, z = limiar de rejeição, w = 1 se há atlas
float4 PenumbraParams : register(c2); // x = 1 se o blur de raio variável está ligado (0 até a Fase 4), y = raio mínimo (px), z = raio máximo (px), w = far
float4 ViewParams : register(c3);     // x = tan(fovX/2), y = tan(fovY/2), z = mundo por px a 1 unidade de distância, w livre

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
        else if (final && DebugParams.x == 12.0f) {
            // Raio em px no ponto (mundo por px = z · ViewParams.z), normalizado pelo máximo: preto = 0, branco = MaxPx.
            float wpp = max(center.g * PenumbraParams.w * ViewParams.z, 1e-6f);
            output.color.r = center.g > 0.999f ? 0.0f : saturate(center.b / (PenumbraParams.z * wpp));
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
