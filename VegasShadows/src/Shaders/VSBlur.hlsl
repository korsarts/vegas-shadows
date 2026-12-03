// Pass 1: blur bilateral 5x5 da máscara, com peso por diferença de profundidade (G = depth linear / far).
// Suaviza o PCF e os halos de MSAA sem vazar sombra entre objetos de profundidades diferentes.
// Modelo: SAOBlur do Vanilla Plus AO. A versão separável e afinada com MSAA fica para a Fase 3.

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);

float4 BlurParams : register(c0);  // xy = tamanho do texel, z = nitidez da borda

static const float Gauss[3] = { 0.375f, 0.25f, 0.0625f };  // binomial 1-4-6-4-1 / 16

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float2 center = tex2Dlod(MaskBuffer, float4(input.uv, 0, 0)).rg;
    output.color = float4(center.r, center.g, 0.0f, 1.0f);
    if (center.g > 0.999f)
        return output;  // céu

    float sum = 0.0f;
    float weightSum = 0.0f;
    [unroll] for (int y = -2; y <= 2; y++) {
        [unroll] for (int x = -2; x <= 2; x++) {
            float2 s = tex2Dlod(MaskBuffer, float4(input.uv + float2(x, y) * BlurParams.xy, 0, 0)).rg;
            float depthDiff = abs(s.g - center.g) / max(center.g, 1e-5f);
            float w = Gauss[abs(x)] * Gauss[abs(y)] * exp(-depthDiff * BlurParams.z);
            sum += s.r * w;
            weightSum += w;
        }
    }
    output.color.r = sum / max(weightSum, 1e-5f);
    return output;
}

#endif
