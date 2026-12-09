#include "FrameStats.hpp"

#include "CasterWalk.hpp"
#include "GpuTimer.hpp"
#include "Settings.hpp"
#include "ShadowFrame.hpp"
#include "StaticProbe.hpp"

#include "Gamebryo/NiCamera.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace FrameStats {

namespace {

constexpr uint32_t kInterval = 600;

struct Counters {
	uint32_t uiHookCalls;
	uint32_t uiHookDrew;
	uint32_t uiHookBlocked;
	uint32_t uiHookMainCamera;
	uint32_t uiHookOtherCamera;
	uint32_t uiHookMultiPerFrame;  // frames em que o hook rodou mais de uma vez
	uint32_t uiEffectRenders;
	uint32_t uiEffectOrthoInRender;  // Render viu a câmera de tela; usou a captura do IsActive
	uint32_t uiIsActiveCalls;
	uint32_t uiIsActiveTrue;
	float    fProj11, fProj22;

	// Sombra: somas por frame (médias no log) e último estado do sol.
	uint32_t uiShadowFrames;
	uint32_t uiShadowValid;
	uint32_t uiSplitReason[kSplit_Count];  // divisão 0/1 (D78): frames válidos por motivo (kSplit_Active = ligada)
	uint64_t ullCells, ullRefs, ullRefsCulled, ullNodes, ullSmall, ullGeometry, ullDrawn;
	uint64_t ullRejected[CasterWalk::kReject_Count];
	uint64_t ullPerCascade[kCascadeCount];
	uint64_t ullAlphaTested, ullLand, ullSkinned, ullActors, ullBranches, ullLeaves;
	// Jogador em 1ª pessoa (v0.4 passo 2): frames com ossos restaurados e somas por frame.
	uint32_t uiBodyFrames;
	uint64_t ullBodyRoots[3], ullBodyUnknown, ullBodyNodes, ullBodyRigid, ullBodyBlend, ullBodySkinned;
	// D67: IK dos braços. Larguras somadas só nos frames com as três (corpo, bloco, sombra).
	uint32_t uiBodyIKFrames, uiBodyWidthFrames, uiBodyOutOfReach, uiBodyIKFallback;
	double   dBodyWidth[3];
	float    fBodyReachMax, fBodyGapMax;
	uint64_t ullLandPath[12];  // LandStats sem o vetor de descartes, na ordem da struct
	uint64_t ullLandRejected[CasterWalk::kReject_Count];
	uint64_t ullLodPath[CasterWalk::kLodPathCount];  // LodStats sem o vetor de descartes, na ordem da struct
	uint64_t ullLodRejected[CasterWalk::kReject_Count];
	uint64_t ullLodObjPath[CasterWalk::kLodPathCount];
	uint64_t ullLodObjRejected[CasterWalk::kReject_Count];
	uint32_t uiMaxDrawn;
	uint32_t uiCascadesDrawn;  // soma das cascatas redesenhadas (D39)
	uint32_t uiFullRedraws;    // redesenhos completos forçados
	uint32_t uiCascadeUpdates[kCascadeCount];
	double   dWalkMs, dDrawMs;
	float    fMaxWalkMs, fMaxDrawMs;
	ShadowFrame kLast;

	// GPU (GpuTimer): frames lidos, somas e máximos por segmento e do total (soma dos segmentos do frame).
	uint32_t uiGpuFrames;
	uint32_t uiGpuFullFrames;  // com atlas e apply: só esses entram no total
	uint32_t uiGpuSegFrames[GpuTimer::kSeg_Count];
	double   dGpuMs[GpuTimer::kSeg_Count];
	float    fGpuMaxMs[GpuTimer::kSeg_Count];
	double   dGpuTotalMs;
	float    fGpuMaxTotalMs;
	uint32_t uiGpuDrops[GpuTimer::kDrop_Count];

