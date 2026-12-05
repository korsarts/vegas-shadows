#include "GpuTimer.hpp"

#include "FrameStats.hpp"
#include "Settings.hpp"

#include "Gamebryo/NiDX9Renderer.hpp"

#include <d3d9.h>

namespace GpuTimer {

const char* const kSegmentNames[kSeg_Count] = { "atlas", "máscara", "temporal", "blur", "apply",
                                                "limpeza", "estáticos", "atores", "folhas", "LOD", "camada", "cópia" };

namespace {

// 4 frames de atraso na leitura: o driver costuma ter no máximo 3 frames na fila.
constexpr uint32_t kSlotCount = 4;

struct Slot {
	IDirect3DQuery9* pDisjoint;
	IDirect3DQuery9* pFreq;
	IDirect3DQuery9* pStamp[kSeg_Count][2];  // início, fim
	uint32_t         uiBegun;    // bits dos segmentos com o início emitido
	uint32_t         uiEnded;    // bits dos segmentos com o fim emitido
	uint32_t         uiRepeat;   // bits dos segmentos repetidos neste frame (o fim da repetição é ignorado)
	uint32_t         uiDraws;    // draws do atlas neste frame (SetAtlasDraws)
	bool             bOpen;      // disjoint aberto (frame corrente)
	bool             bPending;   // fechado, esperando a leitura
};

Slot     kSlots[kSlotCount] = {};
uint32_t uiCur       = 0;
uint32_t uiLastFrame = UINT32_MAX;
bool     bCreated    = false;
bool     bDisabled   = false;  // falta de suporte: desligado até o fim da sessão

void SafeRelease(IDirect3DQuery9*& apQuery) {
	if (apQuery) {
		apQuery->Release();
		apQuery = nullptr;
	}
}

void ReleaseAll() {
	for (Slot& s : kSlots) {
		SafeRelease(s.pDisjoint);
		SafeRelease(s.pFreq);
		for (auto& pPair : s.pStamp) {
			SafeRelease(pPair[0]);
			SafeRelease(pPair[1]);
		}
		s = {};
	}
	uiCur       = 0;
	uiLastFrame = UINT32_MAX;
	bCreated    = false;
}

bool CreateAll() {
	NiDX9Renderer*    pRenderer = NiDX9Renderer::GetSingleton();
	IDirect3DDevice9* pDevice   = pRenderer ? pRenderer->GetD3DDevice() : nullptr;
	if (!pDevice)
		return false;

	// Com ppQuery nulo, CreateQuery só diz se o tipo é suportado.
	const D3DQUERYTYPE kTypes[] = { D3DQUERYTYPE_TIMESTAMPDISJOINT, D3DQUERYTYPE_TIMESTAMPFREQ, D3DQUERYTYPE_TIMESTAMP };
	for (D3DQUERYTYPE eType : kTypes) {
		HRESULT hr = pDevice->CreateQuery(eType, nullptr);
		if (FAILED(hr)) {
			_MESSAGE("[gpu] query tipo %u não suportada (0x%08X): medição de GPU desligada.", uint32_t(eType), uint32_t(hr));
			bDisabled = true;
			return false;
		}
	}

	HRESULT hr = S_OK;
	for (Slot& s : kSlots) {
		if (SUCCEEDED(hr))
			hr = pDevice->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.pDisjoint);
		if (SUCCEEDED(hr))
			hr = pDevice->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &s.pFreq);
		for (auto& pPair : s.pStamp) {
			for (IDirect3DQuery9*& pQuery : pPair) {
				if (SUCCEEDED(hr))
					hr = pDevice->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &pQuery);
			}
		}
	}
	if (FAILED(hr)) {
		_MESSAGE("[gpu] falha ao criar as queries (0x%08X): medição de GPU desligada.", uint32_t(hr));
		ReleaseAll();
		bDisabled = true;
		return false;
	}
	bCreated = true;
	_MESSAGE("[gpu] queries de timestamp criadas (%u frames no anel).", kSlotCount);
	return true;
}

bool Active() {
	if (!Settings::bFrameStats.Bool()) {
		if (bCreated)
			ReleaseAll();  // religar recomeça do zero, sem ler resultados velhos
		return false;
	}
	if (bDisabled)
		return false;
	return bCreated || CreateAll();
}

