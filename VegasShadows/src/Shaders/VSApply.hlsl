// Pass da engine: aplica a máscara (já com blur) sobre a cena. Só 2 entradas: a engine não liga mais.
//  - modos 0 e 3: devolve o fator de sombra; o blend multiplicativo (cena × saída) faz o resto;
//  - modo 1: depth linear;  modo 2: grade de 1 m fixa no mundo;
//  - modos 4 a 7: R da saída do blur em cinza (4 = atlas, 5 = máscara crua, 6 = com blur, 7 = área da cascata);
//  - modo 8: a 2ª entrada da engine (s1) crua, diagnóstico.
// A profundidade vem do G do blur (viewZ / far, gravado pela máscara a partir do INTZ), não de s1:
// a engine não liga o INTZ na 2ª entrada (índice 2). Medido na 0.0.8: s1 trazia a cor da cena, e
// pixels escuros viravam "céu" e recebiam a máscara crua (retângulos pretos que se realimentavam).
// Fator de sombra: força × fade, atenuação pela névoa, Darkness e tinta do céu
// (VS Effects/ShadowsExteriors.fx.hlsl:55-95, adaptado ao blend: sem ler a cor da cena).
#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);   // saída do blur: R = luz, G = viewZ / far
sampler2D EngineInput : register(s1);  // 2ª entrada da engine: só para o modo 8

float4 DepthParams : register(c0);
float4 Mode : register(c1);                    // x = modo debug
float4 GridParams : register(c2);              // xyz = frac(câmera / 1 m), w = 1 / (1 m)
row_major float4x4 InvViewProj : register(c3); // c3-c6
float4 ApplyParams : register(c7);             // x = força × (1 - fade), y = Darkness, z = tinta do céu
float4 FogParams : register(c8);               // x = início, y = 1 / (fim - início), z = potência
float4 SkyTint : register(c9);                 // rgb = cor do céu linear, normalizada pela luminância

float3 ReconstructPosition(float2 uv, float depth) {
    float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f);
    float4 pos = mul(clip, InvViewProj);
    return pos.xyz / pos.w;
}

// Inverso de LinearizeDepth: depth invertido do INTZ a partir da distância linear.
float DepthFromViewZ(float viewZ) {
    return (DepthParams.w / viewZ - DepthParams.x) / DepthParams.z;
}

float3 DebugDepth(float viewZ, bool sky) {
    if (sky)
        return 0.0f;
    float v = 1.0f - saturate(log2(max(viewZ, 1.0f)) / log2(DepthParams.y));
    return v;
}

float3 DebugWorldGrid(float2 uv, float viewZ, bool sky) {
    if (sky)
        return float3(0.1f, 0.1f, 0.2f);
    float3 rel = ReconstructPosition(uv, DepthFromViewZ(viewZ));
    float3 cells = rel * GridParams.w + GridParams.xyz;
    float3 f = frac(cells);
    float2 edge = min(f.xy, 1.0f - f.xy);
    float gridLine = any(edge < 0.04f) ? 1.0f : 0.0f;
    float band = frac(cells.z / 10.0f);
    float3 base = float3(f.x, f.y, band) * 0.6f;
    return lerp(base, 1.0f, gridLine);
}

float3 ShadowFactor(float light, float viewZ) {
    float s = lerp(1.0f, light, ApplyParams.x);

    // Névoa: a sombra some junto com o que a névoa encobre.
    float fog = saturate((viewZ - FogParams.x) * FogParams.y);
    fog = pow(fog, FogParams.z);
    s = lerp(s, 1.0f, fog);

    float k = lerp(1.0f - ApplyParams.y, 1.0f, s);
    // Na sombra, a luz que sobra é a do céu: tinge o escurecimento com a cor do céu.
    float3 tint = lerp(1.0f, SkyTint.rgb, ApplyParams.z * (1.0f - s));
    return k * tint;
}

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float2 mask = tex2Dlod(MaskBuffer, float4(input.uv, 0, 0)).rg;
    float light = mask.r;
    bool sky = mask.g > 0.999f;
    float viewZ = max(mask.g * DepthParams.y, DepthParams.x);

    if (Mode.x == 1.0f) {
        output.color = float4(DebugDepth(viewZ, sky), 1.0f);
    }
    else if (Mode.x == 2.0f) {
        output.color = float4(DebugWorldGrid(input.uv, viewZ, sky), 1.0f);
    }
    else if (Mode.x == 8.0f) {
        output.color = float4(tex2Dlod(EngineInput, float4(input.uv, 0, 0)).rgb, 1.0f);
    }
    else if (Mode.x >= 4.0f) {
        output.color = float4(light.xxx, 1.0f);
    }
    else if (sky) {
        output.color = float4(1.0f, 1.0f, 1.0f, 1.0f);  // o céu nunca escurece
    }
    else {
        float3 factor = Mode.x == 3.0f ? light.xxx : ShadowFactor(light, viewZ);
        output.color = float4(factor, 1.0f);
    }
    return output;
}

#endif