	// v0.2, passo 1. Atlas: resto (atlas − partes) e regressão do tempo de GPU contra os draws do frame.
	uint32_t uiGpuRestFrames;
	double   dGpuRestMs;
	uint32_t uiRegFrames, uiRegMinDraws, uiRegMaxDraws;
	double   dRegX, dRegY, dRegXY, dRegXX, dRegYY;
	// CPU e draws por pass do atlas (somas nos frames com sombra).
	double   dClearCpuMs;
	double   dPassCpuMs[kAtlasPasses];
	uint64_t ullPassDraws[kAtlasPasses];
	uint64_t ullPalettes;
	double   dPaletteCpuMs;
	// Origem dos casters por cascata, refs dinâmicas por motivo, tipos das refs.
	uint64_t ullPerSource[kCascadeCount][CasterWalk::kSrc_Count];
	uint64_t ullActorSmall[2][kCascadeCount];  // peças de ator podadas por tamanho (rígidas, skinned; D45)
	uint64_t ullViewCulled[kCascadeCount][CasterWalk::kCull_Count];  // cortados pela vista (v0.5, D64)
	uint64_t ullDynamicRefs[CasterWalk::kDyn_Count];
	uint64_t ullRefTypes[256];
	// v0.2, passo 4: dinâmicas por motivo, estáticas da 0.1.10, controladores, Enable/Disable e fade.
	uint64_t ullDynGeo[kCascadeCount][CasterWalk::kDynGeo_Count];
	uint64_t ullStaticOld[kCascadeCount];
	uint64_t ullCtlPerClass[CasterWalk::kCtl_Count];
	uint64_t ullRefCtl[CasterWalk::kCtl_Count];
	uint64_t ullCtlGeo[CasterWalk::kCtl_Count];
	uint64_t ullCtlGeoMoved[CasterWalk::kCtl_Count];
	struct CtlName { const char* pName; uint8_t ucClass; uint64_t ullCount; } kCtlNames[48];
	uint32_t uiCtlNames;
	uint64_t ullCtlNameOverflow;
	uint64_t ullRefDisableToggles, ullRefCulledToggles, ullRefFadeToggles, ullRefMidFade, ullRefDisabledVisible;
	// Stale por cascata e motivo: ficaria velha e forçou o redesenho; redesenhos completos por motivo.
	uint32_t uiStale[kCascadeCount][kStale_Count];
	uint32_t uiForced[kCascadeCount][kStale_Count];
	uint32_t uiFull[kFull_Count];
	// v0.2, passo 5: cache da camada estática.
	uint32_t uiCacheFrames;                          // frames válidos com o cache ativo
	uint32_t uiLayerRedraws[kCascadeCount][kLayer_Count];
	uint64_t ullLayerEvents[CasterWalk::kEvt_Count];
	uint64_t ullLayerEventFrames;                    // frames com algum evento que sujou camada
	uint64_t ullLayerRefs, ullLayerSkipped, ullAvoided, ullLayerDraws, ullCopies;
	uint32_t uiLayerFrames;                          // frames com camada redesenhada
	double   dLayerCpuMs, dCopyCpuMs;
	float    fMaxLayerCpuMs;
};

Counters kCounters       = {};
LARGE_INTEGER kIntervalStart = {};  // QPC do começo do intervalo ("por segundo")
uint32_t uiStartFrame    = 0;
uint32_t uiLastHookFrame = UINT32_MAX;
uint32_t uiHookThisFrame = 0;
bool     bLoggedView     = false;

float FovDeg(float afProjScale) {
	return afProjScale > 0.0f ? 2.0f * atanf(1.0f / afProjScale) * 57.2957795f : 0.0f;
}

// Casters da cascata i por redesenho: as de longe não são redesenhadas em todo frame (D39).
double PerRedraw(const Counters& c, uint32_t i) {
	return c.uiCascadeUpdates[i] ? double(c.ullPerCascade[i]) / c.uiCascadeUpdates[i] : 0.0;
}

void LogGpu(const Counters& c) {
	const uint32_t* d = c.uiGpuDrops;
	if (!c.uiGpuFrames) {
		uint32_t uiDrops = 0;
		for (uint32_t i = 0; i < GpuTimer::kDrop_Count; i++)
			uiDrops += d[i];
		if (!uiDrops)
			return;  // nada medido nem descartado (interior, efeito desligado, medição sem suporte)
		_MESSAGE("[gpu] sem medição (atrasados %u, disjoint %u, repetidos %u, erros %u)", d[GpuTimer::kDrop_Late],
		         d[GpuTimer::kDrop_Disjoint], d[GpuTimer::kDrop_Repeat], d[GpuTimer::kDrop_Error]);
		return;
	}
	char cSegs[512];
	int  iLen = 0;
	for (uint32_t i = 0; i < GpuTimer::kSeg_TopCount && iLen < int(sizeof(cSegs)); i++) {
		const uint32_t n = c.uiGpuSegFrames[i];
		if (n)
			iLen += snprintf(cSegs + iLen, sizeof(cSegs) - iLen, "%s%s %.3f (%.3f, %u frames)", i ? ", " : "",
			                 GpuTimer::kSegmentNames[i], c.dGpuMs[i] / n, c.fGpuMaxMs[i], n);
		else
			iLen += snprintf(cSegs + iLen, sizeof(cSegs) - iLen, "%s%s -", i ? ", " : "", GpuTimer::kSegmentNames[i]);
	}
	const uint32_t uiFull = c.uiGpuFullFrames;
	_MESSAGE("[gpu] frames medidos %u (atrasados %u, disjoint %u, repetidos %u, erros %u) | ms médios (máx): %s"
	         " | total nos %u frames com atlas e apply %.3f (máx %.3f)",
	         c.uiGpuFrames, d[GpuTimer::kDrop_Late], d[GpuTimer::kDrop_Disjoint], d[GpuTimer::kDrop_Repeat],
	         d[GpuTimer::kDrop_Error], cSegs, uiFull, uiFull ? c.dGpuTotalMs / uiFull : 0.0, c.fGpuMaxTotalMs);
	// Blur no fim do intervalo (v0.7, Fase 5): o custo do segmento Blur depende destes valores.
	_MESSAGE("[gpu] blur no fim do intervalo: penumbra %s (α %.2f), MinPx %.1f, MaxPx %.0f, dilatação %u taps curva %.2f%s,"
	         " gaussiana %u taps, tolerância %.4f", Settings::PenumbraAngle() > 0.0f ? "ligada" : "desligada",
	         Settings::PenumbraAngle(), Settings::PenumbraMinPx(), Settings::PenumbraMaxPx(), Settings::BlurDilTaps(),
	         Settings::BlurDilCurve(), Settings::Skip(Settings::kSkip_LitDilate) ? " pelo máximo" : " só no lado aceso",
	         Settings::BlurGaussTaps(), Settings::BlurDepthTol());

	// Partes do atlas, resto e regressão (v0.2, passo 1).
	iLen = 0;
	for (uint32_t i = GpuTimer::kSeg_TopCount; i < GpuTimer::kSeg_Count && iLen < int(sizeof(cSegs)); i++) {
		const uint32_t n    = c.uiGpuSegFrames[i];
		const char*    pSep = i > GpuTimer::kSeg_TopCount ? ", " : "";
		if (n)
			iLen += snprintf(cSegs + iLen, sizeof(cSegs) - iLen, "%s%s %.3f (%.3f)", pSep, GpuTimer::kSegmentNames[i],
			                 c.dGpuMs[i] / n, c.fGpuMaxMs[i]);
		else
			iLen += snprintf(cSegs + iLen, sizeof(cSegs) - iLen, "%s%s -", pSep, GpuTimer::kSegmentNames[i]);
	}
	char         cReg[160] = "sem frames";
	const double n         = double(c.uiRegFrames);
	const double fDen      = n * c.dRegXX - c.dRegX * c.dRegX;
	if (c.uiRegFrames >= 2 && fDen > 0.0) {
		const double fNum   = n * c.dRegXY - c.dRegX * c.dRegY;
		const double fSlope = fNum / fDen;
		const double fFixed = (c.dRegY - fSlope * c.dRegX) / n;
		const double fDenY  = n * c.dRegYY - c.dRegY * c.dRegY;
		const double fR2    = fDenY > 0.0 ? fNum * fNum / (fDen * fDenY) : 0.0;
		snprintf(cReg, sizeof(cReg), "fixo %.3f ms + %.2f µs/draw (r² %.2f, %u frames, draws %u-%u)", fFixed,
		         fSlope * 1000.0, fR2, c.uiRegFrames, c.uiRegMinDraws, c.uiRegMaxDraws);
	}
	else if (c.uiRegFrames) {
		snprintf(cReg, sizeof(cReg), "sem variação de draws (%u frames, draws %u, atlas %.3f ms)", c.uiRegFrames,
		         c.uiRegMinDraws, c.dRegY / n);
	}
	_MESSAGE("[gpu atlas] ms médios (máx): %s | resto (atlas − partes) %.3f nos %u frames | regressão: %s", cSegs,
	         c.uiGpuRestFrames ? c.dGpuRestMs / c.uiGpuRestFrames : 0.0, c.uiGpuRestFrames, cReg);
}

static_assert(CasterWalk::kSrc_Count == 7);

// Origem dos casters, refs dinâmicas e tipos das refs (v0.2, passo 1). an: frames válidos.
void LogSources(const Counters& c, double an) {
	char cBuf[640];
	int  iLen = 0;
	for (uint32_t i = 0; i < kCascadeCount && iLen < int(sizeof(cBuf)); i++) {
		const double    r = c.uiCascadeUpdates[i] ? double(c.uiCascadeUpdates[i]) : 1.0;
		const uint64_t* p = c.ullPerSource[i];
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s%u: %.0f/%.0f/%.0f/%.0f/%.0f/%.0f/%.0f", i ? " | " : "", i,
		                 p[0] / r, p[1] / r, p[2] / r, p[3] / r, p[4] / r, p[5] / r, p[6] / r);
	}
	_MESSAGE("[origem] por cascata, média por redesenho (estáticos/dinâmicos/terreno/atores/folhas/LOD terreno/"
	         "LOD objetos): %s", cBuf);

