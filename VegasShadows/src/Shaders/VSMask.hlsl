// Pass manual 1: máscara de sombra (R = luz, 1 = sem sombra; G = depth linear / far; B = raio da penumbra em
// unidades do mundo, D76). Alvo A16B16G16R16F.
// Reconstrói a posição a partir do INTZ, estima a normal por 3 amostras, escolhe a cascata pela
// distância ao centro de cada esfera, desloca a posição pela normal (normal offset) e amostra o
// retângulo da cascata no atlas com PCF 3x3 B-spline. Na faixa de transição mistura a cascata seguinte
// (lerp de duas amostras, cada cascata com o seu normal offset); no fim do alcance, fade pela distância à câmera.
// Raio da penumbra: o PCF guarda a média ponderada de (depth − stored) dos taps em sombra; vezes a profundidade da
// cascata (2R, projeção ortográfica linear) dá a distância receptor→oclusor d, e r = d · tan(α/2). O atlas guarda o z
// verdadeiro (D77), então d sai certo para os casters antes do near da cascata.
// Divisão 0/1 (D78): com SplitParams.y = 1, a cascata 0 guarda só os casters até X à frente da fatia dela. No receptor da
// cascata 0, a cascata 1 entra com os taps cujo z é menor que SplitParams.x (os casters que a 0 cortou): luz = mínimo das
// duas, e o raio vem da 0 quando ela tem oclusor. Com a 0 toda em sombra (e fora da transição), a 1 não é lida.
// Referências: VS hlsl/NewVegas/Effects/SunShadows.fx.hlsl:152-274, Shaders/Includes/Shadow.hlsl:63-64, :415-600.

#include "Common.hlsli"

#ifdef PS

sampler2D DepthBuffer : register(s0);
sampler2D ShadowAtlas : register(s1);

float4 DepthParams : register(c0);                // (near, far, far - near, near * far)
float4 Mode : register(c1);                       // x = modo debug, y = inclinação do normal offset (0 = 1 - N·L, 1 = sen θ), z = piso da inclinação,
                                                  // w = face de costas para o sol (0 = atlas, 1 = luz, 2 = sombra)
float4 ScreenSize : register(c2);                 // (w, h, 1/w, 1/h)
row_major float4x4 InvViewProj : register(c3);    // c3-c6: viewproj relativa à câmera, invertida
row_major float4x4 ShadowViewProj[4] : register(c7); // c7-c22: luz por cascata, relativa à câmera do efeito
float4 CascadeSphere[4] : register(c23);          // c23-c26: xyz = centro (relativo à câmera), w = raio
float4 SunData : register(c27);                   // xyz = direção do sol
float4 AtlasData : register(c28);                 // xy = 1/largura e 1/altura do atlas, z = bias, w = 1 se válido
float4 NormalOffset : register(c29);              // normal offset por cascata (unidades), x..w = cascatas 0..3
float4 CascadeParams : register(c30);             // x = largura da transição (HandoverBlend), y = alcance (fim da última fatia; o fade é radial, D51)
float4 CascadeFarSide : register(c31);            // x..w = 1 se a esfera da cascata está à frente da câmera (transição só do lado
                                                  // de longe, D36), 0 se centrada na câmera (transição em toda a volta, v0.2 passo 3)
float4 CascadeDarkness : register(c32);           // multiplicador da escuridão por cascata, x..w = cascatas 0..3 (D55)
float4 CascadeRect[4] : register(c33);            // c33-c36: retângulo da cascata no atlas, xy = canto em UV, zw = tamanho em UV (D55)
float4 CascadeDepthRange : register(c37);         // x..w = 2·raio das cascatas 0..3: faixa de z da ortográfica, em unidades (D76)
float4 PenumbraParams : register(c38);            // x = tan(α/2) (0 = B sempre 0), y = teto de d em unidades, zw livres (D76)
float4 SplitParams : register(c39);               // x = near da cascata 0 no z da cascata 1 (com margem), y = 1 divisão 0/1 ativa,
                                                  // z = escala do bias da cascata 0 (2R / faixa de z), w livre (D78)

static const float kNoSplit = 1e30f;              // zFar das amostras sem divisão: todo tap conta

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

