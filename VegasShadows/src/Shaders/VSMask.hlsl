// Pass manual 1: máscara de sombra (R = luz, 1 = sem sombra; G = depth linear / far).
// Reconstrói a posição a partir do INTZ, estima a normal por 3 amostras, desloca a posição pela
// normal (normal offset) e amostra a cascata Near com PCF 3x3 B-spline.
// Referências: VS hlsl/NewVegas/Effects/SunShadows.fx.hlsl:152-274, Shaders/Includes/Shadow.hlsl:528-600.

#include "Common.hlsli"

#ifdef PS

sampler2D DepthBuffer : register(s0);
sampler2D ShadowAtlas : register(s1);

float4 DepthParams : register(c0);                // (near, far, far - near, near * far)
float4 Mode : register(c1);                       // x = modo debug
float4 ScreenSize : register(c2);                 // (w, h, 1/w, 1/h)
row_major float4x4 InvViewProj : register(c3);    // c3-c6: viewproj relativa à câmera, invertida
row_major float4x4 ShadowViewProj : register(c7); // c7-c10: luz, relativa à câmera do efeito
float4 CascadeSphere : register(c11);             // xyz = centro (relativo à câmera), w = raio
float4 SunData : register(c12);                   // xyz = direção do sol, w = normal offset (unidades)
float4 AtlasData : register(c13);                 // x = 1/lado do atlas, y = escala do quadrante, z = bias, w = 1 se válido

float3 ReconstructPosition(float2 uv, float depth) {
    float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f);
    float4 pos = mul(clip, InvViewProj);
    return pos.xyz / pos.w;
}

// Normal por reconstrução: em cada eixo, o vizinho de menor diferença de profundidade
// (evita o erro de ddx/ddy nas bordas).
float3 ReconstructNormal(float2 uv, float3 center, float centerZ) {
    float2 dx = float2(ScreenSize.z, 0.0f);
    float2 dy = float2(0.0f, ScreenSize.w);

    float dR = tex2Dlod(DepthBuffer, float4(uv + dx, 0, 0)).r;
    float dL = tex2Dlod(DepthBuffer, float4(uv - dx, 0, 0)).r;
    float dD = tex2Dlod(DepthBuffer, float4(uv + dy, 0, 0)).r;
    float dU = tex2Dlod(DepthBuffer, float4(uv - dy, 0, 0)).r;

    float zR = LinearizeDepth(dR, DepthParams);
    float zL = LinearizeDepth(dL, DepthParams);
    float zD = LinearizeDepth(dD, DepthParams);
    float zU = LinearizeDepth(dU, DepthParams);

    float3 ddxP = abs(zR - centerZ) < abs(zL - centerZ)
                ? ReconstructPosition(uv + dx, dR) - center
                : center - ReconstructPosition(uv - dx, dL);
    float3 ddyP = abs(zD - centerZ) < abs(zU - centerZ)
                ? ReconstructPosition(uv + dy, dD) - center
                : center - ReconstructPosition(uv - dy, dU);

    float3 n = normalize(cross(ddyP, ddxP));
    return dot(n, center) > 0.0f ? -n : n;  // virada para a câmera
}

// PCF 3x3 com pesos B-spline quadrática, preso ao quadrante da cascata.
float ShadowPCF3x3(float2 uv, float depth, float2 quad) {
    float texW = AtlasData.x;
    float2 uvLo = quad + texW * 0.5f;
    float2 uvHi = quad + AtlasData.y - texW * 0.5f;

    float2 p = uv / texW - 0.5f;
    float2 c = floor(p + 0.5f);
    float2 f = p - c;
    float3 wx = float3(0.5f * (0.5f - f.x) * (0.5f - f.x), 0.75f - f.x * f.x, 0.5f * (0.5f + f.x) * (0.5f + f.x));
    float3 wy = float3(0.5f * (0.5f - f.y) * (0.5f - f.y), 0.75f - f.y * f.y, 0.5f * (0.5f + f.y) * (0.5f + f.y));

    float lit = 0.0f;
    [unroll] for (int y = 0; y < 3; y++) {
        [unroll] for (int x = 0; x < 3; x++) {
            float2 tapUV = clamp((c + float2(x - 1, y - 1) + 0.5f) * texW, uvLo, uvHi);
            float stored = tex2Dlod(ShadowAtlas, float4(tapUV, 0, 0)).x;
            lit += (depth <= stored ? 1.0f : 0.0f) * wx[x] * wy[y];
        }
    }
    return lit;
}

float SunLight(float2 uv, float depth, float viewZ, out float inside) {
    inside = 0.0f;
    if (AtlasData.w < 0.5f)
        return 1.0f;

    float3 pos = ReconstructPosition(uv, depth);
    float dist = length(pos - CascadeSphere.xyz);
    if (dist >= CascadeSphere.w)
        return 1.0f;
    inside = 1.0f;

    float3 normal = ReconstructNormal(uv, pos, viewZ);
    float nDotL = dot(normal, SunData.xyz);
    float3 posL = pos + normal * (SunData.w * saturate(1.0f - nDotL));

    float4 clip = mul(float4(posL, 1.0f), ShadowViewProj);
    float2 uv01 = float2(clip.x * 0.5f + 0.5f, 0.5f - clip.y * 0.5f);
    if (any(uv01 < 0.0f) || any(uv01 > 1.0f) || clip.z > 1.0f)
        return 1.0f;

    float lit = ShadowPCF3x3(uv01 * AtlasData.y, clip.z - AtlasData.z, float2(0.0f, 0.0f));

    // Últimos 10% da esfera: volta suavemente para 1 (só há uma cascata na Fase 2).
    float edge = smoothstep(CascadeSphere.w * 0.9f, CascadeSphere.w, dist);
    return lerp(lit, 1.0f, edge);
}

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float depth = tex2Dlod(DepthBuffer, float4(input.uv, 0, 0)).r;
    float viewZ = LinearizeDepth(depth, DepthParams);

    float light = 1.0f;
    float inside = 0.0f;
    if (depth > SkyDepth)
        light = SunLight(input.uv, depth, viewZ, inside);

    if (Mode.x == 3.0f && depth > SkyDepth) {
        // Xadrez de 64 px só na geometria: deve aparecer por baixo da água, do vidro e das partículas.
        float2 cell = floor(input.uv * ScreenSize.xy / 64.0f);
        light = fmod(cell.x + cell.y, 2.0f) < 1.0f ? 1.0f : 0.35f;
    }
    else if (Mode.x == 7.0f) {
        light *= lerp(1.0f, 0.7f, inside);  // área coberta pela cascata
    }

    output.color = float4(light, saturate(viewZ / DepthParams.y), 0.0f, 1.0f);
    return output;
}

#endif