	// Peças de ator podadas pelo tamanho mínimo (v0.2, passo 2; D45).
	iLen = 0;
	for (uint32_t i = 0; i < kCascadeCount && iLen < int(sizeof(cBuf)); i++) {
		const double r = c.uiCascadeUpdates[i] ? double(c.uiCascadeUpdates[i]) : 1.0;
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s%u: %.0f/%.0f", i ? " | " : "", i,
		                 c.ullActorSmall[0][i] / r, c.ullActorSmall[1][i] / r);
	}
	_MESSAGE("[origem] peças de ator podadas por tamanho, média por redesenho (rígidas/skinned): %s", cBuf);

	// Cortados pela vista da câmera (v0.5, D64).
	static_assert(CasterWalk::kCull_Count == 7);
	iLen = 0;
	for (uint32_t i = 0; i < kCascadeCount && iLen < int(sizeof(cBuf)); i++) {
		const double    r = c.uiCascadeUpdates[i] ? double(c.uiCascadeUpdates[i]) : 1.0;
		const uint64_t* p = c.ullViewCulled[i];
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s%u: %.0f/%.0f/%.1f/%.0f/%.0f/%.0f/%.0f", i ? " | " : "", i,
		                 p[0] / r, p[1] / r, p[2] / r, p[3] / r, p[4] / r, p[5] / r, p[6] / r);
	}
	_MESSAGE("[sombra] cortados pela vista (iVSCasterCulling %u, margem %.1f°), média por redesenho (refs paradas/"
	         "dinâmicas/atores/nós de terreno/LOD terreno/LOD objetos/nós de ref): %s", Settings::bCasterCulling.Bool(),
	         Settings::fCasterMargin.Float(), cBuf);

	// Os 8 tipos de form mais comuns entre as refs percorridas.
	uint32_t uiTop[8];
	uint32_t uiTopCount = 0;
	bool     bUsed[256] = {};
	for (uint32_t k = 0; k < 8; k++) {
		uint32_t uiBest = 256;
		for (uint32_t t = 0; t < 256; t++)
			if (!bUsed[t] && c.ullRefTypes[t] && (uiBest == 256 || c.ullRefTypes[t] > c.ullRefTypes[uiBest]))
				uiBest = t;
		if (uiBest == 256)
			break;
		bUsed[uiBest]       = true;
		uiTop[uiTopCount++] = uiBest;
	}
	iLen = 0;
	for (uint32_t k = 0; k < uiTopCount && iLen < int(sizeof(cBuf)); k++)
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s0x%02X %.1f", k ? ", " : "", uiTop[k],
		                 c.ullRefTypes[uiTop[k]] / an);
	if (!uiTopCount)
		snprintf(cBuf, sizeof(cBuf), "-");
	const uint64_t* d = c.ullDynamicRefs;
	_MESSAGE("[origem] refs de célula por frame, dinâmicas por motivo: portas %.1f, MSTT %.1f, outro tipo %.1f,"
	         " controlador %.1f, moveu %.1f | tipos mais comuns: %s", d[CasterWalk::kDyn_Door] / an,
	         d[CasterWalk::kDyn_Moveable] / an, d[CasterWalk::kDyn_OtherType] / an, d[CasterWalk::kDyn_Controller] / an,
	         d[CasterWalk::kDyn_Moved] / an, cBuf);
}

static_assert(CasterWalk::kDynGeo_Count == 5 && CasterWalk::kCtl_Count == 5);

// Dinâmicas por motivo e fração estática por cascata, controladores, Enable/Disable e fade (v0.2, passo 4).
// an: frames válidos; afSeconds: duração do intervalo.
void LogStatic(const Counters& c, double an, double afSeconds) {
	char cBuf[1024];
	int  iLen = 0;
	for (uint32_t i = 0; i < kCascadeCount && iLen < int(sizeof(cBuf)); i++) {
		const double    r = c.uiCascadeUpdates[i] ? double(c.uiCascadeUpdates[i]) : 1.0;
		const uint64_t* d = c.ullDynGeo[i];
		const uint64_t* p = c.ullPerSource[i];
		uint64_t ullTotal = 0;
		for (uint32_t k = 0; k < CasterWalk::kSrc_Count; k++)
			ullTotal += p[k];
		const uint64_t ullLayer = p[CasterWalk::kSrc_Land] + p[CasterWalk::kSrc_LodLand] + p[CasterWalk::kSrc_LodObject];
		const double   fTotal   = ullTotal ? double(ullTotal) : 1.0;
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s%u: %.0f/%.0f/%.0f/%.0f/%.0f, estática %.0f %% (0.1.10: %.0f %%)",
		                 i ? " | " : "", i, d[0] / r, d[1] / r, d[2] / r, d[3] / r, d[4] / r,
		                 100.0 * double(p[CasterWalk::kSrc_Static] + ullLayer) / fTotal,
		                 100.0 * double(c.ullStaticOld[i] + ullLayer) / fTotal);
	}
	_MESSAGE("[origem] dinâmicas por motivo, média por redesenho (tipo/moveu/controlador que move/visibilidade/"
	         "desconhecido) e fração estática (estáticos + terreno + LOD sobre o total): %s", cBuf);

	const int32_t iLayout = CasterWalk::ControllerLayout();
	iLen = 0;
	for (uint32_t k = 1; k < CasterWalk::kCtl_Count && iLen < int(sizeof(cBuf)); k++)
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s%s %.1f (refs %.1f, geometrias %.1f, moveram %.1f)",
		                 k > 1 ? ", " : "", CasterWalk::ControllerClassName(uint8_t(k)), c.ullCtlPerClass[k] / an,
		                 c.ullRefCtl[k] / an, c.ullCtlGeo[k] / an, c.ullCtlGeoMoved[k] / an);
	char cNames[1024];
	int  iNames = 0;
	bool bUsed[48] = {};
	for (uint32_t k = 0; k < 16 && iNames < int(sizeof(cNames)); k++) {
		uint32_t uiBest = 48;
		for (uint32_t t = 0; t < c.uiCtlNames; t++)
			if (!bUsed[t] && (uiBest == 48 || c.kCtlNames[t].ullCount > c.kCtlNames[uiBest].ullCount))
				uiBest = t;
		if (uiBest == 48)
			break;
		bUsed[uiBest] = true;
		const auto& n = c.kCtlNames[uiBest];
		iNames += snprintf(cNames + iNames, sizeof(cNames) - iNames, "%s%s (%s) %.1f", k ? ", " : "",
		                   n.pName ? n.pName : "?", CasterWalk::ControllerClassName(n.ucClass), n.ullCount / an);
	}
	if (!iNames)
		snprintf(cNames, sizeof(cNames), "-");
	_MESSAGE("[controlador] layout %s | por frame, por classe: %s | nomes: %s%s", iLayout > 0 ? "validado (cadeia)" :
	         iLayout < 0 ? "não validado (só a cabeça)" : "validando (só a cabeça)", cBuf, cNames,
	         c.ullCtlNameOverflow ? " (há nomes fora da tabela)" : "");

	const double s = afSeconds > 0.0 ? afSeconds : 1.0;
	_MESSAGE("[refs] Enable/Disable %.2f/s, raiz culled trocou %.2f/s, fade da raiz cruzou 0,25 %.2f/s | por frame: raiz no"
	         " meio do fade %.1f, desabilitadas com a raiz não culled %.1f", c.ullRefDisableToggles / s,
	         c.ullRefCulledToggles / s, c.ullRefFadeToggles / s, c.ullRefMidFade / an, c.ullRefDisabledVisible / an);
}

