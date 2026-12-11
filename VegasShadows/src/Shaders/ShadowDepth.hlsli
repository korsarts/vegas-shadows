// Profundidade dos shaders de atlas (D77).
// O atlas R32F guarda o z verdadeiro da luz, negativo para os casters entre o sol e o plano near da cascata
// (antes, o pancaking os prendia em 0 e a distância do blocker se perdia). O D24 só aceita [0, 1]: o z
// rasterizado passa por uma compressão monotônica que leva [0, 1] a [ε, 1] e os negativos a (0, ε]. Entre os
// casters presos, ganha o mais perto do sol, como num mapa de sombra comum (antes ganhava o último desenhado).
// A cópia do cache (VSCacheCopy) refaz o depth com a mesma função.

static const float kRasterEpsilon = 1e-3f;

// Cada ramo preso ao próprio domínio: o fxc troca o ?: por uma mistura aritmética dos dois, e ε / (1 − z) sem o
// min explodia perto de z = 1 (NaN em z = 1, perda de precisão logo abaixo).
float RasterZ(float z) {
    float front = kRasterEpsilon + (1.0f - kRasterEpsilon) * max(z, 0.0f);
    float behind = kRasterEpsilon / (1.0f - min(z, 0.0f));
    return z >= 0.0f ? front : behind;
}

#ifdef VS
// Modo do depth por lote (D78): (1, 0) aplica o RasterZ; (0, 1) rasteriza o z verdadeiro, e o clipping corta o que passa
// do near (cascata 0 com a divisão 0/1: os casters além de X ficam para a cascata 1). O registrador vem logo depois dos
// ossos do skinned e acompanha kRasterReg em CasterDraw.cpp. Dois produtos por 0 ou 1 são exatos; o lerp virava
// z + x·(RasterZ − z) e perdia os bits do RasterZ pequeno dos casters muito antes do near (revisão da 0.6.12).
float4 RasterParams : register(c129);

float AtlasRasterZ(float z) {
    return RasterZ(z) * RasterParams.x + z * RasterParams.y;
}
#endif
