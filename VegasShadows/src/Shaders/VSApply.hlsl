// Pass 2: aplica a máscara (já com blur) sobre a cena.
//  - modos 0 e 3, blend: devolve o fator de sombra; o blend multiplicativo (cena × saída) faz o resto;
//  - modos 0 e 3, cópia (plano B): lê a cópia da cena e multiplica aqui;
//  - modo 1: depth linear;  modo 2: grade de 1 m fixa no mundo;
//  - modo 4: atlas (quadrante Near à esquerda);  modo 5: máscara crua;  modos 6 e 7: máscara após o blur.
// Fator de sombra: força × fade, atenuação pela névoa, Darkness e tinta do céu
// (VS Effects/ShadowsExteriors.fx.hlsl:55-95, adaptado ao blend: sem ler a cor da cena).

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);   // após o blur
sampler2D DepthBuffer : register(s1);
sampler2D SceneCopy : register(s2);
sampler2D ShadowAtlas : register(s3);
sampler2D RawMask : register(s4);      // antes do blur

float4 DepthParams : register(c0);
float4 Mode : register(c1);                    // x = modo debug, y = 1 se usa a cópia da cena
float4 GridParams : register(c2);              // xyz = frac(câmera / 1 m), w = 1 / (1 m)
row_major float4x4 InvViewProj : register(c3); // c3-c6
float4 ApplyParams : register(c7);             // x = força × (1 - fade), y = Darkness, z = tinta do céu, w = aspecto (w/h)
float4 FogParams : register(c8);               // x = início, y = 1 / (fim - início), z = potência
float4 SkyTint : register(c9);                 // rgb = cor do céu linear, normalizada pela luminância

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
    float3 cells = rel * GridParams.w + GridParams.xyz;
    float3 f = frac(cells);
    float2 edge = min(f.xy, 1.0f - f.xy);
    float gridLine = any(edge < 0.04f) ? 1.0f : 0.0f;
    float band = frac(cells.z / 10.0f);
    float3 base = float3(f.x, f.y, band) * 0.6f;
    return lerp(base, 1.0f, gridLine);
}

// Atlas no quadrado esquerdo da tela (lado = altura), só o quadrante Near.
float3 DebugAtlas(float2 uv) {
    float2 square = float2(uv.x * ApplyParams.w, uv.y);
    if (square.x > 1.0f)
        return float3(0.15f, 0.0f, 0.15f);
    float stored = tex2Dlod(ShadowAtlas, float4(square * 0.5f, 0, 0)).x;
    return stored >= 1.0f ? float3(0.2f, 0.3f, 0.5f) : stored.xxx;
}

float3 ShadowFactor(float light, float depth) {
    float s = lerp(1.0f, light, ApplyParams.x);

    // Névoa: a sombra some junto com o que a névoa encobre.
    float viewZ = LinearizeDepth(depth, DepthParams);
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

    float depth = tex2Dlod(DepthBuffer, float4(input.uv, 0, 0)).r;

    if (Mode.x == 1.0f) {
        output.color = float4(DebugDepth(depth), 1.0f);
    }
    else if (Mode.x == 2.0f) {
        output.color = float4(DebugWorldGrid(input.uv, depth), 1.0f);
    }
    else if (Mode.x == 4.0f) {
        output.color = float4(DebugAtlas(input.uv), 1.0f);
    }
    else if (Mode.x == 5.0f) {
        output.color = float4(tex2Dlod(RawMask, float4(input.uv, 0, 0)).rrr, 1.0f);
    }
    else if (Mode.x >= 6.0f) {
        output.color = float4(tex2Dlod(MaskBuffer, float4(input.uv, 0, 0)).rrr, 1.0f);
    }
    else {
        float light = tex2Dlod(MaskBuffer, float4(input.uv, 0, 0)).r;
        float3 factor = (Mode.x == 3.0f || depth <= SkyDepth) ? light.xxx : ShadowFactor(light, depth);
        if (Mode.y > 0.5f) {
            float4 scene = tex2D(SceneCopy, input.uv);
            output.color = float4(scene.rgb * factor, scene.a);
        }
        else {
            output.color = float4(factor, 1.0f);
        }
    }
    return output;
}

#endif