// CPU por pass do atlas e motivos do stale e dos redesenhos completos (v0.2, passo 1). an: frames válidos;
// afSeconds: duração do intervalo.
void LogAtlasDetail(const Counters& c, double an, double afSeconds) {
	_MESSAGE("[atlas cpu] ms médios: limpeza %.3f, estáticos %.3f (%.0f draws), atores %.3f (%.0f, %.0f paletas em %.3f),"
	         " folhas %.3f (%.0f), LOD %.3f (%.0f)", c.dClearCpuMs / an, c.dPassCpuMs[0] / an, c.ullPassDraws[0] / an,
	         c.dPassCpuMs[1] / an, c.ullPassDraws[1] / an, c.ullPalettes / an, c.dPaletteCpuMs / an, c.dPassCpuMs[2] / an,
	         c.ullPassDraws[2] / an, c.dPassCpuMs[3] / an, c.ullPassDraws[3] / an);
	const double s = afSeconds > 0.0 ? afSeconds : 1.0;
	char cBuf[768];
	int  iLen = 0;
	for (uint32_t i = 1; i < kCascadeCount && iLen < int(sizeof(cBuf)); i++) {
		const uint32_t* v = c.uiStale[i];
		const uint32_t* f = c.uiForced[i];
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen,
		                 "%scascata %u: velha %.1f/s (raio %.1f, sol %.1f, deslocamento %.1f, giro %.1f, vista %.1f), forçou"
		                 " %.1f/s (%.1f, %.1f, %.1f, %.1f, %.1f)", i > 1 ? " | " : "", i,
		                 (v[1] + v[2] + v[3] + v[4] + v[5]) / s, v[1] / s, v[2] / s, v[3] / s, v[4] / s, v[5] / s,
		                 (f[1] + f[2] + f[3] + f[4] + f[5]) / s, f[1] / s, f[2] / s, f[3] / s, f[4] / s, f[5] / s);
	}
	const uint32_t* u = c.uiFull;
	_MESSAGE("[stale] intervalo %.1f s | %s | completos: sem anterior %u, buraco %u, resolução %u, sol %u, skip %u, cache %u",
	         afSeconds, cBuf, u[kFull_NoPrevious], u[kFull_Gap], u[kFull_Resolution], u[kFull_SunJump], u[kFull_Skip],
	         u[kFull_Cache]);
}

static_assert(kLayer_Count == 7 && CasterWalk::kEvt_Count == 5);

// Cache da camada estática (v0.2, passo 5). afSeconds: duração do intervalo.
void LogCache(const Counters& c, double afSeconds) {
	if (!c.uiCacheFrames) {
		_MESSAGE("[cache] desligado ou sem frames com cache neste intervalo");
		return;
	}
	const double s  = afSeconds > 0.0 ? afSeconds : 1.0;
	const double cf = double(c.uiCacheFrames);
	char cBuf[512];
	int  iLen = 0;
	for (uint32_t i = 1; i < kCascadeCount && iLen < int(sizeof(cBuf)); i++) {
		const uint32_t* r = c.uiLayerRedraws[i];
		iLen += snprintf(cBuf + iLen, sizeof(cBuf) - iLen, "%s%u: %.2f/s (%.2f/%.2f/%.2f/%.2f/%.2f/%.2f)", i > 1 ? " | " : "",
		                 i, (r[1] + r[2] + r[3] + r[4] + r[5] + r[6]) / s, r[1] / s, r[2] / s, r[3] / s, r[4] / s, r[5] / s,
		                 r[6] / s);
	}
	const uint64_t* e = c.ullLayerEvents;
	_MESSAGE("[cache] frames com cache %u | redesenhos da camada por cascata (completo/sol/câmera/raio/células/evento): %s"
	         " | eventos/s: nova %.2f, moveu %.2f, disable %.2f, culled %.2f, sumiu %.2f (frames com evento %.2f/s)",
	         c.uiCacheFrames, cBuf, e[CasterWalk::kEvt_New] / s, e[CasterWalk::kEvt_Moved] / s,
	         e[CasterWalk::kEvt_Disabled] / s, e[CasterWalk::kEvt_Culled] / s, e[CasterWalk::kEvt_Gone] / s,
	         c.ullLayerEventFrames / s);
	_MESSAGE("[cache] por frame: refs paradas rastreadas %.0f, árvores puladas %.0f, quadrantes copiados %.2f, draws"
	         " estáticos evitados %.0f, CPU da cópia %.3f ms | redesenho: %u frames, %.0f draws e CPU %.3f ms (máx %.3f) por"
	         " frame com redesenho", c.ullLayerRefs / cf, c.ullLayerSkipped / cf, c.ullCopies / cf, c.ullAvoided / cf,
	         c.dCopyCpuMs / cf, c.uiLayerFrames, c.uiLayerFrames ? double(c.ullLayerDraws) / c.uiLayerFrames : 0.0,
	         c.uiLayerFrames ? c.dLayerCpuMs / c.uiLayerFrames : 0.0, c.fMaxLayerCpuMs);
}

