// Pass manual 2: acúmulo temporal da máscara (D34). Reprojeta o histórico (saída deste pass no frame
// anterior) pela posição reconstruída e pela viewproj anterior, e mistura com a máscara atual:
//   R = lerp(atual, histórico preso ao mín/máx 3x3 da máscara atual, α),  G = depth linear / far atual,
//   B = raio da penumbra da máscara atual (passa direto, sem acúmulo; D76).
// O atlas muda um pouco a cada frame (sol contínuo, cascatas andando com a câmera); o acúmulo
// transforma a cintilação das bordas numa transição suave. Fica antes do blur: o histórico não é
// borrado de novo a cada frame.
// Histórico com bilinear manual (samplers POINT): cada tap só conta se a profundidade dele bater com
// a esperada (rejeição de desoclusão); sem tap válido, vale a máscara atual.
// Modo debug 11: 1 = histórico aceito, 0,5 = cortado pelo clamp, 0 = rejeitado.

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);     // máscara atual: R = luz, G = viewZ / far, B = raio da penumbra
sampler2D HistoryBuffer : register(s1);  // saída deste pass no frame anterior (mesmo formato)

float4 DepthParams : register(c0);                // (near, far, far - near, near * far)
float4 TemporalParams : register(c1);             // x = peso do histórico (α), y = limiar de rejeição relativo,
                                                  // z = modo debug, w = 1 se o histórico é válido
float4 ScreenSize : register(c2);                 // (w, h, 1/w, 1/h)
row_major float4x4 InvViewProj : register(c3);    // c3-c6: viewproj atual relativa à câmera, invertida
row_major float4x4 PrevViewProj : register(c7);   // c7-c10: viewproj anterior, relativa à câmera atual

// Inverso de LinearizeDepth: depth invertido do INTZ a partir da distância linear.
float DepthFromViewZ(float viewZ) {
    return (DepthParams.w / viewZ - DepthParams.x) / DepthParams.z;
}

float3 ReconstructPosition(float2 uv, float depth) {
    float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f);
    float4 pos = mul(clip, InvViewProj);
    return pos.xyz / pos.w;
}

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float3 center = tex2Dlod(MaskBuffer, float4(input.uv, 0, 0)).rgb;
    output.color = float4(center.r, center.g, center.b, 1.0f);

    float mode = TemporalParams.z;
    bool shadowMode = mode == 0.0f || mode == 5.0f || mode == 6.0f || mode == 7.0f || mode == 11.0f || mode == 12.0f;
    if (!shadowMode)
        return output;
    if (center.g > 0.999f || TemporalParams.w < 0.5f) {
        if (mode == 11.0f)
            output.color.r = center.g > 0.999f ? 1.0f : 0.0f;
        return output;
    }

    // Posição atual (relativa à câmera atual) e onde ela estava na tela do frame anterior.
    float viewZ = max(center.g * DepthParams.y, DepthParams.x);
    float3 pos = ReconstructPosition(input.uv, DepthFromViewZ(viewZ));
    float4 prevClip = mul(float4(pos, 1.0f), PrevViewProj);

    float history = center.r;
    float accepted = 0.0f;  // 0 = rejeitado, 0,5 = cortado pelo clamp, 1 = aceito
    if (prevClip.w > 1e-4f) {
        float2 prevUV = float2(prevClip.x, -prevClip.y) / prevClip.w * 0.5f + 0.5f;
        float prevDepth = saturate(prevClip.z / prevClip.w);
        float expectedG = LinearizeDepth(max(prevDepth, 1e-7f), DepthParams) / DepthParams.y;

        if (all(prevUV >= 0.0f) && all(prevUV <= 1.0f) && expectedG < 0.999f) {
            // Bilinear manual entre os 4 texels vizinhos, com peso zero nos de outra profundidade.
            float2 p = prevUV * ScreenSize.xy - 0.5f;
            float2 base = floor(p);
            float2 f = p - base;
            float sum = 0.0f;
            float weightSum = 0.0f;
            [unroll] for (int y = 0; y < 2; y++) {
                [unroll] for (int x = 0; x < 2; x++) {
                    float2 tapUV = (base + float2(x, y) + 0.5f) * ScreenSize.zw;
                    float2 h = tex2Dlod(HistoryBuffer, float4(tapUV, 0, 0)).rg;
                    float w = (x == 0 ? 1.0f - f.x : f.x) * (y == 0 ? 1.0f - f.y : f.y);
                    bool inside = all(tapUV > 0.0f) && all(tapUV < 1.0f);
                    float diff = abs(h.g - expectedG) / max(expectedG, 1e-6f);
                    w *= (inside && diff <= TemporalParams.y) ? 1.0f : 0.0f;
                    sum += h.r * w;
                    weightSum += w;
                }
            }
            if (weightSum > 1e-3f) {
                history = sum / weightSum;
                accepted = 1.0f;
            }
        }
    }

    if (accepted > 0.0f) {
        // Clamp pela vizinhança 3x3 da máscara atual: corta o rastro de sombras que se moveram
        // (atores andando, folhagem ao vento).
        float lo = center.r;
        float hi = center.r;
        [unroll] for (int y = -1; y <= 1; y++) {
            [unroll] for (int x = -1; x <= 1; x++) {
                if (x == 0 && y == 0)
                    continue;
                float2 s = tex2Dlod(MaskBuffer, float4(input.uv + float2(x, y) * ScreenSize.zw, 0, 0)).rg;
                if (s.g > 0.999f)
                    continue;  // céu não entra na vizinhança
                lo = min(lo, s.r);
                hi = max(hi, s.r);
            }
        }
        float clamped = clamp(history, lo, hi);
        if (abs(clamped - history) > 0.05f)
            accepted = 0.5f;
        output.color.r = lerp(center.r, clamped, TemporalParams.x);
    }

    if (mode == 11.0f)
        output.color.r = accepted;
    return output;
}

#endif
