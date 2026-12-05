#include "StaticProbe.hpp"

#include "Settings.hpp"
#include "Game/World.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace StaticProbe {

namespace {

constexpr uint32_t kProbeInterval = 8;        // frames entre sondas; cada cascata 1-3 a cada 3 × isto
constexpr float    kSunCos        = 0.99999048f;  // cos 0,25° (plano do passo 5)
constexpr float    kRadiusTol     = 0.01f;    // como o IsStale
constexpr float    kShiftTol      = 0.1f;     // centro andou mais que 0,1 R
constexpr float    kStillDist     = 5.0f;     // câmera andou menos que isto desde a sonda anterior: parada
constexpr uint32_t kDetailLines   = 6;        // linhas de detalhe do diff por intervalo
constexpr uint32_t kFirstCascade  = 1;
constexpr uint32_t kProbed        = kCascadeCount - kFirstCascade;

// Por que a camada seria redesenhada.
enum Redraw : uint32_t {
	kRe_First = 0,  // sem camada (começo, iVSFrameStats ligado agora)
	kRe_Full,       // redesenho completo do atlas, reset ou atlas recriado
	kRe_Sun,        // sol andou mais que 0,25°
	kRe_Radius,     // raio mudou mais que 1 %
	kRe_Move,       // centro andou mais que 0,1 R
	kRe_Cells,      // grade de células mudou
	kRe_Hash,       // hash das estáticas mudou com a caixa congelada
	kRe_Count
};
const char* const kRedrawNames[kRe_Count] = { "início", "completo", "sol", "raio", "câmera", "células", "hash" };

// Origens que entram na camada, na ordem dos contadores do diff.
uint32_t SourceSlot(uint8_t aucSource) {
	switch (aucSource) {
	case CasterWalk::kSrc_Static:    return 0;
	case CasterWalk::kSrc_Land:      return 1;
	case CasterWalk::kSrc_LodLand:   return 2;
	default:                         return 3;  // LOD de objetos
	}
}
const char* const kSlotNames[4] = { "estático", "terreno", "LOD terreno", "LOD objetos" };

struct Layer {
	bool          bValid   = false;
	bool          bPending = false;  // redesenho completo desde a última sonda
	ShadowCascade kFrozen;
	uint64_t      ullGrid  = 0;
	uint64_t      ullHash  = 0;
	std::vector<CasterWalk::StaticEntry> kRef;  // entradas de referência, ordenadas por geometria
	NiPoint3      kLastProbeCam = { 0.0f, 0.0f, 0.0f };
	bool          bHasLastProbe = false;
};

struct Counters {
	uint32_t uiProbes;
	uint32_t uiRedraw[kRe_Count];
	uint32_t uiHashStill, uiHashMoving;   // mudanças de hash com a câmera parada / andando
	uint32_t uiProbesStill;               // sondas sem redesenho por sol/raio/câmera/células com a câmera parada
	uint64_t ullEntries;
	double   dCpuMs;
	float    fMaxCpuMs;
	double   dDiffMs;
	uint32_t uiAdded[4], uiRemoved[4], uiChanged[4];
};

Layer         g_kLayers[kProbed];
Counters      g_kCounters[kProbed] = {};
uint32_t      g_uiTick      = 0;
uint32_t      g_uiDetails   = 0;
bool          g_bWasEnabled = false;
std::vector<CasterWalk::StaticEntry> g_kCurrent;

double ElapsedMs(const LARGE_INTEGER& a, const LARGE_INTEGER& b) {
	LARGE_INTEGER kFreq;
	QueryPerformanceFrequency(&kFreq);
	return double(b.QuadPart - a.QuadPart) * 1000.0 / double(kFreq.QuadPart);
}

// Assinatura da grade de células carregadas: centro, lado e ponteiros das células.
uint64_t GridSignature() {
	World::TES* pTes = World::TES::Get();
	World::GridCellArray* pGrid = pTes ? pTes->pGridCells : nullptr;
	if (!pGrid)
		return 0;
	uint64_t h = 1469598103934665603ull;
	auto Add = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
	Add(uint32_t(pGrid->iWorldX));
	Add(uint32_t(pGrid->iWorldY));
	Add(pGrid->ucSize);
	if (pGrid->ppCells) {
		const uint32_t uiCount = uint32_t(pGrid->ucSize) * pGrid->ucSize;
		for (uint32_t i = 0; i < uiCount; i++)
			Add(uintptr_t(pGrid->GetCell(i)));
	}
	return h;
}

bool LessGeo(const CasterWalk::StaticEntry& a, const CasterWalk::StaticEntry& b) {
	return std::less<const void*>()(a.pGeometry, b.pGeometry);
}

bool SameState(const CasterWalk::StaticEntry& a, const CasterWalk::StaticEntry& b) {
	return a.iPos[0] == b.iPos[0] && a.iPos[1] == b.iPos[1] && a.iPos[2] == b.iPos[2] && a.sDir[0] == b.sDir[0] &&
	       a.sDir[1] == b.sDir[1] && a.sDir[2] == b.sDir[2] && a.ucMorph == b.ucMorph && a.pAlpha == b.pAlpha;
}

// Linha de detalhe de uma entrada. abAlive: colhida neste frame (o nome da geometria pode ser lido).
void LogEntry(uint32_t auiCascade, char acSign, const CasterWalk::StaticEntry& e, bool abAlive) {
	_MESSAGE("[estática]   cascata %u %c %s, ref tipo 0x%02X formID %08X, %s '%s' em (%.1f, %.1f, %.1f) morph %u", auiCascade,
	         acSign, kSlotNames[SourceSlot(e.ucSource)], e.ucRefType, e.uiFormID, e.pRTTI ? e.pRTTI : "?",
	         abAlive ? CasterWalk::GeometryName(e) : "(removida)", e.iPos[0] * 0.1f, e.iPos[1] * 0.1f, e.iPos[2] * 0.1f,
	         e.ucMorph);
}

// Diff ordenado entre a referência e as entradas atuais (as duas ordenadas por geometria).
void Diff(uint32_t auiCascade, const std::vector<CasterWalk::StaticEntry>& arOld,
          const std::vector<CasterWalk::StaticEntry>& arNew, Counters& arCounters, bool abStill) {
	uint32_t uiAdded = 0, uiRemoved = 0, uiChanged = 0;
	bool bLogged = false;  // alguma linha de detalhe deste diff saiu no log
	size_t i = 0, j = 0;
	while (i < arOld.size() || j < arNew.size()) {
		const bool bTakeOld = j >= arNew.size() || (i < arOld.size() && LessGeo(arOld[i], arNew[j]));
		const bool bTakeNew = i >= arOld.size() || (j < arNew.size() && LessGeo(arNew[j], arOld[i]));
		if (bTakeOld) {
			uiRemoved++;
			arCounters.uiRemoved[SourceSlot(arOld[i].ucSource)]++;
			if (g_uiDetails < kDetailLines) {
				bLogged = true;
				g_uiDetails++;
				LogEntry(auiCascade, '-', arOld[i], false);
			}
			i++;
		}
		else if (bTakeNew) {
			uiAdded++;
			arCounters.uiAdded[SourceSlot(arNew[j].ucSource)]++;
			if (g_uiDetails < kDetailLines) {
				bLogged = true;
				g_uiDetails++;
				LogEntry(auiCascade, '+', arNew[j], true);
			}
			j++;
		}
		else {
			if (!SameState(arOld[i], arNew[j])) {
				uiChanged++;
				arCounters.uiChanged[SourceSlot(arNew[j].ucSource)]++;
				if (g_uiDetails < kDetailLines) {
					bLogged = true;
					g_uiDetails++;
					LogEntry(auiCascade, '~', arNew[j], true);
				}
			}
			i++;
			j++;
		}
	}
	if (bLogged)
		_MESSAGE("[estática] cascata %u: hash mudou (%s), +%u −%u ~%u (detalhes acima, até %u por intervalo)",
		         auiCascade, abStill ? "parada" : "andando", uiAdded, uiRemoved, uiChanged, kDetailLines);
}

void ResetLayers() {
	for (Layer& l : g_kLayers) {
		l.bValid        = false;
		l.bPending      = false;
		l.bHasLastProbe = false;
		l.kRef = {};
	}
}

} // namespace