void FlushIfDue(uint32_t auiFrame) {
	if (uiStartFrame == 0 || auiFrame < uiStartFrame) {
		uiStartFrame = auiFrame;
		kCounters    = {};
		QueryPerformanceCounter(&kIntervalStart);
		return;
	}
	uint32_t uiFrames = auiFrame - uiStartFrame;
	if (uiFrames < kInterval)
		return;

	if (Settings::bFrameStats.Bool()) {
		const Counters& c = kCounters;
		_MESSAGE("[stats] frames %u | hook %u (atlas %u, trava %u, câmera principal %u, outra %u, frames com >1 chamada %u)"
		         " | efeito %u (proj. de tela no Render %u) | IsActive %u (true %u) | proj _11 %.4f _22 %.4f -> FOV h %.1f v %.1f",
		         uiFrames, c.uiHookCalls, c.uiHookDrew, c.uiHookBlocked, c.uiHookMainCamera, c.uiHookOtherCamera,
		         c.uiHookMultiPerFrame, c.uiEffectRenders, c.uiEffectOrthoInRender, c.uiIsActiveCalls, c.uiIsActiveTrue,
		         c.fProj11, c.fProj22, FovDeg(c.fProj11), FovDeg(c.fProj22));
	}
	if (Settings::bFrameStats.Bool() && kCounters.uiShadowFrames) {
		const Counters& c = kCounters;
		const double n = double(c.uiShadowValid ? c.uiShadowValid : 1);
		const ShadowFrame& f = c.kLast;
		_MESSAGE("[sombra] válidos %u/%u | médias: células %.1f, refs %.0f (fora %.0f), nós %.0f, pequenos %.0f,"
		         " geometrias %.0f, desenhadas %.0f (máx %u) | descartes: sem buffer %.0f, skinned %.0f, alpha %.0f,"
		         " shader %.0f, flags %.0f, explodidos %.0f, árvore sem dados %.0f",
		         c.uiShadowValid, c.uiShadowFrames, c.ullCells / n, c.ullRefs / n, c.ullRefsCulled / n, c.ullNodes / n,
		         c.ullSmall / n, c.ullGeometry / n, c.ullDrawn / n, c.uiMaxDrawn,
		         c.ullRejected[0] / n, c.ullRejected[1] / n, c.ullRejected[2] / n, c.ullRejected[3] / n,
		         c.ullRejected[4] / n, c.ullRejected[5] / n, c.ullRejected[6] / n);
		_MESSAGE("[sombra] cascatas redesenhadas %.2f por frame (0: %u, 1: %u, 2: %u, 3: %u), redesenhos completos %u",
		         double(c.uiCascadesDrawn) / n, c.uiCascadeUpdates[0], c.uiCascadeUpdates[1], c.uiCascadeUpdates[2],
		         c.uiCascadeUpdates[3], c.uiFullRedraws);
		_MESSAGE("[sombra] alpha test %.0f, terreno %.0f, LOD terreno %.0f, LOD objetos %.0f, atores %.1f (skinned %.0f), troncos %.0f, folhas %.0f | por cascata (média por redesenho): %.0f / %.0f / %.0f / %.0f | CPU ms: travessia %.2f (máx %.2f), atlas %.2f (máx %.2f)",
		         c.ullAlphaTested / n, c.ullLand / n, c.ullLodPath[6] / n, c.ullLodObjPath[6] / n, c.ullActors / n, c.ullSkinned / n, c.ullBranches / n, c.ullLeaves / n, PerRedraw(c, 0), PerRedraw(c, 1), PerRedraw(c, 2), PerRedraw(c, 3),
		         c.dWalkMs / n, c.fMaxWalkMs, c.dDrawMs / n, c.fMaxDrawMs);
		if (c.uiBodyFrames) {
			const double b = double(c.uiBodyFrames);
			_MESSAGE("[sombra] jogador: %u frames com ossos restaurados ou cabelo | médias: raízes cabeça %.2f, braços %.2f,"
			         " arma %.2f, desconhecidas %.2f | nós restaurados %.1f | peças restauradas aceitas: rígidas %.1f, skinned %.1f |"
			         " FaceGen com alpha test %.1f", c.uiBodyFrames, c.ullBodyRoots[0] / b, c.ullBodyRoots[1] / b,
			         c.ullBodyRoots[2] / b, c.ullBodyUnknown / b, c.ullBodyNodes / b, c.ullBodyRigid / b, c.ullBodySkinned / b,
			         c.ullBodyBlend / b);
			if (c.uiBodyWidthFrames || c.uiBodyIKFrames || c.uiBodyIKFallback) {
				const double w = double(c.uiBodyWidthFrames ? c.uiBodyWidthFrames : 1);
				_MESSAGE("[sombra] jogador, braços (D67): %u frames com IK, %u com um lado no bloco (IK não fechou) | UpperArm L–R em %u frames, médias: corpo %.1f,"
				         " bloco %.1f, sombra %.1f un. | alcance máx. %.0f%%, %u frames com a mão fora do alcance (até %.1f un.)",
				         c.uiBodyIKFrames, c.uiBodyIKFallback, c.uiBodyWidthFrames, c.dBodyWidth[0] / w, c.dBodyWidth[1] / w,
				         c.dBodyWidth[2] / w, 100.0f * c.fBodyReachMax, c.uiBodyOutOfReach, c.fBodyGapMax);
			}
		}
		const uint64_t* l = c.ullLandPath;
		const uint64_t* r = c.ullLandRejected;
		_MESSAGE("[terreno] médias: células %.1f (sem raiz %.1f, poucos filhos %.1f, sem nó do terreno %.1f, culled %.1f,"
		         " fora das caixas %.1f, percorridas %.1f) | nós %.1f, geometrias %.1f | podados: culled %.1f, caixas %.1f,"
		         " fade %.1f | descartes: sem buffer %.1f, skinned %.1f, alpha %.1f, shader %.1f, flags %.1f, explodidos %.1f",
		         l[0] / n, l[1] / n, l[2] / n, l[3] / n, l[4] / n, l[5] / n, l[6] / n, l[7] / n, l[8] / n, l[9] / n,
		         l[10] / n, l[11] / n, r[0] / n, r[1] / n, r[2] / n, r[3] / n, r[4] / n, r[5] / n);
		const uint64_t* o  = c.ullLodPath;
		const uint64_t* ro = c.ullLodRejected;
		_MESSAGE("[lod] médias: raiz nula %.2f, inválida %.2f, culled %.2f, percorrida %.2f | nós %.1f, geometrias %.1f, aceitas %.1f |"
		         " bound degenerado %.1f | podados: culled %.1f, caixas %.1f, fade %.1f | descartes: sem buffer %.1f,"
		         " skinned %.1f, shader %.1f, explodidos %.1f | drop %.1f, área carregada relativa (%.0f, %.0f) ± (%.0f, %.0f)",
		         o[0] / n, o[1] / n, o[2] / n, o[3] / n, o[4] / n, o[5] / n, o[6] / n, o[7] / n, o[8] / n, o[9] / n, o[10] / n,
		         ro[0] / n, ro[1] / n, ro[3] / n, ro[5] / n, f.fLodLandDrop, f.fLoadedRange[0], f.fLoadedRange[1],
		         f.fLoadedRange[2], f.fLoadedRange[3]);
		const uint64_t* ob  = c.ullLodObjPath;
		const uint64_t* rb = c.ullLodObjRejected;
		_MESSAGE("[lod obj] médias: raiz nula %.2f, inválida %.2f, culled %.2f, percorrida %.2f | nós %.1f, geometrias %.1f,"
		         " aceitas %.1f | bound degenerado %.1f | podados: carregadas %.1f, culled %.1f, caixas/pequenos %.1f, fade %.1f |"
		         " descartes: sem buffer %.1f, skinned %.1f, alpha %.1f, shader %.1f, flags %.1f, explodidos %.1f",
		         ob[0] / n, ob[1] / n, ob[2] / n, ob[3] / n, ob[4] / n, ob[5] / n, ob[6] / n, ob[7] / n, ob[11] / n, ob[8] / n,
		         ob[9] / n, ob[10] / n, rb[0] / n, rb[1] / n, rb[2] / n, rb[3] / n, rb[4] / n, rb[5] / n);
		_MESSAGE("[sol] %s real (%.3f, %.3f, %.3f) -> usada (%.3f, %.3f, %.3f) | dayLight %.2f fade %.2f horizonte %.2f força %.2f | céu (%.2f, %.2f, %.2f)"
		         " | névoa %.0f-%.0f pot %.2f | FOV ×%.2f | centro 1-3 %s | raios %.0f / %.0f / %.0f / %.0f | texels %.2f / %.2f / %.2f / %.2f"
		         " | divisão 0/1 X %.0f, faixa z0 %.0f, frames: ativa %u, opção %u, tipo %u, esfera %u, sol %u, margem %u",
		         f.bMoon ? "lua" : "sol", f.kRawSunDir.x, f.kRawSunDir.y, f.kRawSunDir.z,
		         f.kSunDir.x, f.kSunDir.y, f.kSunDir.z, f.fDayLight, f.fFade, f.fHorizonFade, f.fStrength,
		         f.kSkyColor.r, f.kSkyColor.g, f.kSkyColor.b, f.fFogStart, f.fFogEnd, f.fFogPower, f.fFovFactor,
		         f.kCascades[1].bCameraCentered ? "câmera" : "direção", f.kCascades[0].fRadius,
		         f.kCascades[1].fRadius, f.kCascades[2].fRadius, f.kCascades[3].fRadius, f.kCascades[0].fTexelWorld,
		         f.kCascades[1].fTexelWorld, f.kCascades[2].fTexelWorld, f.kCascades[3].fTexelWorld, f.fNearSplitX,
		         f.kCascades[0].fDepthRange, c.uiSplitReason[kSplit_Active], c.uiSplitReason[kSplit_Option],
		         c.uiSplitReason[kSplit_Type], c.uiSplitReason[kSplit_Sphere], c.uiSplitReason[kSplit_Sun],
		         c.uiSplitReason[kSplit_Margin]);
		LARGE_INTEGER kNow, kFreq;
		QueryPerformanceCounter(&kNow);
		QueryPerformanceFrequency(&kFreq);
		const double fSeconds = double(kNow.QuadPart - kIntervalStart.QuadPart) / double(kFreq.QuadPart);
		LogSources(c, n);
		LogStatic(c, n, fSeconds);
		LogAtlasDetail(c, n, fSeconds);
		LogCache(c, fSeconds);
		StaticProbe::Flush(fSeconds);
	}
	if (Settings::bFrameStats.Bool())
		LogGpu(kCounters);
	uiStartFrame = auiFrame;
	kCounters    = {};
	QueryPerformanceCounter(&kIntervalStart);
}

} // namespace

