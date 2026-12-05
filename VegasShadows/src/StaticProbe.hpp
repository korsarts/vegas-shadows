#pragma once
// Sonda da camada estática (v0.2, passo 4, diagnóstico; só com iVSFrameStats). Uma "camada virtual" por cascata
// 1-3 simula o cache do passo 5: congela a cascata, guarda o hash das geometrias estáticas e, a cada sonda (uma
// cascata a cada kProbeInterval frames, em rodízio), diz se a camada seria redesenhada e por quê (sol, raio,
// câmera, células, hash, redesenho completo). Mede o custo da validação e o que muda quando o hash muda.
// Não desenha nada e não toca no device.

#include "CasterWalk.hpp"
#include "ShadowFrame.hpp"

namespace StaticProbe {

// Depois do atlas do frame. arFrame: o frame novo, com as 4 cascatas calculadas neste frame; abFull: o atlas
// inteiro foi redesenhado (invalida as camadas); arOptions: as opções da travessia principal.
void Run(const ShadowFrame& arFrame, bool abFull, const CasterWalk::Options& arOptions);
// Reset do device, atlas recriado: as camadas deixam de valer.
void Invalidate();
// Escreve as linhas [estática] do intervalo e zera os contadores. afSeconds: duração do intervalo.
void Flush(double afSeconds);

} // namespace StaticProbe