// PCF 3x3 com pesos B-spline quadrática, preso ao retângulo da cascata. blockerDz: média ponderada de
// (depth − stored) nos taps em sombra, em z da cascata (0 se nenhum tap está em sombra). litFar e blockerDzFar: o mesmo
// contando só os taps com stored < zFar (D78; com zFar = kNoSplit, iguais aos de cima).
float ShadowPCF3x3(float2 uv, float depth, float4 rect, float zFar, out float blockerDz, out float litFar,
                   out float blockerDzFar) {
    float2 texW = AtlasData.xy;
    float2 uvLo = rect.xy + texW * 0.5f;
    float2 uvHi = rect.xy + rect.zw - texW * 0.5f;

    float2 p = uv / texW - 0.5f;
    float2 c = floor(p + 0.5f);
    float2 f = p - c;
    float3 wx = float3(0.5f * (0.5f - f.x) * (0.5f - f.x), 0.75f - f.x * f.x, 0.5f * (0.5f + f.x) * (0.5f + f.x));
    float3 wy = float3(0.5f * (0.5f - f.y) * (0.5f - f.y), 0.75f - f.y * f.y, 0.5f * (0.5f + f.y) * (0.5f + f.y));

    float lit = 0.0f;
    float dzSum = 0.0f;
    float occW = 0.0f;
    float litF = 0.0f;
    float dzSumF = 0.0f;
    float occWF = 0.0f;
    [unroll] for (int y = 0; y < 3; y++) {
        [unroll] for (int x = 0; x < 3; x++) {
            float2 tapUV = clamp((c + float2(x - 1, y - 1) + 0.5f) * texW, uvLo, uvHi);
            float stored = tex2Dlod(ShadowAtlas, float4(tapUV, 0, 0)).x;
            float w = wx[x] * wy[y];
            float occ = depth > stored ? 1.0f : 0.0f;
            lit += (1.0f - occ) * w;
            dzSum += occ * w * (depth - stored);
            occW += occ * w;
            float occF = stored < zFar ? occ : 0.0f;
            litF += (1.0f - occF) * w;
            dzSumF += occF * w * (depth - stored);
            occWF += occF * w;
        }
    }
    blockerDz = occW > 0.0f ? dzSum / max(occW, 1e-6f) : 0.0f;
    litFar = litF;
    blockerDzFar = occWF > 0.0f ? dzSumF / max(occWF, 1e-6f) : 0.0f;
    return lit;
}

float4x4 CascadeMatrix(float i) {
    return i < 0.5f ? ShadowViewProj[0] : (i < 1.5f ? ShadowViewProj[1] : (i < 2.5f ? ShadowViewProj[2] : ShadowViewProj[3]));
}

float4 CascadeRectOf(float i) {
    return i < 0.5f ? CascadeRect[0] : (i < 1.5f ? CascadeRect[1] : (i < 2.5f ? CascadeRect[2] : CascadeRect[3]));
}

// Luz (0..1) da cascata i no ponto pos + normal·offset; -1 se o ponto cai fora do retângulo dela.
// dist: distância receptor→oclusor em unidades (0 sem oclusor ou fora do retângulo). litFar e distFar: o mesmo só com os
// taps de z menor que zFar (D78); fora do retângulo, 1 e 0.
float SampleCascade(float3 pos, float3 normal, float offset, float i, float zFar, out float dist, out float litFar,
                    out float distFar) {
    dist = 0.0f;
    litFar = 1.0f;
    distFar = 0.0f;
    float3 posL = pos + normal * offset;
    float4 clip = mul(float4(posL, 1.0f), CascadeMatrix(i));
    float2 uv01 = float2(clip.x * 0.5f + 0.5f, 0.5f - clip.y * 0.5f);
    if (any(uv01 < 0.0f) || any(uv01 > 1.0f) || clip.z > 1.0f)
        return -1.0f;
    float4 rect = CascadeRectOf(i);
    float4 pick = float4(i == 0.0f, i == 1.0f, i == 2.0f, i == 3.0f);
    // Bias em clip z; na cascata 0 escalado pela faixa de z (olho recuado, D78) para valer as mesmas unidades do mundo.
    float bias = AtlasData.z * (i == 0.0f ? SplitParams.z : 1.0f);
    float blockerDz, blockerDzFar;
    float lit = ShadowPCF3x3(rect.xy + uv01 * rect.zw, clip.z - bias, rect, zFar, blockerDz, litFar, blockerDzFar);
    float range = dot(CascadeDepthRange, pick);
    dist = blockerDz * range;
    distFar = blockerDzFar * range;
    return lit;
}