uint32_t CurrentFrameID() {
	NiDX9Renderer* pRenderer = NiDX9Renderer::GetSingleton();
	return pRenderer ? pRenderer->m_uiFrameID : 0;
}

void OnHook(bool abDrewAtlas, bool abBlockedByLock, bool abMainCamera) {
	uint32_t uiFrame = CurrentFrameID();
	FlushIfDue(uiFrame);

	if (uiFrame == uiLastHookFrame) {
		if (++uiHookThisFrame == 2)
			kCounters.uiHookMultiPerFrame++;
	}
	else {
		uiLastHookFrame = uiFrame;
		uiHookThisFrame = 1;
	}

	kCounters.uiHookCalls++;
	kCounters.uiHookDrew        += abDrewAtlas;
	kCounters.uiHookBlocked     += abBlockedByLock;
	kCounters.uiHookMainCamera  += abMainCamera;
	kCounters.uiHookOtherCamera += !abMainCamera;
}

void OnEffectRender(const _D3DMATRIX& arProj, const _D3DMATRIX& arView, const NiPoint3& arViewCamPos,
                    NiCamera* apCamera, bool abRenderPerspective) {
	kCounters.uiEffectRenders++;
	kCounters.uiEffectOrthoInRender += !abRenderPerspective;
	kCounters.fProj11 = arProj._11;
	kCounters.fProj22 = arProj._22;

	if (!bLoggedView && Settings::bFrameStats.Bool()) {
		bLoggedView = true;
		const NiPoint3 kPos = apCamera ? apCamera->m_kWorld.m_Translate : NiPoint3{};
		_MESSAGE("[stats] primeira chamada do efeito (proj. do mundo no Render: %s): view _41 %.2f _42 %.2f _43 %.2f | câmera usada (%.2f, %.2f, %.2f)"
		         " | NiCamera (%.2f, %.2f, %.2f) | proj _33 %.6f _43 %.4f _34 %.1f _44 %.1f",
		         abRenderPerspective ? "sim" : "não, usada a do IsActive",
		         arView._41, arView._42, arView._43, arViewCamPos.x, arViewCamPos.y, arViewCamPos.z,
		         kPos.x, kPos.y, kPos.z, arProj._33, arProj._43, arProj._34, arProj._44);
	}
}

