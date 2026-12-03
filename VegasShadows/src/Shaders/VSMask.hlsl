// Pass 0: gera a máscara de sombra (R = luz, 1 = sem sombra; G = depth linear / far).
// Fase 1: sem sombra. Escreve 1, ou um xadrez no modo de teste de blend (3).

#include "Common.hlsli"

#ifdef PS

sampler2D DepthBuffer : register(s0);

float4 DepthParams : register(c0);
float4 Mode : register(c1);        // x = modo debug
float4 ScreenSize : register(c2);  // (w, h, 1/w, 1/h)

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float depth = tex2D(DepthBuffer, input.uv).r;
    float viewZ = LinearizeDepth(depth, DepthParams);

    float light = 1.0f;
    if (Mode.x == 3.0f && depth > SkyDepth) {
        // Xadrez de 64 px só na geometria: deve aparecer por baixo da água, do vidro e das partículas.
        float2 cell = floor(input.uv * ScreenSize.xy / 64.0f);
        light = fmod(cell.x + cell.y, 2.0f) < 1.0f ? 1.0f : 0.35f;
    }

    output.color = float4(light, saturate(viewZ / DepthParams.y), 0.0f, 1.0f);
    return output;
}

#endif