// cascade, nDotL e blend saem para os modos debug 9 e 10; darkBlend é o peso efetivo da cascata seguinte (0 quando
// ela não cobre o ponto), para a escuridão por cascata (D55). blockerDist: distância receptor→oclusor (D76); na
// faixa de transição, média das duas cascatas pesada pela oclusão de cada uma e pelo blend.
// pos: posição relativa à câmera, reconstruída uma vez em Main (também serve ao fade do alcance).
float SunLight(float2 uv, float3 pos, float viewZ, out float cascade, out float nDotLOut, out float blendOut,
               out float darkBlend, out float blockerDist) {
    blockerDist = 0.0f;
    cascade = -1.0f;
    nDotLOut = 1.0f;
    blendOut = 0.0f;
    darkBlend = 0.0f;
    if (AtlasData.w < 0.5f)
        return 1.0f;

    // Primeira cascata (da Near para a Lod) cuja esfera contém o ponto.
    float dist = 0.0f;
    float radius = 0.0f;
    [unroll] for (int c = 3; c >= 0; c--) {
        float d = length(pos - CascadeSphere[c].xyz);
        if (d < CascadeSphere[c].w) {
            cascade = c;
            dist = d;
            radius = CascadeSphere[c].w;
        }
    }
    if (cascade < 0.0f)
        return 1.0f;

    float3 normal = ReconstructNormal(uv, pos, viewZ);
    float nDotLRaw = dot(normal, SunData.xyz);
    float nDotL = saturate(nDotLRaw);
    nDotLOut = nDotL;
    // Face de costas para o sol (D33, ajusta o D31). Mode.w: 0 = o atlas decide (até 0.0.23; o
    // resultado dependia da câmera: troca de cascata, offset máximo, saída do quadrante, 19º teste);
    // 1 = luz (D31, 0.0.24: a face ficava mais clara que o chão em sombra, porque o ambiente do jogo
    // e o apply não a deixam no mesmo nível); 2 = sombra cheia (padrão), o visual de antes sem
    // depender da câmera. A rampa fica abaixo de zero para o ruído da normal no chão com sol baixo
    // (N·L ≈ 0,05) não piscar.
    float facing = Mode.w < 0.5f ? 1.0f : smoothstep(-0.1f, -0.02f, nDotLRaw);
    float backLight = Mode.w > 1.5f ? 0.0f : 1.0f;
    float slope = Mode.y > 0.5f ? sqrt(saturate(1.0f - nDotL * nDotL)) : 1.0f - nDotL;
    // Piso: com o sol a pino, o plano voltado para ele tem inclinação ≈ 0 e ficava só com o bias
    // constante. Ali a normal ≈ direção do sol, então o piso age como bias de profundidade sem deslocar
    // a sombra de lado.
    slope = max(slope, Mode.z);

    // Faixa de transição no fim da esfera (VS Shadow.hlsl:63-64).
    float band = max(0.1f * radius, min(CascadeParams.x, radius));
    float blend = smoothstep(radius - band, radius, dist);
    // Só do lado de longe da esfera (D36): com a esfera mínima, o centro fica perto do fim da fatia e o
    // lado de perto da esfera passa rente ao near; ali a cascata seguinte não serve. Rampa de uma banda
    // antes do plano do centro, para não marcar os cantos da tela. Esfera centrada na câmera (v0.2, passo 3):
    // a seguinte é concêntrica e cobre toda a volta, então a restrição sai. Numa cascata guardada o centro é
    // câmera antiga − câmera atual, e o eixo seria a direção do deslocamento: cortaria a faixa do lado oposto.
    float3 center = cascade < 0.5f ? CascadeSphere[0].xyz
                  : (cascade < 1.5f ? CascadeSphere[1].xyz : (cascade < 2.5f ? CascadeSphere[2].xyz : CascadeSphere[3].xyz));
    float farSide = cascade < 0.5f ? CascadeFarSide.x
                  : (cascade < 1.5f ? CascadeFarSide.y : (cascade < 2.5f ? CascadeFarSide.z : CascadeFarSide.w));
    float3 axis = center / max(length(center), 1e-3f);
    blend *= lerp(1.0f, saturate(dot(pos - center, axis) / band + 1.0f), farSide);
    blendOut = cascade > 2.5f ? 0.0f : blend;

    float4 pick = float4(cascade == 0.0f, cascade == 1.0f, cascade == 2.0f, cascade == 3.0f);
    float offset0 = dot(NormalOffset, pick);
    if (cascade > 2.5f) {
        // Última cascata: sem fade na borda da esfera (ela anda com a câmera). A esfera contém a
        // fatia inteira, então o fim do alcance fica por conta do fade pela distância em Main.
        float litFarUnused, distFarUnused;
        float lit = SampleCascade(pos, normal, offset0 * slope, cascade, kNoSplit, blockerDist, litFarUnused, distFarUnused);
        return lerp(backLight, lit < 0.0f ? 1.0f : lit, facing);
    }

    // Cada cascata com o próprio offset: com o offset da anterior, a seguinte trazia a acne dela
    // para a faixa de transição (12º teste).
    float offset1 = dot(NormalOffset, pick.wxyz);  // cascata seguinte
    bool split = cascade < 0.5f && SplitParams.y > 0.5f;
    float d0, lit0Far, d0Far;
    float lit0 = SampleCascade(pos, normal, offset0 * slope, cascade, kNoSplit, d0, lit0Far, d0Far);
    lit0 = lit0 < 0.0f ? 1.0f : lit0;
    // A cascata seguinte entra na faixa de transição e, com a divisão 0/1, onde a 0 não está toda em sombra.
    if (!(blend > 0.0f || (split && lit0 > 1e-3f))) {
        blockerDist = d0;
        return lerp(backLight, lit0, facing);
    }
    // Um PCF só da cascata 1 serve às duas coisas: o lit completo para a faixa e o lit dos casters antes do plano.
    float d1, lit1Far, d1Far;
    float lit1 = SampleCascade(pos, normal, offset1 * slope, cascade + 1.0f, split ? SplitParams.x : kNoSplit, d1,
                               lit1Far, d1Far);
    if (split) {
        // Divisão 0/1 (D78): sem lacuna nem dupla contagem no mesmo raio do sol, então o mínimo junta as duas. O raio é o
        // do caster perto quando a 0 tem oclusor (d0 > 0 só com algum tap em sombra); senão, o do distante.
        d0 = d0 > 0.0f ? d0 : d1Far;
        lit0 = min(lit0, lit1Far);
    }
    blockerDist = d0;
    if (blend <= 0.0f)
        return lerp(backLight, lit0, facing);
    darkBlend = lit1 < 0.0f ? 0.0f : blend;
    // Média pesada pela oclusão de cada amostra e pelo blend: com max(d0, d1), um oclusor só da cascata seguinte
    // dava o raio inteiro já no começo da faixa, com a luz quase sem mudar (revisão da 0.6.11).
    float w0 = (1.0f - lit0) * (1.0f - blend);
    float w1 = lit1 < 0.0f ? 0.0f : (1.0f - lit1) * blend;
    blockerDist = (w0 + w1) > 1e-6f ? (d0 * w0 + d1 * w1) / max(w0 + w1, 1e-6f) : max(d0, d1);
    return lerp(backLight, lerp(lit0, lit1 < 0.0f ? lit0 : lit1, blend), facing);
}

