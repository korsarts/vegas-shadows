#pragma once
// Cache da camada estática das cascatas 1-3 (v0.2, passo 5; D48, D49). Um R32F do tamanho do atlas, com os
// mesmos quadrantes (o 0 fica sem uso), guarda o desenho das origens estáticas (estáticos parados, terreno, LOD)
// feito com a cascata congelada. A cada recomposição a camada é copiada para o quadrante do atlas (cor e depth),
// e os dinâmicos são desenhados por cima com a mesma matriz. A camada é redesenhada quando fica velha (sol,
// câmera, raio), quando a grade de células muda ou quando um evento numa ref parada cai na caixa dela, no máximo
// uma por frame (todas num redesenho completo).

#include "FrameStats.hpp"
#include "ShadowFrame.hpp"

#include <d3d9.h>

namespace StaticCache {

constexpr uint32_t kLayerMask = 0xE;  // cascatas 1-3

// Garante o R32F do tamanho do atlas (cria ou recria). false = sem cache neste frame (falha já registrada;
// sem nova tentativa até Release).
bool Ensure(uint32_t auiWidth, uint32_t auiHeight);
// Libera o recurso e invalida as camadas (reset do device, atlas recriado, cache desligado).
void Release();
// Invalida as camadas (opção que muda o conteúdo estático): o próximo frame redesenha todas (kFull_Cache).
void Invalidate();
IDirect3DSurface9* Surface();

// As 3 camadas têm desenho válido.
bool AllDrawn();
// Cascata congelada da camada i (a matriz com que ela foi desenhada).
const ShadowCascade& Frozen(uint32_t i);
// Camadas a redesenhar neste frame. abFull: redesenho completo (todas). auiScheduled: cascatas da agenda deste frame
// (desempate). aucStale: StaleReason de cada cascata congelada contra a nova. arReasons recebe o motivo de cada uma.
uint32_t Choose(bool abFull, uint32_t auiScheduled, const uint8_t (&aucStale)[kCascadeCount], uint32_t auiFrame,
                uint8_t (&arReasons)[kCascadeCount]);
// Eventos de ref vistos na travessia deste frame: sujam essas camadas (redesenho a partir do próximo frame).
void MarkEvents(uint32_t auiMask, uint32_t auiFrame);
// Camadas de auiMask redesenhadas com as cascatas de arFrame; auiDraws: casters de cada uma.
void OnLayersDrawn(uint32_t auiMask, const ShadowFrame& arFrame, const uint32_t (&auiDraws)[kCascadeCount]);
// Draws estáticos que a cópia das camadas de auiCopied (fora as redesenhadas, auiDrawn) evitou.
uint32_t AvoidedDraws(uint32_t auiCopied, uint32_t auiDrawn);

// Shader da cópia (VSCacheCopy); recarregado com os do atlas.
bool LoadShaders();
// Copia as cascatas de auiMask do cache para o atlas (retângulos de arLayout): RT e depth do atlas já ligados pelo
// chamador, que também restaura o viewport. Escreve a cor e o depth (ZFUNC ALWAYS); todo o resto do estado tocado é
// restaurado.
void Copy(uint32_t auiMask, const AtlasLayout& arLayout);

} // namespace StaticCache
