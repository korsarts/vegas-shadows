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

// Por que uma cascata guardada não serve mais (ShadowMaps::IsStale, v0.2 passo 1).
enum StaleReason : uint8_t {
	kStale_None = 0,
	kStale_Radius,  // raio mudou mais de 1 % (distância, λ, FOV, zoom)
	kStale_Sun,     // desenhada com um sol a mais de 0,5°
	kStale_Move,    // a câmera sozinha andou mais que 0,1 r desde o desenho
	kStale_Turn,    // o centro andou mais que 0,1 r, a câmera não: giro
	kStale_View,    // cortada com uma vista que não cobre mais a atual: giro, zoom ou passo além da folga (v0.5, D65)
	kStale_Count
};

// Por que o atlas inteiro foi redesenhado.
enum FullReason : uint8_t {
	kFull_None = 0,
	kFull_NoPrevious,  // sem sombra no frame anterior ou atlas recriado
	kFull_Gap,         // buraco de frames (load)
	kFull_Resolution,  // resolução mudou
	kFull_SunJump,     // sol mudou mais de 1° desde o último frame
	kFull_Skip,        // iVSDebugSkip 1 (agora ou no frame anterior)
	kFull_Cache,       // camada estática sem desenho válido: cache ligado ao vivo, recriado ou invalidado (v0.2, passo 5)
	kFull_Count
};

// Por que a camada estática de uma cascata foi redesenhada (v0.2, passo 5).
enum LayerReason : uint8_t {
	kLayer_None = 0,
	kLayer_Full,    // redesenho completo (ou camada sem desenho válido)
	kLayer_Sun,     // desenhada com um sol a mais de 0,25°
	kLayer_Camera,  // a câmera andou mais que 0,1 r (ou o centro, com iVSCascadeCenter 0)
	kLayer_Radius,  // raio mudou mais de 1 %
	kLayer_Cells,   // grade de células carregadas mudou
	kLayer_Event,   // evento numa ref parada dentro da caixa (D48)
	kLayer_Count
};

constexpr uint32_t kAtlasPasses = 4;  // = CasterDraw::kPass_Count

// Detalhe do atlas de um frame (v0.2, passo 1).
struct AtlasInfo {
	uint32_t uiPassDraws[kAtlasPasses];   // por pass do CasterDraw
	float    fPassCpuMs[kAtlasPasses];
	uint32_t uiPalettes;                  // paletas de ossos calculadas no pass dos atores (v0.2, passo 2)
	float    fPaletteCpuMs;               // CPU dessas paletas, dentro de fPassCpuMs[atores] (v0.2, passo 3)
	float    fClearCpuMs;
	uint8_t  ucStale[4];                  // StaleReason por cascata (avaliado para 1-3 em todo frame)
	uint32_t uiForcedMask;                // cascatas redesenhadas fora da vez por estarem velhas
	uint8_t  ucFull;                      // FullReason
	// Cache da camada estática (v0.2, passo 5).
	bool     bCache;                      // cache ativo neste frame
	uint32_t uiLayerMask;                 // camadas redesenhadas
	uint8_t  ucLayerReason[4];            // LayerReason por cascata redesenhada
	uint32_t uiCopyMask;                  // quadrantes recompostos por cópia do cache
	uint32_t uiLayerDraws;                // draws do redesenho das camadas
	float    fLayerCpuMs;                 // CPU do redesenho das camadas (limpeza e draws)
	float    fCopyCpuMs;                  // CPU da cópia
	uint32_t uiAvoidedDraws;              // draws estáticos que a cópia evitou (do último redesenho de cada camada)
};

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
              float afDrawMs, uint32_t auiUpdateMask, bool abFull, const AtlasInfo& arAtlas);
// Tempo de GPU de um frame já lido (GpuTimer), em ms por segmento; < 0 = segmento não medido. auiDraws: draws
// do atlas nesse frame (regressão custo fixo × por draw).
void OnGpu(const float* afMs, uint32_t auiDraws);
// Frame (ou segmento) fora da média: GpuTimer::Drop.
void OnGpuDrop(uint32_t auiReason);

} // namespace FrameStats
