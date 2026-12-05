#pragma once
// Tempo de GPU dos nossos passes com queries D3DQUERYTYPE_TIMESTAMP (critério de pronto 6 da v0.1).
// Os timestamps vão num anel de kSlotCount frames e são lidos com atraso, sem D3DGETDATA_FLUSH:
// a CPU nunca espera a GPU. O resultado vai para FrameStats (linha [gpu] do log).
// Só roda com iVSFrameStats ligado. Timestamps não mudam nenhum estado do device.

#include <cstdint>

namespace GpuTimer {

enum Segment : uint32_t {
	kSeg_Atlas,
	kSeg_Mask,
	kSeg_Temporal,
	kSeg_Blur,   // H + V
	kSeg_Apply,
	kSeg_TopCount,  // os de cima entram no total do frame; os de baixo são partes do atlas (v0.2, passo 1)
	kSeg_AtlasClear = kSeg_TopCount,
	kSeg_AtlasStatic,   // estáticos e dinâmicos das células: opacos e alpha test
	kSeg_AtlasActors,   // atores: peças rígidas e skinned
	kSeg_AtlasLeaves,   // folhas SpeedTree
	kSeg_AtlasLod,      // LOD de objetos e de terreno
	kSeg_AtlasLayer,    // redesenho da camada estática no cache (v0.2, passo 5; não sai em todo frame)
	kSeg_AtlasCopy,     // cópia das camadas para o atlas (v0.2, passo 5)
	kSeg_Count
};

// Motivos para um frame (ou segmento) sair da média.
enum Drop : uint32_t {
	kDrop_Late,      // resultado ainda não pronto quando o slot foi reusado
	kDrop_Disjoint,  // a frequência mudou no meio do frame
	kDrop_Repeat,    // segmento emitido mais de uma vez no mesmo frame (só o primeiro vale)
	kDrop_Error,     // GetData falhou ou tempo negativo
	kDrop_Count
};

extern const char* const kSegmentNames[kSeg_Count];

void Begin(Segment aeSeg);
void End(Segment aeSeg);
// Draws do atlas no frame corrente: vão com o frame até a leitura (regressão custo fixo × por draw).
void SetAtlasDraws(uint32_t auiDraws);

// Antes do reset: libera as queries. Depois: nada, elas são recriadas no próximo uso.
void OnDeviceReset(bool abBeforeReset);

} // namespace GpuTimer
