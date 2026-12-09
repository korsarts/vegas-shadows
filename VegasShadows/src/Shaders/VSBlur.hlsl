// Passes manuais 2 e 3: blur separável da máscara (H e depois V).
// Penumbra variável ligada (PenumbraParams.x = 1, D76): por pixel, (1) dilatação por alcance: o raio R (em unidades
// do mundo, canal B) é o maior entre o próprio e o de cada vizinho na direção do pass cuja penumbra chega até aqui
// (bj² >= distância²), preso a [MinPx, MaxPx] em px; (2) gaussiana com σ = R/2 e peso pela distância em mundo entre
// as posições reconstruídas (bilateral, respeita a perspectiva, não depende da cascata). O H grava o R dilatado no B
// (A16B16G16R16F); o V dilata a partir dele (caixa 2D) e grava em G16R16F.
// Piso da gaussiana: o peso de cada tap é no mínimo o de uma gaussiana em px com σ = MinPx/2 e a rejeição por
// profundidade relativa do caminho antigo. Sem ele, no chão em ângulo rasante a distância em mundo entre vizinhos na
// vertical passa de R, e a borda perto do caster ficava sem suavização (degraus do PCF, halos de MSAA).
// Os passos são arredondados a texels inteiros (sampler POINT), para a posição reconstruída ser a do texel lido.
// Ajuste ao vivo (Fase 5, c4 BlurTune): número de taps da dilatação e da gaussiana, tolerância de profundidade e a
// curva do espaçamento da dilatação: o tap j fica a MaxPx·(j/n)^curva px (1 = linear, o padrão desde o 63º teste,
// com menos cintilação; 2 = quadrático: taps densos perto da borda e esparsos no alcance máximo).
// Dilatação só no lado aceso (ViewParams.w = 1, o padrão desde o 62º teste): o pixel em sombra (luz < 0,5) usa o
// próprio raio e só o aceso herda o do vizinho, então a sombra perto continua nítida dentro de uma penumbra larga.
// Com iVSDebugSkip 8 (ViewParams.w = 0), todo pixel dilata pelo máximo. O teste usa a luz antes do blur nos dois
// passes: o H a passa ao V no canal A.
// Desligada: 7 amostras por eixo (binomial 1-6-15-20-15-6-1) com peso pela diferença de profundidade relativa
// (G = depth linear / far): rejeição binária acima de DebugParams.z (estilo DepthBlur do VS,
// Effects/Includes/BlurDepth.hlsl) e queda exponencial com a nitidez abaixo dela. Repassa o B do centro.
// Modos debug, só no pass V (o H só repassa, menos no 12): 4 = atlas inteiro (4 cascatas, 2x2) no quadrado esquerdo
// da tela, 5 = máscara sem blur, 12 = raio da penumbra dilatado em px / MaxPx (o blur roda normalmente; desligado, o B
// cru). O Apply só lê esta saída (luz em R, profundidade linear em G), por isso a visualização sai daqui.

#include "Common.hlsli"

#ifdef PS

sampler2D MaskBuffer : register(s0);
sampler2D ShadowAtlas : register(s1);

float4 BlurParams : register(c0);  // xy = passo (1 texel em x OU em y), z = nitidez, w = 1 no pass V (final)
float4 DebugParams : register(c1); // x = modo debug, y = aspecto da tela (w/h) × altura/largura do atlas, z = limiar de rejeição, w = 1 se há atlas
float4 PenumbraParams : register(c2); // x = 1 se o blur de raio variável está ligado, y = raio mínimo (px), z = raio máximo (px), w = far
float4 ViewParams : register(c3);     // x = tan(fovX/2), y = tan(fovY/2), z = mundo por px a 1 unidade de distância, w = 1 na dilatação só no lado aceso
float4 BlurTune : register(c4);       // x = taps da dilatação por lado (2-16), y = taps da gaussiana por lado (2-12), z = tolerância de profundidade (fração de z), w = curva da dilatação

static const float Weights[4] = { 0.3125f, 0.234375f, 0.09375f, 0.015625f };
static const int   kMaxDilTaps   = 16; // teto dos taps da dilatação por lado (BlurTune.x)
static const int   kMaxGaussTaps = 12; // teto dos taps da gaussiana por lado (BlurTune.y)
static const float kLitLimit  = 0.5f;   // variante do lado aceso: abaixo disto o pixel conta como em sombra

// Espaço de vista sem rotação: só serve para distâncias.
float3 ViewPos(float2 uv, float z) {
    return float3((uv.x * 2.0f - 1.0f) * ViewParams.x, (1.0f - uv.y * 2.0f) * ViewParams.y, 1.0f) * z;
}

