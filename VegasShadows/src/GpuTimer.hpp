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

// Antes do reset: libera as queries. Depois: nada, elas são recriadas no próximo uso.
void OnDeviceReset(bool abBeforeReset);

} // namespace GpuTimer