void OnShadow(const ShadowFrame& arFrame, const CasterWalk::Stats& arStats, uint32_t auiDrawn, float afWalkMs,
              float afDrawMs, uint32_t auiUpdateMask, bool abFull, const AtlasInfo& arAtlas) {
	Counters& c = kCounters;
	c.uiShadowFrames++;
	c.kLast = arFrame;
	if (!arFrame.bValid)
		return;
	c.uiShadowValid++;
	c.uiSplitReason[arFrame.ucSplitReason < kSplit_Count ? arFrame.ucSplitReason : uint8_t(kSplit_Option)]++;
	c.dClearCpuMs += arAtlas.fClearCpuMs;
	for (uint32_t p = 0; p < kAtlasPasses; p++) {
		c.dPassCpuMs[p]   += arAtlas.fPassCpuMs[p];
		c.ullPassDraws[p] += arAtlas.uiPassDraws[p];
	}
	c.ullPalettes   += arAtlas.uiPalettes;
	c.dPaletteCpuMs += arAtlas.fPaletteCpuMs;
	for (uint32_t i = 0; i < kCascadeCount; i++) {
		for (uint32_t k = 0; k < CasterWalk::kSrc_Count; k++)
			c.ullPerSource[i][k] += arStats.uiPerSource[i][k];
		for (uint32_t k = 0; k < 2; k++)
			c.ullActorSmall[k][i] += arStats.uiActorSmall[k][i];
		for (uint32_t k = 0; k < CasterWalk::kCull_Count; k++)
			c.ullViewCulled[i][k] += arStats.uiViewCulled[i][k];
		if (abFull || i == 0)
			continue;  // no redesenho completo o motivo não é avaliado; a cascata 0 sai sempre
		const uint8_t ucReason = arAtlas.ucStale[i] < kStale_Count ? arAtlas.ucStale[i] : uint8_t(kStale_None);
		c.uiStale[i][ucReason]++;
		if (arAtlas.uiForcedMask & (1u << i))
			c.uiForced[i][ucReason]++;
	}
	for (uint32_t k = 0; k < CasterWalk::kDyn_Count; k++)
		c.ullDynamicRefs[k] += arStats.uiDynamicRefs[k];
	for (uint32_t i = 0; i < kCascadeCount; i++) {
		for (uint32_t k = 0; k < CasterWalk::kDynGeo_Count; k++)
			c.ullDynGeo[i][k] += arStats.uiDynGeo[i][k];
		c.ullStaticOld[i] += arStats.uiStaticOld[i];
	}
	for (uint32_t k = 0; k < CasterWalk::kCtl_Count; k++) {
		c.ullCtlPerClass[k] += arStats.uiCtlPerClass[k];
		c.ullRefCtl[k]      += arStats.uiRefCtl[k];
		c.ullCtlGeo[k]      += arStats.uiCtlGeo[k];
		c.ullCtlGeoMoved[k] += arStats.uiCtlGeoMoved[k];
	}
	c.ullCtlNameOverflow += arStats.uiCtlNameOverflow;
	for (uint32_t k = 0; k < arStats.uiCtlNames; k++) {
		const CasterWalk::ControllerName& n = arStats.kCtlNames[k];
		uint32_t t = 0;
		while (t < c.uiCtlNames && c.kCtlNames[t].pName != n.pName)
			t++;
		if (t == c.uiCtlNames) {
			if (t == _countof(c.kCtlNames)) {
				c.ullCtlNameOverflow += n.uiCount;
				continue;
			}
			c.kCtlNames[c.uiCtlNames++] = { n.pName, n.ucClass, 0 };
		}
		c.kCtlNames[t].ullCount += n.uiCount;
	}
	c.ullRefDisableToggles  += arStats.uiRefDisableToggles;
	c.ullRefCulledToggles   += arStats.uiRefCulledToggles;
	c.ullRefFadeToggles     += arStats.uiRefFadeToggles;
	c.ullRefMidFade         += arStats.uiRefMidFade;
	c.ullRefDisabledVisible += arStats.uiRefDisabledVisible;
	for (uint32_t t = 0; t < 256; t++)
		c.ullRefTypes[t] += arStats.uiRefTypes[t];
	if (arAtlas.ucFull < kFull_Count)
		c.uiFull[arAtlas.ucFull]++;
	if (arAtlas.bCache) {
		c.uiCacheFrames++;
		for (uint32_t i = 1; i < kCascadeCount; i++)
			if ((arAtlas.uiLayerMask >> i) & 1u)
				c.uiLayerRedraws[i][arAtlas.ucLayerReason[i] < kLayer_Count ? arAtlas.ucLayerReason[i] : 0]++;
		for (uint32_t k = 0; k < CasterWalk::kEvt_Count; k++)
			c.ullLayerEvents[k] += arStats.uiLayerEvents[k];
		c.ullLayerEventFrames += arStats.uiLayerEventMask != 0;
		c.ullLayerRefs    += arStats.uiLayerRefs;
		c.ullLayerSkipped += arStats.uiLayerRefsSkipped;
		c.ullAvoided      += arAtlas.uiAvoidedDraws;
		c.dCopyCpuMs      += arAtlas.fCopyCpuMs;
		for (uint32_t i = 1; i < kCascadeCount; i++)
			c.ullCopies += (arAtlas.uiCopyMask >> i) & 1u;
		if (arAtlas.uiLayerMask) {
			c.uiLayerFrames++;
			c.ullLayerDraws  += arAtlas.uiLayerDraws;
			c.dLayerCpuMs    += arAtlas.fLayerCpuMs;
			c.fMaxLayerCpuMs  = fmaxf(c.fMaxLayerCpuMs, arAtlas.fLayerCpuMs);
		}
	}
	c.uiFullRedraws += abFull;
	for (uint32_t i = 0; i < kCascadeCount; i++) {
		const bool bDrawn = (auiUpdateMask >> i) & 1u;
		c.uiCascadesDrawn     += bDrawn;
		c.uiCascadeUpdates[i] += bDrawn;
	}
	c.ullCells      += arStats.uiCells;
	c.ullRefs       += arStats.uiRefs;
	c.ullRefsCulled += arStats.uiRefsCulled;
	c.ullNodes      += arStats.uiNodes;
	c.ullSmall      += arStats.uiSmall;
	c.ullGeometry   += arStats.uiGeometry;
	c.ullDrawn      += auiDrawn;
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullRejected[i] += arStats.uiRejected[i];
	for (uint32_t i = 0; i < kCascadeCount; i++)
		c.ullPerCascade[i] += arStats.uiPerCascade[i];
	static_assert(sizeof(CasterWalk::LandStats) == sizeof(uint32_t) * (12 + CasterWalk::kReject_Count));
	uint32_t pLand[12];
	memcpy(pLand, &arStats.kLand, sizeof(pLand));
	for (uint32_t i = 0; i < 12; i++)
		c.ullLandPath[i] += pLand[i];
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullLandRejected[i] += arStats.kLand.uiRejected[i];
	static_assert(sizeof(CasterWalk::LodStats) == sizeof(uint32_t) * (CasterWalk::kLodPathCount + CasterWalk::kReject_Count));
	uint32_t pLod[CasterWalk::kLodPathCount];
	memcpy(pLod, &arStats.kLod, sizeof(pLod));
	for (uint32_t i = 0; i < CasterWalk::kLodPathCount; i++)
		c.ullLodPath[i] += pLod[i];
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullLodRejected[i] += arStats.kLod.uiRejected[i];
	memcpy(pLod, &arStats.kLodObj, sizeof(pLod));
	for (uint32_t i = 0; i < CasterWalk::kLodPathCount; i++)
		c.ullLodObjPath[i] += pLod[i];
	for (uint32_t i = 0; i < CasterWalk::kReject_Count; i++)
		c.ullLodObjRejected[i] += arStats.kLodObj.uiRejected[i];
	c.ullAlphaTested += arStats.uiAlphaTested;
	c.ullLand        += arStats.uiLand;
	c.ullSkinned     += arStats.uiSkinned;
	c.ullActors      += arStats.uiActors;
	c.ullBranches    += arStats.uiBranches;
	c.ullLeaves      += arStats.uiLeaves;
	if (arStats.uiPlayerNodes || arStats.uiPlayerUnknownRoots || arStats.uiPlayerBlend) {
		c.uiBodyFrames++;
		for (uint32_t i = 0; i < 3; i++)
			c.ullBodyRoots[i] += arStats.uiPlayerRoots[i];
		c.ullBodyUnknown += arStats.uiPlayerUnknownRoots;
		c.ullBodyNodes   += arStats.uiPlayerNodes;
		c.ullBodyRigid   += arStats.uiPlayerRigid;
		c.ullBodyBlend   += arStats.uiPlayerBlend;
		c.ullBodySkinned += arStats.uiPlayerSkinned;
		c.uiBodyIKFallback += arStats.uiPlayerIKFallback != 0;
		if (arStats.uiPlayerIKSides) {
			c.uiBodyIKFrames++;
			c.uiBodyOutOfReach += arStats.fPlayerHandGap > 0.1f;  // folga acima do arredondamento
			c.fBodyReachMax = fmaxf(c.fBodyReachMax, arStats.fPlayerReach);
			c.fBodyGapMax   = fmaxf(c.fBodyGapMax, arStats.fPlayerHandGap);
		}
		const float* w = arStats.fPlayerArmWidth;
		if (w[0] > 0.0f && w[1] > 0.0f && w[2] > 0.0f) {
			c.uiBodyWidthFrames++;
			for (uint32_t i = 0; i < 3; i++)
				c.dBodyWidth[i] += w[i];
		}
	}
	c.dWalkMs   += afWalkMs;
	c.dDrawMs   += afDrawMs;
	c.fMaxWalkMs = fmaxf(c.fMaxWalkMs, afWalkMs);
	c.fMaxDrawMs = fmaxf(c.fMaxDrawMs, afDrawMs);
	if (auiDrawn > c.uiMaxDrawn)
		c.uiMaxDrawn = auiDrawn;
}