// Distância ao quadrado com tolerância de profundidade: G é fp16 (erro relativo ~2^-11), então diferenças de z
// abaixo de z·BlurTune.z (padrão 2^-10) contam como 0 (senão o peso fica ruidoso no chão distante).
float Dist2(float3 a, float3 b, float z) {
    float3 d = a - b;
    float dz = max(abs(d.z) - z * BlurTune.z, 0.0f);
    return dot(d.xy, d.xy) + dz * dz;
}

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float4 centerA = tex2Dlod(MaskBuffer, float4(input.uv, 0, 0));
    float3 center  = centerA.rgb;
    output.color = float4(center.r, center.g, center.b, 1.0f);

    bool final = BlurParams.w > 0.5f;
    bool soft  = PenumbraParams.x > 0.5f;
    if (DebugParams.x == 4.0f || DebugParams.x == 5.0f || (DebugParams.x >= 9.0f && !(soft && DebugParams.x == 12.0f))) {
        if (final && DebugParams.x == 4.0f) {
            float2 square = float2(input.uv.x * DebugParams.y, input.uv.y);
            float stored = tex2Dlod(ShadowAtlas, float4(square, 0, 0)).x;
            output.color.r = (square.x > 1.0f || DebugParams.w < 0.5f) ? 0.25f : stored;
        }
        else if (final && DebugParams.x == 12.0f) {
            // Desligado: B cru em px no ponto (mundo por px = z · ViewParams.z), normalizado pelo máximo.
            float wpp = max(center.g * PenumbraParams.w * ViewParams.z, 1e-6f);
            output.color.r = center.g > 0.999f ? 0.0f : saturate(center.b / (PenumbraParams.z * wpp));
        }
        return output;
    }
    if (center.g > 0.999f) {
        if (final && DebugParams.x == 12.0f)
            output.color.r = 0.0f;
        return output;  // céu
    }

    if (soft) {
        float  z   = center.g * PenumbraParams.w;
        float  wpp = max(z * ViewParams.z, 1e-6f);  // mundo por px no ponto
        float3 P   = ViewPos(input.uv, z);

        // 1) Dilatação por alcance.
        float R   = center.b;
        float raw = final ? centerA.a : center.r;  // luz antes do blur (o H grava em A)
        if (!(ViewParams.w > 0.5f && raw < kLitLimit)) {
            float dilN = BlurTune.x;
            [loop] for (int j = 1; j <= kMaxDilTaps; j++) {
                if ((float)j > dilN)
                    break;
                float  tj   = j / dilN;
                tj = BlurTune.w == 1.0f ? tj : pow(tj, BlurTune.w);  // curva 1 sem o pow aproximado: offsets da 0.6.14
                float2 offj = BlurParams.xy * max(round(PenumbraParams.z * tj), (float)j);
                [unroll] for (int side = -1; side <= 1; side += 2) {
                    float2 uvj = input.uv + offj * side;
                    float3 s   = tex2Dlod(MaskBuffer, float4(uvj, 0, 0)).rgb;
                    if (s.g <= 0.999f && s.b * s.b >= Dist2(ViewPos(uvj, s.g * PenumbraParams.w), P, z))
                        R = max(R, s.b);
                }
            }
        }
        R = clamp(R, PenumbraParams.y * wpp, PenumbraParams.z * wpp);

        // 2) Gaussiana em mundo (σ = R/2).
        float invR2       = 2.0f / (R * R);
        float invMin2     = 2.0f / max(PenumbraParams.y * PenumbraParams.y, 1e-4f);  // piso em px²
        float gaussN      = BlurTune.y;
        float gaussStepPx = max(R / (wpp * gaussN), 1.0f);
        float sum         = center.r;
        float weightSum   = 1.0f;
        [loop] for (int k = 1; k <= kMaxGaussTaps; k++) {
            if ((float)k > gaussN)
                break;
            float offPx = max(round(gaussStepPx * k), (float)k);
            float wFloor = exp(-offPx * offPx * invMin2);
            [unroll] for (int side = -1; side <= 1; side += 2) {
                float2 uvk = input.uv + BlurParams.xy * (offPx * side);
                float2 s   = tex2Dlod(MaskBuffer, float4(uvk, 0, 0)).rg;
                float  rel = abs(s.g - center.g) / max(center.g, 1e-5f);
                float  w   = exp(-Dist2(ViewPos(uvk, s.g * PenumbraParams.w), P, z) * invR2);
                w = max(w, rel <= DebugParams.z ? wFloor : 0.0f);
                w = s.g > 0.999f ? 0.0f : w;
                sum       += s.r * w;
                weightSum += w;
            }
        }

        output.color.r = sum / weightSum;
        output.color.b = final ? 0.0f : R;
        output.color.a = final ? 1.0f : center.r;
        if (final && DebugParams.x == 12.0f)
            output.color.r = saturate(R / (PenumbraParams.z * wpp));
        return output;
    }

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
