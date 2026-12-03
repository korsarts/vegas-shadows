// Pass 1: aplica a máscara sobre a cena.
//  - modos 0 e 3, blend: devolve a máscara; o blend multiplicativo (cena × saída) faz o resto;
//  - modos 0 e 3, cópia (plano B): lê a cópia da cena e multiplica aqui;
//  - modo 1: depth linear (escala log; perto = claro, céu = preto);
//  - modo 2: posição reconstruída: grade de 1 m fixa no mundo + faixas de altura de 10 m.

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);
sampler2D DepthBuffer : register(s1);
sampler2D SceneCopy : register(s2);

float4 DepthParams : register(c0);
float4 Mode : register(c1);                   // x = modo debug, y = 1 se usa a cópia da cena
float4 GridParams : register(c2);             // xyz = frac(câmera / 1 m), w = 1 / (1 m)
row_major float4x4 InvViewProj : register(c3); // viewproj relativa à câmera, invertida (c3-c6)

// Posição relativa à câmera, em unidades do jogo, a partir do depth do hardware.
float3 ReconstructPosition(float2 uv, float depth) {
    float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f);
    float4 pos = mul(clip, InvViewProj);
    return pos.xyz / pos.w;
}

float3 DebugDepth(float depth) {
    if (depth <= SkyDepth)
        return 0.0f;
    float viewZ = LinearizeDepth(depth, DepthParams);
    float v = 1.0f - saturate(log2(max(viewZ, 1.0f)) / log2(DepthParams.y));
    return v;
}

float3 DebugWorldGrid(float2 uv, float depth) {
    if (depth <= SkyDepth)
        return float3(0.1f, 0.1f, 0.2f);
    float3 rel = ReconstructPosition(uv, depth);
    float3 cells = rel * GridParams.w + GridParams.xyz;  // posição do mundo em metros (fração exata)
    float3 f = frac(cells);
    // Linhas de ~4 cm em x e y; faixas de altura de 10 m.
    float2 edge = min(f.xy, 1.0f - f.xy);
    float gridLine = any(edge < 0.04f) ? 1.0f : 0.0f;
    float band = frac(cells.z / 10.0f);
    float3 base = float3(f.x, f.y, band) * 0.6f;
    return lerp(base, 1.0f, gridLine);
}

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float depth = tex2D(DepthBuffer, input.uv).r;

    if (Mode.x == 1.0f) {
        output.color = float4(DebugDepth(depth), 1.0f);
    }
    else if (Mode.x == 2.0f) {
        output.color = float4(DebugWorldGrid(input.uv, depth), 1.0f);
    }
    else {
        float light = tex2D(MaskBuffer, input.uv).r;
        if (Mode.y > 0.5f) {
            float4 scene = tex2D(SceneCopy, input.uv);
            output.color = float4(scene.rgb * light, scene.a);
        }
        else {
            output.color = float4(light.xxx, 1.0f);
        }
    }
    return output;
}

#endif