void OnGpu(const float* afMs, uint32_t auiDraws) {
	Counters& c = kCounters;
	float fTotal = 0.0f;
	bool  bAny   = false;
	for (uint32_t i = 0; i < GpuTimer::kSeg_Count; i++) {
		if (!(afMs[i] >= 0.0f))
			continue;
		c.uiGpuSegFrames[i]++;
		c.dGpuMs[i]    += afMs[i];
		c.fGpuMaxMs[i]  = fmaxf(c.fGpuMaxMs[i], afMs[i]);
		if (i < GpuTimer::kSeg_TopCount)
			fTotal += afMs[i];  // as partes do atlas já estão dentro dele
		bAny = true;
	}
	if (!bAny)
		return;
	const float fAtlas = afMs[GpuTimer::kSeg_Atlas];
	if (fAtlas >= 0.0f) {
		// Resto: só com as partes de todo frame medidas (sem casters o CasterDraw não emite os passes). A camada e
		// a cópia (v0.2, passo 5) não saem em todo frame: entram quando medidas.
		float fParts = 0.0f;
		bool  bAll   = true;
		for (uint32_t i = GpuTimer::kSeg_TopCount; i < GpuTimer::kSeg_Count; i++) {
			const bool bOptional = i == GpuTimer::kSeg_AtlasLayer || i == GpuTimer::kSeg_AtlasCopy;
			if (afMs[i] >= 0.0f)
				fParts += afMs[i];
			else if (!bOptional)
				bAll = false;
		}
		if (bAll) {
			c.uiGpuRestFrames++;
			c.dGpuRestMs += fAtlas - fParts;
		}
		const double x = double(auiDraws), y = double(fAtlas);
		c.uiRegMinDraws = c.uiRegFrames ? (auiDraws < c.uiRegMinDraws ? auiDraws : c.uiRegMinDraws) : auiDraws;
		c.uiRegMaxDraws = c.uiRegFrames ? (auiDraws > c.uiRegMaxDraws ? auiDraws : c.uiRegMaxDraws) : auiDraws;
		c.uiRegFrames++;
		c.dRegX  += x;
		c.dRegY  += y;
		c.dRegXY += x * y;
		c.dRegXX += x * x;
		c.dRegYY += y * y;
	}
	c.uiGpuFrames++;
	if (afMs[GpuTimer::kSeg_Atlas] >= 0.0f && afMs[GpuTimer::kSeg_Apply] >= 0.0f) {
		c.uiGpuFullFrames++;
		c.dGpuTotalMs   += fTotal;
		c.fGpuMaxTotalMs = fmaxf(c.fGpuMaxTotalMs, fTotal);
	}
}

void OnGpuDrop(uint32_t auiReason) {
	if (auiReason < GpuTimer::kDrop_Count)
		kCounters.uiGpuDrops[auiReason]++;
}

void OnEffectIsActive(bool abActive) {
	kCounters.uiIsActiveCalls++;
	kCounters.uiIsActiveTrue += abActive;
}

} // namespace FrameStats