void Invalidate() {
	for (Layer& l : g_kLayers)
		l.bPending = true;
}

void Run(const ShadowFrame& arFrame, bool abFull, const CasterWalk::Options& arOptions) {
	const bool bEnabled = Settings::bFrameStats.Bool();
	if (!bEnabled) {
		if (g_bWasEnabled) {
			ResetLayers();
			g_kCurrent = {};
		}
		g_bWasEnabled = false;
		return;
	}
	g_bWasEnabled = true;
	if (!arFrame.bValid)
		return;
	if (abFull)
		Invalidate();
	if (++g_uiTick % kProbeInterval)
		return;
	const uint32_t uiSlot    = (g_uiTick / kProbeInterval) % kProbed;
	const uint32_t uiCascade = kFirstCascade + uiSlot;
	Layer&    l = g_kLayers[uiSlot];
	Counters& c = g_kCounters[uiSlot];
	const ShadowCascade& kCur = arFrame.kCascades[uiCascade];

	// Câmera parada desde a sonda anterior desta cascata?
	const NiPoint3& kCam = arFrame.kCamPos;
	bool bStill = false;
	if (l.bHasLastProbe) {
		const float dx = kCam.x - l.kLastProbeCam.x, dy = kCam.y - l.kLastProbeCam.y, dz = kCam.z - l.kLastProbeCam.z;
		bStill = dx * dx + dy * dy + dz * dz < kStillDist * kStillDist;
	}
	l.kLastProbeCam = kCam;
	l.bHasLastProbe = true;

	// Testes baratos, na ordem em que o passo 5 os faria.
	const uint64_t ullGrid = GridSignature();
	uint32_t uiReason = kRe_Count;
	if (!l.bValid) {
		uiReason = kRe_First;
	}
	else if (l.bPending) {
		uiReason = kRe_Full;
	}
	else {
		const ShadowCascade& f = l.kFrozen;
		const float fSunDot = kCur.kSunDir.x * f.kSunDir.x + kCur.kSunDir.y * f.kSunDir.y + kCur.kSunDir.z * f.kSunDir.z;
		const float dx = (kCur.fCenter[0] + kCur.kCamPos.x) - (f.fCenter[0] + f.kCamPos.x);
		const float dy = (kCur.fCenter[1] + kCur.kCamPos.y) - (f.fCenter[1] + f.kCamPos.y);
		const float dz = (kCur.fCenter[2] + kCur.kCamPos.z) - (f.fCenter[2] + f.kCamPos.z);
		const float fShift = kShiftTol * kCur.fRadius;
		if (!(fSunDot >= kSunCos))
			uiReason = kRe_Sun;
		else if (!(f.fRadius > 0.0f) || !(fabsf(kCur.fRadius - f.fRadius) <= kRadiusTol * kCur.fRadius))
			uiReason = kRe_Radius;
		else if (!(dx * dx + dy * dy + dz * dz <= fShift * fShift))
			uiReason = kRe_Move;  // NaN cai aqui
		else if (ullGrid != l.ullGrid)
			uiReason = kRe_Cells;
	}
	if (uiReason != kRe_Count) {
		l.kFrozen  = kCur;
		l.ullGrid  = ullGrid;
		l.bPending = false;
	}

	// Uma travessia por sonda: com a caixa nova (redesenho) ou com a congelada (validação).
	ShadowFrame kProbe        = arFrame;
	kProbe.kCamPos            = l.kFrozen.kCamPos;
	kProbe.kCascades[uiCascade] = l.kFrozen;
	LARGE_INTEGER t0, t1, t2;
	QueryPerformanceCounter(&t0);
	const uint64_t ullHash = CasterWalk::HashStatic(kProbe, uiCascade, arOptions, g_kCurrent);
	QueryPerformanceCounter(&t1);
	const float fCpuMs = float(ElapsedMs(t0, t1));
	c.uiProbes++;
	c.ullEntries += g_kCurrent.size();
	c.dCpuMs     += fCpuMs;
	c.fMaxCpuMs   = fmaxf(c.fMaxCpuMs, fCpuMs);

	std::sort(g_kCurrent.begin(), g_kCurrent.end(), LessGeo);
	if (uiReason == kRe_Count) {
		c.uiProbesStill += bStill;
		if (ullHash != l.ullHash) {
			uiReason = kRe_Hash;
			c.uiHashStill  += bStill;
			c.uiHashMoving += !bStill;
			Diff(uiCascade, l.kRef, g_kCurrent, c, bStill);
		}
	}
	if (uiReason != kRe_Count) {
		c.uiRedraw[uiReason]++;
		l.bValid  = true;
		l.ullHash = ullHash;
		l.kRef.swap(g_kCurrent);
	}
	QueryPerformanceCounter(&t2);
	c.dDiffMs += ElapsedMs(t1, t2);
}