PixelOutput Main(PixelInput input) {
    PixelOutput output;

    float depth = tex2Dlod(DepthBuffer, float4(input.uv, 0, 0)).r;
    float viewZ = LinearizeDepth(depth, DepthParams);

    float light = 1.0f;
    float cascade = -1.0f;
    float nDotL = 1.0f;
    float blend = 0.0f;
    float darkBlend = 0.0f;
    float blockerDist = 0.0f;
    if (depth > SkyDepth) {
        float3 pos = ReconstructPosition(input.uv, depth);
        light = SunLight(input.uv, pos, viewZ, cascade, nDotL, blend, darkBlend, blockerDist);
        // Escuridão por cascata (D55): na faixa de transição, misturada como as duas amostras (0 na última e onde a
        // seguinte não cobre o ponto).
        if (cascade >= 0.0f) {
            float4 pick = float4(cascade == 0.0f, cascade == 1.0f, cascade == 2.0f, cascade == 3.0f);
            float k = lerp(dot(CascadeDarkness, pick), dot(CascadeDarkness, pick.wxyz), darkBlend);
            light = lerp(1.0f, light, k);
        }
        // Fim do alcance: a sombra some nos últimos 20 % pela distância à câmera, e não pela borda
        // da esfera (que anda com a câmera e dava pop-in nas encostas distantes). Distância euclidiana,
        // e não viewZ (D51, 0.1.15): viewZ = r·cos θ, e nos cantos da tela a sombra ia até ~1,62× o
        // alcance; girar parado levava a encosta do canto ao centro e a sombra apagava.
        light = lerp(light, 1.0f, smoothstep(0.8f * CascadeParams.y, CascadeParams.y, length(pos)));
    }

    if (Mode.x == 3.0f && depth > SkyDepth) {
        // Xadrez de 64 px só na geometria: deve aparecer por baixo da água, do vidro e das partículas.
        float2 cell = floor(input.uv * ScreenSize.xy / 64.0f);
        light = fmod(cell.x + cell.y, 2.0f) < 1.0f ? 1.0f : 0.35f;
    }
    else if (Mode.x == 7.0f) {
        light *= cascade < 0.0f ? 1.0f : 0.85f - 0.15f * cascade;  // tom por cascata: 0,85 / 0,7 / 0,55 / 0,4
    }
    else if (Mode.x == 9.0f) {
        light = depth > SkyDepth ? nDotL : 1.0f;  // N·L da normal reconstruída, sem sombra
    }
    else if (Mode.x == 10.0f) {
        // Tom por cascata sem a sombra; branco na faixa de transição.
        light = cascade < 0.0f ? 1.0f : (blend > 0.0f ? 1.0f : 0.85f - 0.15f * cascade);
    }

    // Raio da penumbra em unidades do mundo (D76); céu e pixels sem oclusor ficam com 0. Os modos debug não mexem nele.
    float radius = min(max(blockerDist, 0.0f), PenumbraParams.y) * PenumbraParams.x;
    output.color = float4(light, saturate(viewZ / DepthParams.y), radius, 1.0f);
    return output;
}

#endif
