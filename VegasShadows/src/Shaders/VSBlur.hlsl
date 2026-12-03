// Pass manual 2: blur bilateral 5x5 da máscara, com peso por diferença de profundidade (G = depth linear / far).
// Suaviza o PCF e os halos de MSAA sem vazar sombra entre objetos de profundidades diferentes.
// Modelo: SAOBlur do Vanilla Plus AO. A versão separável e afinada com MSAA fica para a Fase 3.
// Modos debug: 4 = atlas (quadrante Near no quadrado esquerdo da tela), 5 = máscara sem blur.
// O Apply só lê esta saída e o depth (a engine liga só 2 entradas), por isso a visualização sai daqui.

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);
sampler2D ShadowAtlas : register(s1);

float4 BlurParams : register(c0);  // xy = tamanho do texel, z = nitidez da borda
float4 DebugParams : register(c1); // x = modo debug, y = aspecto (w/h), z = escala do quadrante, w = 1 se há atlas

static const float Gauss[3] = { 0.375f, 0.25f, 0.0625f };  // binomial 1-4-6-4-1 / 16

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float2 center = tex2Dlod(MaskBuffer, float4(input.uv, 0, 0)).rg;
    output.color = float4(center.r, center.g, 0.0f, 1.0f);

    if (DebugParams.x == 4.0f) {
        float2 square = float2(input.uv.x * DebugParams.y, input.uv.y);
        float stored = tex2Dlod(ShadowAtlas, float4(square * DebugParams.z, 0, 0)).x;
        output.color.r = (square.x > 1.0f || DebugParams.w < 0.5f) ? 0.25f : stored;
        return output;
    }
    if (DebugParams.x == 5.0f)
        return output;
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
