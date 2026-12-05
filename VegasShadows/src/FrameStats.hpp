#pragma once
// Contadores das verificações da Fase 1, escritos no log a cada ~600 frames (iVSFrameStats):
// o efeito roda em todo frame? o hook roda mais de uma vez por frame (cubemap do RTR)?
// qual projeção chega ao efeito (FOV do mundo ou do viewmodel)?

#include "Gamebryo/NiPoint3.hpp"

class NiCamera;
struct _D3DMATRIX;
struct ShadowFrame;
namespace CasterWalk { struct Stats; }

namespace FrameStats {

uint32_t CurrentFrameID();

void OnHook(bool abDrewAtlas, bool abBlockedByLock, bool abMainCamera);
// arProj/arView: matrizes usadas pelo efeito; arViewCamPos: posição da câmera no mundo (NiCamera)
// usada pela grade; apCamera: BSShaderManager::pCamera; abRenderPerspective: a projeção ainda era a do
// mundo dentro do Render (se false, valeu a captura do IsActive).
void OnEffectRender(const _D3DMATRIX& arProj, const _D3DMATRIX& arView, const NiPoint3& arViewCamPos,
                    NiCamera* apCamera, bool abRenderPerspective);
void OnEffectIsActive(bool abActive);
// Resultado do hook: sol, cascatas, travessia, desenhos e tempo de CPU (travessia e atlas, em ms).
// auiUpdateMask: cascatas redesenhadas neste frame (0 = sem sombra); abFull: redesenho completo forçado (D39).
void OnShadow(const ShadowFrame& arFrame, const CasterWalk::Stats& arStats, uint32_t auiDrawn, float afWalkMs,
              float afDrawMs, uint32_t auiUpdateMask, bool abFull, uint32_t auiBinds, uint32_t auiSkippedBinds);
// Tempo de GPU de um frame já lido (GpuTimer), em ms por segmento; < 0 = segmento não medido.
void OnGpu(const float* afMs);
// Frame (ou segmento) fora da média: GpuTimer::Drop.
void OnGpuDrop(uint32_t auiReason);

} // namespace FrameStats