// Lê um slot fechado. S_FALSE = ainda na fila da GPU; o slot vai ser reusado, então o frame se perde.
void Collect(Slot& arSlot) {
	arSlot.bPending = false;

	BOOL    bDisjoint = TRUE;
	UINT64  ullFreq   = 0;
	HRESULT hr        = arSlot.pDisjoint->GetData(&bDisjoint, sizeof(bDisjoint), 0);
	if (hr == S_OK)
		hr = arSlot.pFreq->GetData(&ullFreq, sizeof(ullFreq), 0);
	if (hr == S_FALSE) {
		FrameStats::OnGpuDrop(kDrop_Late);
		return;
	}
	if (hr != S_OK || !ullFreq) {
		FrameStats::OnGpuDrop(kDrop_Error);
		return;
	}
	if (bDisjoint) {
		FrameStats::OnGpuDrop(kDrop_Disjoint);
		return;
	}

	float fMs[kSeg_Count];
	for (uint32_t i = 0; i < kSeg_Count; i++) {
		fMs[i] = -1.0f;  // não medido
		const uint32_t uiBit = 1u << i;
		if (!(arSlot.uiBegun & uiBit) || !(arSlot.uiEnded & uiBit))
			continue;
		UINT64 ullStart = 0, ullEnd = 0;
		hr = arSlot.pStamp[i][0]->GetData(&ullStart, sizeof(ullStart), 0);
		if (hr == S_OK)
			hr = arSlot.pStamp[i][1]->GetData(&ullEnd, sizeof(ullEnd), 0);
		if (hr == S_FALSE) {
			FrameStats::OnGpuDrop(kDrop_Late);
			return;
		}
		if (hr != S_OK || ullEnd < ullStart) {
			FrameStats::OnGpuDrop(kDrop_Error);
			return;
		}
		fMs[i] = float(double(ullEnd - ullStart) * 1000.0 / double(ullFreq));
	}
	FrameStats::OnGpu(fMs, arSlot.uiDraws);
}

// Slot do frame corrente; no primeiro uso de um frame novo fecha o anterior, lê o que vai ser reusado
// e abre o novo.
Slot& CurrentSlot() {
	const uint32_t uiFrame = FrameStats::CurrentFrameID();
	if (uiFrame == uiLastFrame)
		return kSlots[uiCur];

	Slot& kPrev = kSlots[uiCur];
	if (kPrev.bOpen) {
		kPrev.pDisjoint->Issue(D3DISSUE_END);
		kPrev.bOpen    = false;
		kPrev.bPending = true;
	}

	uiCur       = (uiCur + 1) % kSlotCount;
	uiLastFrame = uiFrame;
	Slot& s     = kSlots[uiCur];
	if (s.bPending)
		Collect(s);

	s.uiBegun = s.uiEnded = s.uiRepeat = s.uiDraws = 0;
	s.pDisjoint->Issue(D3DISSUE_BEGIN);
	s.pFreq->Issue(D3DISSUE_END);
	s.bOpen = true;
	return s;
}

} // namespace

void Begin(Segment aeSeg) {
	if (aeSeg >= kSeg_Count || !Active())
		return;
	Slot&          s     = CurrentSlot();
	const uint32_t uiBit = 1u << aeSeg;
	if (!s.bOpen)
		return;  // frame já fechado pelo apply
	if (s.uiBegun & uiBit) {
		s.uiRepeat |= uiBit;
		FrameStats::OnGpuDrop(kDrop_Repeat);
		return;
	}
	s.pStamp[aeSeg][0]->Issue(D3DISSUE_END);
	s.uiBegun |= uiBit;
}

void End(Segment aeSeg) {
	if (aeSeg >= kSeg_Count || !Active() || !bCreated)
		return;
	if (FrameStats::CurrentFrameID() != uiLastFrame)
		return;  // o início foi em outro frame
	Slot&          s     = kSlots[uiCur];
	const uint32_t uiBit = 1u << aeSeg;
	if (!s.bOpen || !(s.uiBegun & uiBit) || (s.uiEnded & uiBit))
		return;
	if (s.uiRepeat & uiBit) {
		s.uiRepeat &= ~uiBit;  // fim da repetição: o primeiro par continua valendo
		return;
	}
	s.pStamp[aeSeg][1]->Issue(D3DISSUE_END);
	s.uiEnded |= uiBit;
	// O apply é o último pass do frame: fecha o disjoint aqui, para ele não cobrir um interior ou um load
	// inteiro até a próxima medição.
	if (aeSeg == kSeg_Apply) {
		s.pDisjoint->Issue(D3DISSUE_END);
		s.bOpen    = false;
		s.bPending = true;
	}
}

void SetAtlasDraws(uint32_t auiDraws) {
	if (!bCreated || FrameStats::CurrentFrameID() != uiLastFrame)
		return;  // nenhum segmento aberto neste frame
	kSlots[uiCur].uiDraws = auiDraws;
}

void OnDeviceReset(bool abBeforeReset) {
	if (abBeforeReset && bCreated) {
		ReleaseAll();
		_MESSAGE("Reset do device: queries de GPU liberadas.");
	}
}

} // namespace GpuTimer