void Flush(double afSeconds) {
	const double s = afSeconds > 0.0 ? afSeconds : 1.0;
	char cBuf[1536];
	int  iLen = 0;
	for (uint32_t k = 0; k < kProbed && iLen < int(sizeof(cBuf)); k++) {
		const Counters& c = g_kCounters[k];
		const double    n = c.uiProbes ? double(c.uiProbes) : 1.0;
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%scascata %u: %u sondas, %.0f entradas, CPU %.3f ms (máx %.3f),"
		                 " ordenação+diff %.3f | redesenhos/s", k ? " || " : "", kFirstCascade + k, c.uiProbes,
		                 c.ullEntries / n, c.dCpuMs / n, c.fMaxCpuMs, c.dDiffMs / n);
		for (uint32_t r = 0; r < kRe_Count && iLen < int(sizeof(cBuf)); r++)
			iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s %s %.2f", r ? "," : "", kRedrawNames[r], c.uiRedraw[r] / s);
		if (iLen < int(sizeof(cBuf)))
			iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, " | hash mudou: parada %u de %u, andando %u | diff +/−/~"
			                 " estático %u/%u/%u, terreno %u/%u/%u, LOD terreno %u/%u/%u, LOD objetos %u/%u/%u",
			                 c.uiHashStill, c.uiProbesStill, c.uiHashMoving, c.uiAdded[0], c.uiRemoved[0], c.uiChanged[0],
			                 c.uiAdded[1], c.uiRemoved[1], c.uiChanged[1], c.uiAdded[2], c.uiRemoved[2], c.uiChanged[2],
			                 c.uiAdded[3], c.uiRemoved[3], c.uiChanged[3]);
	}
	_MESSAGE("[estática] sonda a cada %u frames, intervalo %.1f s | %s", kProbeInterval, afSeconds, cBuf);
	for (Counters& c : g_kCounters)
		c = {};
	g_uiDetails = 0;
}

} // namespace StaticProbe
