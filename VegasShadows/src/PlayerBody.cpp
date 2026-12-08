#include "PlayerBody.hpp"

#include "FrameStats.hpp"

#include "Game/World.hpp"

#include "Gamebryo/NiGeometry.hpp"
#include "Gamebryo/NiNode.hpp"
#include "Gamebryo/NiSkinData.hpp"
#include "Gamebryo/NiSkinInstance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

namespace PlayerBody {

namespace {

constexpr uint32_t kMaxDepth   = 64;
constexpr uint32_t kMaxEntries = 4096;  // árvore do jogador: ~400 nós no 42º teste
constexpr uint32_t kMaxRootLogs = 20;   // linhas "[jogador] raízes" por sessão

struct Entry {
	const NiAVObject* pObject;
	NiTransform       kWorld;
	uint8_t           ucPart;
};

struct StackItem {
	NiAVObject* pObject;
	int32_t     iParent;  // índice em g_kTable do pai restaurado; -1 = pai não restaurado
	uint8_t     ucPart;
	uint8_t     ucDepth;
	uint8_t     ucSide;   // retarget: 0 = fora dos braços, 1 = sob Bip01 L Clavicle, 2 = sob Bip01 R Clavicle
};

// Estáticos: o Impl roda dentro de um __try e não pode depender de destrutores.
std::vector<Entry>     g_kTable;
std::vector<StackItem> g_kStack;
uint32_t               g_uiParts = 0;  // partes publicadas (bits de iVSFirstPersonBody)
bool                   g_bActive = false;
Stats                  g_kStats  = {};

// Raízes deste frame, para a linha "[jogador]" quando o conjunto muda.
constexpr uint32_t kMaxRoots = 8;
const NiAVObject* g_pRoots[kMaxRoots];
uint32_t          g_uiRoots = 0;
const NiAVObject* g_pLastRoots[kMaxRoots];
uint32_t          g_uiLastRoots = 0;
uint32_t          g_uiRootLogs  = 0;
char              g_szRoots[512];
uint32_t          g_uiLastPose = 0;

// Retarget da pose de 1ª pessoa (D62), refeito por frame.
struct NameEntry {
	const char* pName;
	NiAVObject* pNode;
	uint32_t    uiOrder;  // pré-ordem: entre nomes iguais vale o primeiro
};
std::vector<NameEntry> g_kVMNames[2];   // nós sob a clavícula L/R do viewmodel, ordenados por nome
uint32_t               g_uiPose = 0;     // iVSFirstPersonPose: 0 = 3ª pessoa, 1 = câmera (o 2 = tronco saiu, D68)
bool                   g_bRetarget[2] = {};
NiMatrix3              g_kClavRot[2];    // rotação do mundo da clavícula L/R na sombra
NiPoint3               g_kClavPos[2];    // posição do mundo da clavícula L/R na sombra (bloco do viewmodel, D63)

// IK dos braços (D67), por lado: com g_bIK a clavícula fica com o mundo de 3ª pessoa, o braço e o antebraço com
// g_kIKRot e a mão com o mundo inteiro do bloco. Sem g_bIK o lado fica com o bloco do D63.
enum { kBone_Upper, kBone_Fore, kBone_Hand, kBone_Count };
bool              g_bIK[2] = {};
const NiAVObject* g_pIKClav[2];               // clavícula do corpo achada no PrepareIK (só ela troca o bloco pelo IK)
const NiAVObject* g_pIKBone[2][kBone_Count];  // UpperArm, Forearm e Hand do corpo
NiMatrix3         g_kIKRot[2][2];             // rotação do mundo do UpperArm e do Forearm
NiTransform       g_kIKHand[2];               // mundo da mão (o do bloco)
const NiAVObject* g_pUpperArm[2];             // UpperArm do corpo, para medir a largura publicada (com ou sem IK)
NiPoint3          g_kUpperArmPos[2];          // posição publicada do UpperArm L/R neste frame
bool              g_bUpperArmPos[2] = {};

const char* SafeName(const NiAVObject* apObject) {
	const char* pName = apObject ? apObject->GetName() : nullptr;
	return pName && *pName ? pName : "-";
}

bool IsFiniteTransform(const NiTransform& arXf) {
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			if (!std::isfinite(arXf.m_Rotate.m_pEntry[r][c]))
				return false;
	return std::isfinite(arXf.m_Translate.x) && std::isfinite(arXf.m_Translate.y) && std::isfinite(arXf.m_Translate.z) &&
	       std::isfinite(arXf.m_fScale) && fabsf(arXf.m_fScale) < 1000.0f;
}

// Mundo = pai ∘ local (Gamebryo): R = Rp·Rl, t = tp + sp·Rp·tl, s = sp·sl.
void Compose(const NiTransform& arParent, const NiTransform& arLocal, NiTransform& arOut) {
	const NiMatrix3& p = arParent.m_Rotate;
	const NiMatrix3& l = arLocal.m_Rotate;
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			arOut.m_Rotate.m_pEntry[r][c] = p.m_pEntry[r][0] * l.m_pEntry[0][c] + p.m_pEntry[r][1] * l.m_pEntry[1][c] +
			                                p.m_pEntry[r][2] * l.m_pEntry[2][c];
	const NiPoint3& t = arLocal.m_Translate;
	const float s = arParent.m_fScale;
	arOut.m_Translate.x = arParent.m_Translate.x + s * (p.m_pEntry[0][0] * t.x + p.m_pEntry[0][1] * t.y + p.m_pEntry[0][2] * t.z);
	arOut.m_Translate.y = arParent.m_Translate.y + s * (p.m_pEntry[1][0] * t.x + p.m_pEntry[1][1] * t.y + p.m_pEntry[1][2] * t.z);
	arOut.m_Translate.z = arParent.m_Translate.z + s * (p.m_pEntry[2][0] * t.x + p.m_pEntry[2][1] * t.y + p.m_pEntry[2][2] * t.z);
	arOut.m_fScale = s * arLocal.m_fScale;
}

constexpr float kRadToDeg = 57.2957795f;

// o = a·b
void MulRot(const NiMatrix3& a, const NiMatrix3& b, NiMatrix3& o) {
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			o.m_pEntry[r][c] = a.m_pEntry[r][0] * b.m_pEntry[0][c] + a.m_pEntry[r][1] * b.m_pEntry[1][c] +
			                   a.m_pEntry[r][2] * b.m_pEntry[2][c];
}

// o = a·bᵀ
void MulRotT(const NiMatrix3& a, const NiMatrix3& b, NiMatrix3& o) {
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			o.m_pEntry[r][c] = a.m_pEntry[r][0] * b.m_pEntry[c][0] + a.m_pEntry[r][1] * b.m_pEntry[c][1] +
			                   a.m_pEntry[r][2] * b.m_pEntry[c][2];
}

// Ângulo da rotação aᵀ·b, em graus.
float RotAngle(const NiMatrix3& a, const NiMatrix3& b) {
	float fTrace = 0.0f;
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			fTrace += a.m_pEntry[r][c] * b.m_pEntry[r][c];
	if (!std::isfinite(fTrace))
		return NAN;  // sai "nan" no log, não 180°
	const float fCos = std::min(1.0f, std::max(-1.0f, (fTrace - 1.0f) * 0.5f));
	return acosf(fCos) * kRadToDeg;
}

// Inversa de um NiTransform: R' = Rᵀ, s' = 1/s, t' = −s'·Rᵀ·t.
void Invert(const NiTransform& x, NiTransform& o) {
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			o.m_Rotate.m_pEntry[r][c] = x.m_Rotate.m_pEntry[c][r];
	o.m_fScale = x.m_fScale != 0.0f ? 1.0f / x.m_fScale : 0.0f;
	const NiPoint3& t = x.m_Translate;
	const NiMatrix3& m = o.m_Rotate;
	o.m_Translate.x = -o.m_fScale * (m.m_pEntry[0][0] * t.x + m.m_pEntry[0][1] * t.y + m.m_pEntry[0][2] * t.z);
	o.m_Translate.y = -o.m_fScale * (m.m_pEntry[1][0] * t.x + m.m_pEntry[1][1] * t.y + m.m_pEntry[1][2] * t.z);
	o.m_Translate.z = -o.m_fScale * (m.m_pEntry[2][0] * t.x + m.m_pEntry[2][1] * t.y + m.m_pEntry[2][2] * t.z);
}

// Euler XYZ em graus (M = Rx·Ry·Rz), só para leitura no log.
void Euler(const NiMatrix3& m, float o[3]) {
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			if (!std::isfinite(m.m_pEntry[r][c])) {
				o[0] = o[1] = o[2] = NAN;
				return;
			}
	const float fSy = std::min(1.0f, std::max(-1.0f, m.m_pEntry[0][2]));
	o[1] = asinf(fSy);
	if (fabsf(fSy) < 0.9999f) {
		o[0] = atan2f(-m.m_pEntry[1][2], m.m_pEntry[2][2]);
		o[2] = atan2f(-m.m_pEntry[0][1], m.m_pEntry[0][0]);
	}
	else {
		o[0] = atan2f(m.m_pEntry[2][1], m.m_pEntry[1][1]);
		o[2] = 0.0f;
	}
	for (int i = 0; i < 3; i++)
		o[i] *= kRadToDeg;
}

float Dist(const NiPoint3& a, const NiPoint3& b) {
	const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
	return sqrtf(x * x + y * y + z * z);
}

// --- Vetores do IK (D67) ---
NiPoint3 Cross(const NiPoint3& a, const NiPoint3& b) {
	return NiPoint3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

float Len(const NiPoint3& a) {
	return sqrtf(a * a);
}

// Normaliza no lugar; false com comprimento ≤ afMin ou não finito (o vetor fica como estava).
bool Normalize(NiPoint3& a, float afMin = 1e-4f) {
	const float f = Len(a);
	if (!(f > afMin) || !std::isfinite(f))
		return false;
	a = a * (1.0f / f);
	return true;
}

// Base ortonormal: colunas [x, y⊥, x×y⊥], com x na direção de ax e y⊥ a parte de ay perpendicular a x.
bool Frame(NiPoint3 x, NiPoint3 y, NiMatrix3& o) {
	if (!Normalize(x))
		return false;
	y = y - (y * x) * x;
	if (!Normalize(y))
		return false;
	const NiPoint3 z = Cross(x, y);
	for (uint32_t r = 0; r < 3; r++) {
		o.m_pEntry[r][0] = x[r];
		o.m_pEntry[r][1] = y[r];
		o.m_pEntry[r][2] = z[r];
	}
	return true;
}

// Rotação que leva o osso do bloco (eixo dirB, dobradiça nB) ao do IK (dirN, nN), aplicada à rotação do bloco:
// Frame(dirN, nN)·Frame(dirB, nB)ᵀ·arBlock. O giro em torno do eixo do osso fica relativo à dobradiça.
bool Reorient(const NiPoint3& dirB, const NiPoint3& nB, const NiPoint3& dirN, const NiPoint3& nN,
              const NiMatrix3& arBlock, NiMatrix3& arOut) {
	NiMatrix3 kFB, kFN, kQ;
	if (!Frame(dirB, nB, kFB) || !Frame(dirN, nN, kFN))
		return false;
	MulRotT(kFN, kFB, kQ);
	MulRot(kQ, arBlock, arOut);
	return true;
}

bool IsBnB(const NiAVObject* apObject) {
	return strncmp(SafeName(apObject), "B42BnB", 6) == 0;
}

const char* RttiName(const NiAVObject* apObject) {
	const char* pName = apObject->GetRTTIName();
	return pName ? pName : "?";
}

// Primeiro objeto com o nome na subárvore (pré-ordem, sem descer em B42BnB*); aruiCount soma os de mesmo nome.
NiAVObject* FindInSubtree(NiAVObject* apRoot, const char* apName, uint32_t& aruiCount, uint32_t auiDepth = 0) {
	if (!World::IsGameObject(apRoot) || auiDepth > kMaxDepth || IsBnB(apRoot))
		return nullptr;
	NiAVObject* pFound = nullptr;
	if (!strcmp(SafeName(apRoot), apName)) {
		pFound = apRoot;
		aruiCount++;
	}
	if (NiNode* pNode = apRoot->IsNode())
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++) {
			NiAVObject* p = FindInSubtree(pNode->m_kChildren.m_pBase[i], apName, aruiCount, auiDepth + 1);
			if (!pFound)
				pFound = p;
		}
	return pFound;
}

NiAVObject* FindInSubtree(NiAVObject* apRoot, const char* apName) {
	uint32_t uiCount = 0;
	return FindInSubtree(apRoot, apName, uiCount);
}

// Primeiro objeto com o nome (pré-ordem, sem B42BnB*), parando no achado: para o caminho por frame.
NiAVObject* FindFirst(NiAVObject* apRoot, const char* apName, uint32_t auiDepth = 0) {
	if (!World::IsGameObject(apRoot) || auiDepth > kMaxDepth || IsBnB(apRoot))
		return nullptr;
	if (!strcmp(SafeName(apRoot), apName))
		return apRoot;
	if (NiNode* pNode = apRoot->IsNode())
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++)
			if (NiAVObject* p = FindFirst(pNode->m_kChildren.m_pBase[i], apName, auiDepth + 1))
				return p;
	return nullptr;
}

// Mundo de um nó do corpo pelos locais desde a raiz: igual ao mundo restaurado sob o colapso e ao m_kWorld fora dele.
bool WorldByLocals(NiAVObject* apRoot, NiAVObject* apObject, NiTransform& arOut) {
	NiAVObject* pPath[kMaxDepth + 1];
	uint32_t uiPath = 0;
	for (NiAVObject* p = apObject; p != apRoot; p = p->m_pkParent) {
		if (!World::IsGameObject(p) || uiPath > kMaxDepth)
			return false;
		pPath[uiPath++] = p;
	}
	arOut = apRoot->m_kWorld;
	while (uiPath) {
		NiTransform kNext;
		Compose(arOut, pPath[--uiPath]->m_kLocal, kNext);
		arOut = kNext;
	}
	return IsFiniteTransform(arOut);
}

// --- Retarget (D62) ---
constexpr const char* kClavicles[2] = { "Bip01 L Clavicle", "Bip01 R Clavicle" };

void BuildNames(NiAVObject* apObject, std::vector<NameEntry>& arNames, uint32_t auiDepth) {
	if (!World::IsGameObject(apObject) || auiDepth > kMaxDepth || IsBnB(apObject))
		return;
	const char* pName = SafeName(apObject);
	if (strcmp(pName, "-")) {
		NameEntry e;
		e.pName   = pName;
		e.pNode   = apObject;
		e.uiOrder = uint32_t(arNames.size());
		arNames.push_back(e);
	}
	if (NiNode* pNode = apObject->IsNode())
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++)
			BuildNames(pNode->m_kChildren.m_pBase[i], arNames, auiDepth + 1);
}

NiAVObject* FindName(const std::vector<NameEntry>& arNames, const char* apName) {
	auto it = std::lower_bound(arNames.begin(), arNames.end(), apName,
	                           [](const NameEntry& e, const char* p) { return strcmp(e.pName, p) < 0; });
	return it != arNames.end() && !strcmp(it->pName, apName) ? it->pNode : nullptr;
}

// Local de um nó sob a clavícula do lado auiSide na pose de 1ª pessoa (D62): rotação local do nó de mesmo nome no
// viewmodel, translação e escala de 3ª pessoa. Sem par, o local de 3ª pessoa (abPaired = false).
NiTransform RetargetLocal(const NiAVObject* apObject, uint32_t auiSide, bool& abPaired) {
	NiTransform kLocal = apObject->m_kLocal;
	const char* pName = SafeName(apObject);
	NiAVObject* pVM = strcmp(pName, "-") ? FindName(g_kVMNames[auiSide], pName) : nullptr;
	abPaired = pVM != nullptr;
	if (pVM)
		kLocal.m_Rotate = pVM->m_kLocal.m_Rotate;
	return kLocal;
}

// --- IK dos braços (D67) ---
constexpr const char* kUpperArms[2] = { "Bip01 L UpperArm", "Bip01 R UpperArm" };
constexpr const char* kForearms[2]  = { "Bip01 L Forearm", "Bip01 R Forearm" };
constexpr const char* kHands[2]     = { "Bip01 L Hand", "Bip01 R Hand" };
constexpr uint32_t    kMaxForeToHand = 4;  // nós do Forearm (exclusive) à Hand (inclusive): no lado L há o "SC Hand"

struct ArmChain {
	bool     bChain;       // a cadeia fechou: kShoulder e kBlockUpper valem
	NiPoint3 kShoulder;    // UpperArm do corpo (sob a clavícula de 3ª pessoa)
	NiPoint3 kBlockUpper;  // UpperArm do bloco (D63)
};

// IK de um braço. A cadeia do bloco é o que o D63 publicaria (clavícula do bloco e locais do retarget até a mão);
// o ombro é o UpperArm sob a clavícula de 3ª pessoa. Braço e antebraço vão do ombro até a mão do bloco, com o cotovelo
// do bloco como polo; a mão fica com o mundo do bloco (fora do alcance o braço estica na direção dela).
// false = o lado fica com o bloco (cadeia que não fecha ou conta degenerada).
bool PrepareIK(uint32_t s, NiAVObject* apBodyClav, const NiTransform& arBodyClav, ArmChain& arChain) {
	arChain.bChain = false;
	NiAVObject* pUpper = FindFirst(apBodyClav, kUpperArms[s]);
	if (!pUpper || pUpper->m_pkParent != apBodyClav)
		return false;
	g_pUpperArm[s] = pUpper;
	NiAVObject* pFore = FindFirst(pUpper, kForearms[s]);
	if (!pFore || pFore->m_pkParent != pUpper)
		return false;
	NiAVObject* pHand = FindFirst(pFore, kHands[s]);
	NiAVObject* pPath[kMaxForeToHand];
	uint32_t uiPath = 0;
	NiAVObject* p = pHand;
	while (p && p != pFore && uiPath < kMaxForeToHand) {
		pPath[uiPath++] = p;
		p = p->m_pkParent;
	}
	if (!pHand || p != pFore)
		return false;

	// Cadeia do bloco.
	NiTransform kClavB;
	kClavB.m_Rotate    = g_kClavRot[s];
	kClavB.m_Translate = g_kClavPos[s];
	kClavB.m_fScale    = arBodyClav.m_fScale;
	bool bPaired;
	NiTransform kUpperB, kForeB, kHandB;
	Compose(kClavB, RetargetLocal(pUpper, s, bPaired), kUpperB);
	Compose(kUpperB, RetargetLocal(pFore, s, bPaired), kForeB);
	kHandB = kForeB;
	for (uint32_t i = uiPath; i-- > 0;) {
		NiTransform kNext;
		Compose(kHandB, RetargetLocal(pPath[i], s, bPaired), kNext);
		kHandB = kNext;
	}
	// Ombro do corpo como o UpdateImpl o publica (a translação não depende da rotação local).
	NiTransform kUpperN;
	Compose(arBodyClav, pUpper->m_kLocal, kUpperN);
	if (!IsFiniteTransform(kUpperB) || !IsFiniteTransform(kForeB) || !IsFiniteTransform(kHandB) ||
	    !IsFiniteTransform(kUpperN))
		return false;
	const NiPoint3 S  = kUpperN.m_Translate;
	const NiPoint3 Ub = kUpperB.m_Translate;
	const NiPoint3 Eb = kForeB.m_Translate;
	const NiPoint3 T  = kHandB.m_Translate;
	arChain.bChain      = true;
	arChain.kShoulder   = S;
	arChain.kBlockUpper = Ub;

	// Dois ossos: comprimentos do corpo (as translações e escalas do bloco são as de 3ª pessoa).
	const float L1 = Dist(Eb, Ub), L2 = Dist(T, Eb);
	if (!(L1 > 1e-2f && L2 > 1e-2f))
		return false;
	NiPoint3 u = T - S;
	const float d = Len(u);
	if (!Normalize(u))
		return false;
	// Dobradiça do bloco pelas direções dos dois ossos: aceita com o cotovelo dobrado mais de ~1° (|sen| > kMinSin);
	// abaixo disso ela é ruído numérico e trocaria o giro dos ossos de um frame para o outro.
	constexpr float kMinSin = 0.02f;
	NiPoint3 dU = Eb - Ub, dF = T - Eb;
	NiPoint3 nB;
	bool bBlockHinge = Normalize(dU) && Normalize(dF);
	if (bBlockHinge) {
		nB = Cross(dU, dF);
		bBlockHinge = Len(nB) > kMinSin && Normalize(nB);
	}
	// Polo: o cotovelo dobra para o mesmo lado que no bloco. Com a dobradiça do bloco, v = u × nB, que dá
	// v × u = nB sem a parte ao longo de u (o sentido não inverte com o ombro deslocado). Sem ela (braço do bloco
	// quase reto), o cotovelo do bloco na parte perpendicular à reta ombro → mão; sem os dois, fica o bloco.
	NiPoint3 v;
	if (bBlockHinge) {
		v = Cross(u, nB);
		if (!Normalize(v))
			return false;
	}
	else {
		v = (Eb - S) - ((Eb - S) * u) * u;
		if (Len(v) < kMinSin * L1 || !Normalize(v))
			return false;
	}
	const NiPoint3 n = Cross(v, u);  // dobradiça do IK: v ⟂ u, unitária
	if (!bBlockHinge)
		nB = n;
	const float dc = std::min(L1 + L2, std::max(fabsf(L1 - L2) + 1e-3f, d));
	const float a  = (L1 * L1 - L2 * L2 + dc * dc) / (2.0f * dc);
	const float h  = sqrtf(std::max(0.0f, L1 * L1 - a * a));
	const NiPoint3 E = S + a * u + h * v;
	if (!Reorient(Eb - Ub, nB, E - S, n, kUpperB.m_Rotate, g_kIKRot[s][0]) ||
	    !Reorient(T - Eb, nB, T - E, n, kForeB.m_Rotate, g_kIKRot[s][1]))
		return false;
	for (uint32_t b = 0; b < 2; b++)
		for (uint32_t r = 0; r < 3; r++)
			for (uint32_t c = 0; c < 3; c++)
				if (!std::isfinite(g_kIKRot[s][b].m_pEntry[r][c]))
					return false;
	g_pIKClav[s]              = apBodyClav;
	g_pIKBone[s][kBone_Upper] = pUpper;
	g_pIKBone[s][kBone_Fore]  = pFore;
	g_pIKBone[s][kBone_Hand]  = pHand;
	g_kIKHand[s] = kHandB;
	g_kStats.fReach[s]   = d / (L1 + L2);
	g_kStats.fHandGap[s] = std::max(0.0f, d - (L1 + L2));
	return true;
}

// Âncora e mapas de nomes do frame (D62, D63). Os braços do viewmodel entram como um bloco:
// - rotação do mundo de cada clavícula: Rδ·R_vm(clavícula), com Rδ = R_corpo(A)·R_vm(A)ᵀ e A = a raiz (câmera);
// - posição: M + s·Rδ·(clavVM − m), com M e m os pontos médios das clavículas do corpo (restauradas) e do viewmodel.
// Assim as duas mãos e a arma ficam entre si como no viewmodel (a mão de apoio no grip) e o bloco fica centrado nos
// ombros do corpo. O mundo do viewmodel sai dos locais (o local da mão anda à frente do mundo no Collect, 45º teste).
// Depois, por lado, o IK do D67 (PrepareIK): a sombra fica com a clavícula de 3ª pessoa e só a mão do bloco; o bloco
// inteiro só vale no lado em que o IK não fecha.
void PrepareRetarget(NiNode* apBodyRoot, NiNode* apVMRoot) {
	g_bRetarget[0] = g_bRetarget[1] = false;
	g_bIK[0] = g_bIK[1] = false;
	if (!g_uiPose || !(g_uiParts & (kPart_Arms | kPart_Weapon)) || !World::IsGameObject(apVMRoot) ||
	    (apVMRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED))
		return;  // viewmodel oculto: a animação dele pode estar parada
	// Âncora: a raiz (câmera). A do tronco (Bip01 Spine2) saiu na 0.5.2 (D68).
	const NiTransform& kBodyA = apBodyRoot->m_kWorld;
	const NiTransform& kVMA   = apVMRoot->m_kWorld;
	if (!IsFiniteTransform(kBodyA) || !IsFiniteTransform(kVMA) || kVMA.m_fScale < 1e-3f)
		return;
	NiMatrix3 kDelta;
	MulRotT(kBodyA.m_Rotate, kVMA.m_Rotate, kDelta);
	const float fScale = kBodyA.m_fScale / kVMA.m_fScale;
	if (!(fScale > 0.25f && fScale < 4.0f))
		return;  // escala anômala (mod, transição): sem retarget a jogar os braços longe

	// As duas clavículas nos dois esqueletos: o bloco precisa das duas. As do corpo pelo mundo real do pai, como no
	// passo 2 e como o tronco é desenhado (os locais podem andar à frente do mundo no Collect).
	NiAVObject* pVMClav[2];
	NiAVObject* pBodyClav[2];
	NiTransform kVMClav[2], kBodyClav[2];
	for (uint32_t s = 0; s < 2; s++) {
		pVMClav[s]   = FindFirst(apVMRoot, kClavicles[s]);
		pBodyClav[s] = FindFirst(apBodyRoot, kClavicles[s]);
		if (!pVMClav[s] || !pBodyClav[s] || !World::IsGameObject(pBodyClav[s]->m_pkParent) ||
		    !WorldByLocals(apVMRoot, pVMClav[s], kVMClav[s]))
			return;
		Compose(pBodyClav[s]->m_pkParent->m_kWorld, pBodyClav[s]->m_kLocal, kBodyClav[s]);
		if (!IsFiniteTransform(kBodyClav[s]))
			return;
	}
	NiPoint3 kBodyMid, kVMMid;
	kBodyMid.x = 0.5f * (kBodyClav[0].m_Translate.x + kBodyClav[1].m_Translate.x);
	kBodyMid.y = 0.5f * (kBodyClav[0].m_Translate.y + kBodyClav[1].m_Translate.y);
	kBodyMid.z = 0.5f * (kBodyClav[0].m_Translate.z + kBodyClav[1].m_Translate.z);
	kVMMid.x = 0.5f * (kVMClav[0].m_Translate.x + kVMClav[1].m_Translate.x);
	kVMMid.y = 0.5f * (kVMClav[0].m_Translate.y + kVMClav[1].m_Translate.y);
	kVMMid.z = 0.5f * (kVMClav[0].m_Translate.z + kVMClav[1].m_Translate.z);

	for (uint32_t s = 0; s < 2; s++) {
		MulRot(kDelta, kVMClav[s].m_Rotate, g_kClavRot[s]);
		const NiPoint3& v = kVMClav[s].m_Translate;
		const float x = v.x - kVMMid.x, y = v.y - kVMMid.y, z = v.z - kVMMid.z;
		const NiMatrix3& r = kDelta;
		NiPoint3& p = g_kClavPos[s];
		p.x = kBodyMid.x + fScale * (r.m_pEntry[0][0] * x + r.m_pEntry[0][1] * y + r.m_pEntry[0][2] * z);
		p.y = kBodyMid.y + fScale * (r.m_pEntry[1][0] * x + r.m_pEntry[1][1] * y + r.m_pEntry[1][2] * z);
		p.z = kBodyMid.z + fScale * (r.m_pEntry[2][0] * x + r.m_pEntry[2][1] * y + r.m_pEntry[2][2] * z);
		if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
			return;
		g_kStats.fShoulderShift[s] = Dist(p, kBodyClav[s].m_Translate);
	}
	for (uint32_t s = 0; s < 2; s++) {
		g_kVMNames[s].clear();
		BuildNames(pVMClav[s], g_kVMNames[s], 0);
		std::sort(g_kVMNames[s].begin(), g_kVMNames[s].end(), [](const NameEntry& a, const NameEntry& b) {
			const int i = strcmp(a.pName, b.pName);
			return i ? i < 0 : a.uiOrder < b.uiOrder;
		});
		g_bRetarget[s] = true;
	}

	// IK dos braços (D67): clavícula de 3ª pessoa, braço e antebraço até a mão do bloco. Sem IK, o lado fica com o bloco.
	ArmChain kChain[2];
	for (uint32_t s = 0; s < 2; s++) {
		g_bIK[s] = PrepareIK(s, pBodyClav[s], kBodyClav[s], kChain[s]);
	}
	if (kChain[0].bChain && kChain[1].bChain) {
		g_kStats.fArmWidth[0] = Dist(kChain[0].kShoulder, kChain[1].kShoulder);
		g_kStats.fArmWidth[1] = Dist(kChain[0].kBlockUpper, kChain[1].kBlockUpper);
	}
}

// Parte de uma raiz do colapso pelo nome; 0 = desconhecida.
uint8_t RootPart(const NiAVObject* apObject) {
	const char* pName = SafeName(apObject);
	if (!strcmp(pName, "Bip01 Head"))
		return kPart_Head;
	if (!strcmp(pName, "Bip01 L Clavicle") || !strcmp(pName, "Bip01 R Clavicle"))
		return kPart_Arms;
	return 0;
}

void NoteRoot(const NiAVObject* apObject) {
	if (g_uiRoots < kMaxRoots)
		g_pRoots[g_uiRoots++] = apObject;
}

// Percurso da árvore de 3ª pessoa: acha as raízes do colapso e refaz o mundo das subárvores delas.
__declspec(noinline) void UpdateImpl(NiNode* apRoot, NiNode* apVMRoot) {
	PrepareRetarget(apRoot, apVMRoot);
	g_kStack.push_back({ apRoot, -1, 0, 0, 0 });
	while (!g_kStack.empty()) {
		const StackItem kItem = g_kStack.back();
		g_kStack.pop_back();
		NiAVObject* pObject = kItem.pObject;
		int32_t     iSelf   = -1;
		uint8_t     ucPart  = kItem.ucPart;
		uint8_t     ucSide  = kItem.ucSide;

		if (kItem.iParent >= 0) {
			// Dentro de uma subárvore restaurada: o nó Weapon sob os braços vira a parte arma.
			if (ucPart == kPart_Arms && !strcmp(SafeName(pObject), "Weapon")) {
				ucPart = kPart_Weapon;
				g_kStats.uiRoots[2]++;
				NoteRoot(pObject);
			}
			// Pose de 1ª pessoa: rotação local do nó de mesmo nome no viewmodel, translação e escala de 3ª pessoa.
			NiTransform kLocal = pObject->m_kLocal;
			if (ucSide && g_bRetarget[ucSide - 1]) {
				bool bPaired;
				kLocal = RetargetLocal(pObject, ucSide - 1, bPaired);
				if (bPaired)
					g_kStats.uiPosePaired++;
				else
					g_kStats.uiPoseUnpaired++;
			}
			Entry e;
			e.pObject = pObject;
			e.ucPart  = ucPart;
			Compose(g_kTable[kItem.iParent].kWorld, kLocal, e.kWorld);
			if (ucSide) {
				const uint32_t s = ucSide - 1u;
				// IK (D67): braço e antebraço com a rotação do IK (a posição cai no ombro e no cotovelo pela composição);
				// a mão com o mundo inteiro do bloco, e os dedos e a arma compõem a partir dela.
				if (g_bIK[s]) {
					if (pObject == g_pIKBone[s][kBone_Upper])
						e.kWorld.m_Rotate = g_kIKRot[s][0];
					else if (pObject == g_pIKBone[s][kBone_Fore])
						e.kWorld.m_Rotate = g_kIKRot[s][1];
					else if (pObject == g_pIKBone[s][kBone_Hand])
						e.kWorld = g_kIKHand[s];
				}
				if (pObject == g_pUpperArm[s] && IsFiniteTransform(e.kWorld)) {
					g_kUpperArmPos[s] = e.kWorld.m_Translate;
					g_bUpperArmPos[s] = true;
				}
			}
			if (IsFiniteTransform(e.kWorld) && g_kTable.size() < kMaxEntries) {
				iSelf = int32_t(g_kTable.size());
				g_kTable.push_back(e);
			}
		}
		else if (kItem.ucDepth > 0 && IsCollapsed(pObject)) {
			ucPart = RootPart(pObject);
			NoteRoot(pObject);
			if (!ucPart) {
				g_kStats.uiUnknownRoots++;  // não sabemos quem o escondeu: fica como está
			}
			else {
				g_kStats.uiRoots[ucPart == kPart_Head ? 0 : 1]++;
				Entry e;
				e.pObject = pObject;
				e.ucPart  = ucPart;
				Compose(pObject->m_pkParent->m_kWorld, pObject->m_kLocal, e.kWorld);
				if (ucPart == kPart_Arms) {
					// Clavícula: com IK (D67), o mundo de 3ª pessoa; sem IK, rotação e posição do bloco dos braços do
					// viewmodel (D62, D63).
					ucSide = strcmp(SafeName(pObject), kClavicles[0]) ? 2 : 1;
					if (g_bRetarget[ucSide - 1]) {
						// Uma clavícula colapsada que não é a do PrepareIK (nome repetido) fica sem IK: o lado volta ao bloco.
						if (g_bIK[ucSide - 1] && pObject != g_pIKClav[ucSide - 1])
							g_bIK[ucSide - 1] = false;
						if (g_bIK[ucSide - 1]) {
							g_kStats.uiIKSides++;
						}
						else {
							e.kWorld.m_Rotate    = g_kClavRot[ucSide - 1];
							e.kWorld.m_Translate = g_kClavPos[ucSide - 1];
							g_kStats.uiIKFallbackSides++;
						}
						g_kStats.uiPosePaired++;
					}
				}
				if (IsFiniteTransform(e.kWorld) && g_kTable.size() < kMaxEntries) {
					iSelf = int32_t(g_kTable.size());
					g_kTable.push_back(e);
				}
			}
		}

		NiNode* pNode = pObject->IsNode();
		if (!pNode || kItem.ucDepth >= kMaxDepth)
			continue;
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++) {
			NiAVObject* pChild = pNode->m_kChildren.m_pBase[i];
			if (World::IsGameObject(pChild))
				g_kStack.push_back({ pChild, iSelf, iSelf >= 0 ? ucPart : uint8_t(0), uint8_t(kItem.ucDepth + 1),
				                     iSelf >= 0 ? ucSide : uint8_t(0) });
		}
	}
	if (g_bUpperArmPos[0] && g_bUpperArmPos[1])
		g_kStats.fArmWidth[2] = Dist(g_kUpperArmPos[0], g_kUpperArmPos[1]);
}

bool RunUpdate(NiNode* apRoot, NiNode* apVMRoot) {
	__try {
		UpdateImpl(apRoot, apVMRoot);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// "[jogador]" quando o conjunto de raízes muda (no máximo kMaxRootLogs por sessão).
void LogRootsIfChanged() {
	// A pose só conta com raízes: trocar a pose sem colapso não gasta a cota de linhas.
	bool bSame = g_uiRoots == g_uiLastRoots && (!g_uiRoots || g_uiPose == g_uiLastPose);
	for (uint32_t i = 0; bSame && i < g_uiRoots; i++)
		bSame = g_pRoots[i] == g_pLastRoots[i];
	if (bSame)
		return;
	g_uiLastRoots = g_uiRoots;
	g_uiLastPose  = g_uiPose;
	std::copy(g_pRoots, g_pRoots + g_uiRoots, g_pLastRoots);
	if (g_uiRootLogs >= kMaxRootLogs)
		return;
	g_uiRootLogs++;
	int iLen = 0;
	g_szRoots[0] = 0;
	for (uint32_t i = 0; i < g_uiRoots && iLen < int(sizeof(g_szRoots)) - 64; i++) {
		const uint8_t ucPart = RootPart(g_pRoots[i]);
		const char* pKind = ucPart == kPart_Head ? "cabeça" : ucPart == kPart_Arms ? "braços"
		                  : !strcmp(SafeName(g_pRoots[i]), "Weapon") ? "arma" : "desconhecida, não restaurada";
		iLen += snprintf(g_szRoots + iLen, sizeof(g_szRoots) - iLen, "%s%s (%s)", i ? ", " : "", SafeName(g_pRoots[i]), pKind);
	}
	static const char* const kPoses[2] = { "3ª pessoa", "1ª pessoa, câmera" };
	char szShift[64] = "-";
	char szIK[192]   = "-";
	if (g_bRetarget[0] && g_bRetarget[1]) {
		const Stats& k = g_kStats;
		snprintf(szShift, sizeof(szShift), "L %.1f / R %.1f un.", k.fShoulderShift[0], k.fShoulderShift[1]);
		snprintf(szIK, sizeof(szIK), "L %s / R %s, alcance L %.0f%% / R %.0f%%, UpperArm L–R: corpo %.1f, bloco %.1f,"
		         " sombra %.1f un.", g_bIK[0] ? "sim" : "não", g_bIK[1] ? "sim" : "não", 100.0f * k.fReach[0],
		         100.0f * k.fReach[1], k.fArmWidth[0], k.fArmWidth[1], k.fArmWidth[2]);
	}
	_MESSAGE("[jogador] raízes do colapso: %s | partes ligadas %u, nós restaurados %u | pose %s: %u com par no viewmodel,"
	         " %u sem par, ombros do bloco deslocados %s | IK dos braços %s%s", g_uiRoots ? g_szRoots : "nenhuma", g_uiParts,
	         g_kStats.uiNodes, kPoses[g_uiPose], g_kStats.uiPosePaired, g_kStats.uiPoseUnpaired, szShift, szIK,
	         g_uiRootLogs == kMaxRootLogs ? " (última linha destas na sessão)" : "");
}

} // namespace

float ExpectedWorldScale(const NiAVObject* apObject) {
	const NiAVObject* pParent = apObject->m_pkParent;
	return (World::IsGameObject(pParent) ? pParent->m_kWorld.m_fScale : 1.0f) * apObject->m_kLocal.m_fScale;
}

bool IsCollapsed(const NiAVObject* apObject) {
	return apObject->m_kWorld.m_fScale < kCollapsedScale * ExpectedWorldScale(apObject);
}

void Clear() {
	g_kTable.clear();
	g_bActive = false;
	g_bRetarget[0] = g_bRetarget[1] = false;
	g_bIK[0] = g_bIK[1] = false;
	g_pUpperArm[0] = g_pUpperArm[1] = nullptr;
	g_bUpperArmPos[0] = g_bUpperArmPos[1] = false;
	g_kStats  = {};
	g_uiRoots = 0;
}

void Update(World::PlayerCharacter* apPlayer, uint32_t auiParts, uint32_t auiPose) {
	Clear();
	g_uiParts = auiParts & kPart_All;
	g_uiPose  = auiPose ? 1u : 0u;
	NiNode* pRoot = apPlayer ? apPlayer->GetNode() : nullptr;
	if (g_uiParts && pRoot && !apPlayer->ucIsActuallyThirdPerson &&
	    !(pRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED)) {
		g_kStack.clear();
		if (!RunUpdate(pRoot, apPlayer->pFirstPersonNode)) {
			static bool bLogged = false;
			if (!bLogged) {
				bLogged = true;
				_MESSAGE("[jogador] ERRO: leitura da árvore do jogador falhou ao restaurar os ossos (uma vez); sem restauração neste frame.");
			}
			Clear();
		}
		std::sort(g_kTable.begin(), g_kTable.end(),
		          [](const Entry& a, const Entry& b) { return std::less<const void*>()(a.pObject, b.pObject); });
		for (const Entry& e : g_kTable)
			g_kStats.uiNodes += (e.ucPart & g_uiParts) != 0;
		g_bActive = g_kStats.uiNodes != 0;
	}
	LogRootsIfChanged();
}

bool Active() {
	return g_bActive;
}

const NiTransform* Find(const NiAVObject* apObject) {
	if (!g_bActive)
		return nullptr;
	auto it = std::lower_bound(g_kTable.begin(), g_kTable.end(), apObject,
	                           [](const Entry& e, const NiAVObject* p) { return std::less<const void*>()(e.pObject, p); });
	if (it == g_kTable.end() || it->pObject != apObject || !(it->ucPart & g_uiParts))
		return nullptr;
	return &it->kWorld;
}

const Stats& GetStats() {
	return g_kStats;
}

// --- Pose de 1ª pessoa: dump de verificação (v0.4 passo 3a, D61) ----------------------------------------------
// SetGS iVSDumpPlayer 2: casa os ossos do braço e os nós da arma do corpo com os do viewmodel, compara a pose local
// e a de repouso (skin), simula as âncoras candidatas do retarget e arma uma sonda de atraso do viewmodel por
// kProbeFrames frames. Só leitura (D13).

namespace {

constexpr uint32_t kPoseLines   = 400;
constexpr uint32_t kProbeFrames = 120;

uint32_t g_uiPoseLines = 0;

void PoseLine(const char* apFormat, ...) {
	if (g_uiPoseLines >= kPoseLines)
		return;
	char szLine[768];
	va_list kArgs;
	va_start(kArgs, apFormat);
	vsnprintf(szLine, sizeof(szLine), apFormat, kArgs);
	va_end(kArgs);
	_MESSAGE("[pose] %s", szLine);
	if (++g_uiPoseLines == kPoseLines)
		_MESSAGE("[pose] (dump cortado em %u linhas)", kPoseLines);
}

// Rotação de repouso (SkinToBone) dos ossos das geometrias skinned de uma árvore.
struct BindEntry {
	const NiAVObject* pBone;
	NiMatrix3         kSkinToBone;
};
std::vector<BindEntry> g_kBindBody;
std::vector<BindEntry> g_kBindVM;

const NiMatrix3* FindBind(const std::vector<BindEntry>& arBind, const NiAVObject* apBone) {
	for (const BindEntry& e : arBind)
		if (e.pBone == apBone)
			return &e.kSkinToBone;
	return nullptr;
}

void CollectBind(NiAVObject* apObject, std::vector<BindEntry>& arBind, uint32_t auiDepth) {
	if (!World::IsGameObject(apObject) || auiDepth > kMaxDepth || IsBnB(apObject))
		return;
	if (NiGeometry* pGeo = apObject->IsGeometry()) {
		NiSkinInstance* pSkin = pGeo->GetSkinInstance();
		NiSkinData* pData = pSkin ? pSkin->m_spSkinData.m_pObject : nullptr;
		if (!pData || !pSkin->m_ppkBones || !pData->m_pkBoneData)
			return;
		for (uint32_t i = 0; i < pData->m_uiBones && i < 256; i++) {
			const NiAVObject* pBone = pSkin->m_ppkBones[i];
			if (!World::IsGameObject(pBone) || FindBind(arBind, pBone))
				continue;
			BindEntry e;
			e.pBone       = pBone;
			e.kSkinToBone = pData->m_pkBoneData[i].m_kSkinToBone.m_Rotate;
			arBind.push_back(e);
		}
		return;
	}
	if (NiNode* pNode = apObject->IsNode())
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++)
			CollectBind(pNode->m_kChildren.m_pBase[i], arBind, auiDepth + 1);
}

// Rotação de repouso do osso relativa ao ancestral mais próximo que também está no skin:
// R_bind(anc)ᵀ·R_bind(osso) = R_s2b(anc)·R_s2b(osso)ᵀ. Devolve o ancestral (ou nullptr).
const NiAVObject* BindLocal(const std::vector<BindEntry>& arBind, const NiAVObject* apBone, NiMatrix3& arOut) {
	const NiMatrix3* pSelf = FindBind(arBind, apBone);
	if (!pSelf)
		return nullptr;
	uint32_t i = 0;
	for (const NiAVObject* p = apBone->m_pkParent; World::IsGameObject(p) && i < kMaxDepth; p = p->m_pkParent, i++)
		if (const NiMatrix3* pAnc = FindBind(arBind, p)) {
			MulRotT(*pAnc, *pSelf, arOut);
			return p;
		}
	return nullptr;
}

// Δ do repouso entre o osso do corpo e o de mesmo nome do viewmodel, em texto ("-" sem dados nos dois skins).
void BindDelta(const NiAVObject* apBody, NiAVObject* apVMRoot, const NiAVObject* apVM, char* apOut, size_t auiSize) {
	NiMatrix3 kBody, kVM;
	const NiAVObject* pAncBody = BindLocal(g_kBindBody, apBody, kBody);
	if (!pAncBody) {
		snprintf(apOut, auiSize, "- (fora do skin do corpo)");
		return;
	}
	NiAVObject* pAncVM = FindInSubtree(apVMRoot, SafeName(pAncBody));
	const NiMatrix3* pSelfVM = FindBind(g_kBindVM, apVM);
	const NiMatrix3* pAncBindVM = pAncVM ? FindBind(g_kBindVM, pAncVM) : nullptr;
	if (!pSelfVM || !pAncBindVM) {
		snprintf(apOut, auiSize, "- (fora do skin do viewmodel)");
		return;
	}
	MulRotT(*pAncBindVM, *pSelfVM, kVM);
	const bool bParent = pAncBody == apBody->m_pkParent;
	snprintf(apOut, auiSize, "%.1f°%s%s%s", RotAngle(kBody, kVM), bParent ? "" : " (rel. a ", bParent ? "" : SafeName(pAncBody),
	         bParent ? "" : ")");
}

void FormatLocal(const NiTransform& arLocal, char* apOut, size_t auiSize) {
	float e[3];
	Euler(arLocal.m_Rotate, e);
	snprintf(apOut, auiSize, "rot (%.0f, %.0f, %.0f) t (%.2f, %.2f, %.2f) s %.2f", e[0], e[1], e[2], arLocal.m_Translate.x,
	         arLocal.m_Translate.y, arLocal.m_Translate.z, arLocal.m_fScale);
}

struct PairCount {
	uint32_t uiPairs   = 0;
	uint32_t uiMissing = 0;
	uint32_t uiDup     = 0;
	uint32_t uiBnB     = 0;
};

// Pares da subárvore do corpo (apBody) com os nós de mesmo nome na subárvore do viewmodel (apVMScope).
void DumpPairs(NiAVObject* apBody, NiAVObject* apVMScope, NiAVObject* apVMRoot, uint32_t auiDepth, PairCount& arCount) {
	if (!World::IsGameObject(apBody) || auiDepth > kMaxDepth)
		return;
	if (IsBnB(apBody)) {
		arCount.uiBnB++;
		return;
	}
	const char* pName = SafeName(apBody);
	const char* pGeo  = apBody->IsGeometry() ? " [geo]" : "";
	char szBody[160], szVM[160], szBind[96];
	FormatLocal(apBody->m_kLocal, szBody, sizeof(szBody));
	uint32_t uiCount = 0;
	NiAVObject* pVM = strcmp(pName, "-") ? FindInSubtree(apVMScope, pName, uiCount) : nullptr;
	if (!pVM) {
		arCount.uiMissing++;
		PoseLine("%*s%s%s | 3ª %s | sem par no viewmodel", int(auiDepth * 2), "", pName, pGeo, szBody);
	}
	else {
		arCount.uiPairs++;
		arCount.uiDup += uiCount > 1;
		FormatLocal(pVM->m_kLocal, szVM, sizeof(szVM));
		BindDelta(apBody, apVMRoot, pVM, szBind, sizeof(szBind));
		char szDup[32] = "";
		if (uiCount > 1)
			snprintf(szDup, sizeof(szDup), " (%u no viewmodel)", uiCount);
		PoseLine("%*s%s%s%s | 3ª %s | 1ª %s | Δrot %.1f° |Δt| %.2f | repouso %s", int(auiDepth * 2), "", pName, pGeo, szDup,
		         szBody, szVM, RotAngle(apBody->m_kLocal.m_Rotate, pVM->m_kLocal.m_Rotate),
		         Dist(apBody->m_kLocal.m_Translate, pVM->m_kLocal.m_Translate), szBind);
	}
	if (NiNode* pNode = apBody->IsNode())
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++)
			DumpPairs(pNode->m_kChildren.m_pBase[i], apVMScope, apVMRoot, auiDepth + 1, arCount);
}

// Nós da subárvore do viewmodel sem nome igual na subárvore do corpo.
void DumpVMOnly(NiAVObject* apVM, NiAVObject* apBodyScope, uint32_t auiDepth, uint32_t& aruiCount) {
	if (!World::IsGameObject(apVM) || auiDepth > kMaxDepth || IsBnB(apVM))
		return;
	const char* pName = SafeName(apVM);
	if (!strcmp(pName, "-") || !FindInSubtree(apBodyScope, pName)) {
		aruiCount++;
		char szVM[160];
		FormatLocal(apVM->m_kLocal, szVM, sizeof(szVM));
		PoseLine("%*ssó no viewmodel: %s (%s) %s", int(auiDepth * 2), "", pName, RttiName(apVM), szVM);
	}
	if (NiNode* pNode = apVM->IsNode())
		for (uint32_t i = 0; i < pNode->m_kChildren.m_usSize; i++)
			DumpVMOnly(pNode->m_kChildren.m_pBase[i], apBodyScope, auiDepth + 1, aruiCount);
}

// Caminho raiz → apEnd, de cima para baixo, com o mundo (do corpo: pelos locais, ou seja, restaurado).
void DumpChain(const char* apTag, NiAVObject* apRoot, NiAVObject* apEnd, bool abBody) {
	NiAVObject* pPath[kMaxDepth + 1];
	uint32_t uiPath = 0;
	for (NiAVObject* p = apEnd; World::IsGameObject(p) && uiPath <= kMaxDepth; p = p->m_pkParent) {
		pPath[uiPath++] = p;
		if (p == apRoot)
			break;
	}
	PoseLine("cadeia %s (%u nós):", apTag, uiPath);
	for (uint32_t i = uiPath; i-- > 0;) {
		NiAVObject* p = pPath[i];
		NiTransform kWorld = p->m_kWorld;
		const bool bValid = !abBody || WorldByLocals(apRoot, p, kWorld);
		float e[3];
		Euler(kWorld.m_Rotate, e);
		PoseLine("  %s (%s) mundo (%.1f, %.1f, %.1f) rot (%.0f, %.0f, %.0f) escala %.3f%s%s", SafeName(p), RttiName(p),
		         kWorld.m_Translate.x, kWorld.m_Translate.y, kWorld.m_Translate.z, e[0], e[1], e[2], kWorld.m_fScale,
		         abBody && IsCollapsed(p) ? " (colapsado no jogo)" : "", bValid ? "" : " (mundo pelos locais inválido)");
	}
}

// Alvos das âncoras: o que precisa acompanhar a pose de 1ª pessoa.
const char* const kTargets[] = { "Bip01 R Hand", "Bip01 L Hand", "Weapon" };

// Alvo no corpo e no viewmodel: a arma é procurada sob a clavícula direita (há outras "Weapon" nos coldres do BnB).
bool FindTarget(NiAVObject* apBodyRoot, NiAVObject* apVMRoot, const char* apName, NiAVObject*& arBody, NiAVObject*& arVM) {
	const bool bWeapon = !strcmp(apName, "Weapon");
	NiAVObject* pBodyScope = bWeapon ? FindInSubtree(apBodyRoot, "Bip01 R Clavicle") : apBodyRoot;
	NiAVObject* pVMScope   = bWeapon ? FindInSubtree(apVMRoot, "Bip01 R Clavicle") : apVMRoot;
	arBody = pBodyScope ? FindInSubtree(pBodyScope, apName) : nullptr;
	arVM   = pVMScope ? FindInSubtree(pVMScope, apName) : nullptr;
	return arBody && arVM;
}

// Uma linha por âncora e alvo: distância do alvo previsto à pose de 3ª pessoa e à âncora (alcance; no viewmodel
// o mesmo alcance é afVMReach) e Δmira = rotação prevista × a do alvo no viewmodel (o que se vê na tela).
void AnchorLine(const char* apAnchor, const char* apTarget, const NiTransform& arPred, const NiTransform& arBody3rd,
                const NiTransform& arAnchor, const NiTransform& arVMTarget, float afVMReach) {
	PoseLine("  %-28s → %-13s | à de 3ª %.1f | à âncora %.1f (no VM %.1f) | Δmira %.1f° (Δ à de 3ª %.1f°)", apAnchor,
	         apTarget, Dist(arPred.m_Translate, arBody3rd.m_Translate), Dist(arPred.m_Translate, arAnchor.m_Translate),
	         afVMReach, RotAngle(arPred.m_Rotate, arVMTarget.m_Rotate), RotAngle(arPred.m_Rotate, arBody3rd.m_Rotate));
}

// Âncora rígida: o alvo fica, relativo ao nó âncora do corpo, onde está relativo ao nó de mesmo nome no viewmodel.
void DumpRigidAnchor(NiAVObject* apBodyRoot, NiAVObject* apVMRoot, const char* apAnchor) {
	NiAVObject* pBodyA = FindInSubtree(apBodyRoot, apAnchor);
	NiAVObject* pVMA   = FindInSubtree(apVMRoot, apAnchor);
	NiTransform kBodyA;
	if (!pBodyA || !pVMA || !WorldByLocals(apBodyRoot, pBodyA, kBodyA))
		return;
	NiTransform kInvVMA, kDelta;
	Invert(pVMA->m_kWorld, kInvVMA);
	Compose(kBodyA, kInvVMA, kDelta);
	for (const char* pTarget : kTargets) {
		NiAVObject *pBodyT, *pVMT;
		NiTransform kBodyT, kPred;
		if (!FindTarget(apBodyRoot, apVMRoot, pTarget, pBodyT, pVMT) || !WorldByLocals(apBodyRoot, pBodyT, kBodyT))
			continue;
		Compose(kDelta, pVMT->m_kWorld, kPred);
		AnchorLine(apAnchor, pTarget, kPred, kBodyT, kBodyA, pVMT->m_kWorld,
		           Dist(pVMT->m_kWorld.m_Translate, pVMA->m_kWorld.m_Translate));
	}
}

// Âncora na clavícula: da clavícula até o alvo, rotação local do viewmodel e translação local de 3ª pessoa
// (o retarget do D61); abWithClavicle = a própria clavícula também usa a rotação do viewmodel.
void DumpClavicleAnchor(NiAVObject* apBodyRoot, NiAVObject* apVMRoot, bool abWithClavicle) {
	for (const char* pTarget : kTargets) {
		NiAVObject *pBodyT, *pVMT;
		if (!FindTarget(apBodyRoot, apVMRoot, pTarget, pBodyT, pVMT))
			continue;
		const char* pClavName = !strcmp(pTarget, "Bip01 L Hand") ? "Bip01 L Clavicle" : "Bip01 R Clavicle";
		NiAVObject* pVMClav = FindInSubtree(apVMRoot, pClavName);
		NiAVObject* pPath[kMaxDepth + 1];
		uint32_t uiPath = 0;
		NiAVObject* p = pBodyT;
		for (; World::IsGameObject(p) && uiPath <= kMaxDepth; p = p->m_pkParent) {
			pPath[uiPath++] = p;
			if (!strcmp(SafeName(p), pClavName))
				break;
		}
		NiTransform kWorld;
		if (!pVMClav || !World::IsGameObject(p) || strcmp(SafeName(p), pClavName) ||
		    !WorldByLocals(apBodyRoot, p->m_pkParent, kWorld))
			continue;
		NiTransform kClav;
		uint32_t uiMissing = 0;
		for (uint32_t i = uiPath; i-- > 0;) {
			NiTransform kLocal = pPath[i]->m_kLocal;
			NiAVObject* pVM = FindInSubtree(pVMClav, SafeName(pPath[i]));
			if (!pVM)
				uiMissing++;
			else if (i + 1 < uiPath || abWithClavicle)
				kLocal.m_Rotate = pVM->m_kLocal.m_Rotate;
			NiTransform kNext;
			Compose(kWorld, kLocal, kNext);
			kWorld = kNext;
			if (i + 1 == uiPath)
				kClav = kWorld;
		}
		NiTransform kBodyT;
		if (!WorldByLocals(apBodyRoot, pBodyT, kBodyT))
			continue;
		char szAnchor[48];
		snprintf(szAnchor, sizeof(szAnchor), "clavícula%s%s", abWithClavicle ? " (rot. do VM)" : " (rot. de 3ª)",
		         uiMissing ? " *" : "");
		AnchorLine(szAnchor, pTarget, kWorld, kBodyT, kClav, pVMT->m_kWorld,
		           Dist(pVMT->m_kWorld.m_Translate, pVMClav->m_kWorld.m_Translate));
	}
}

__declspec(noinline) void DumpPoseImpl(World::PlayerCharacter* apPlayer, const NiPoint3& arCamPos) {
	NiNode* pBodyRoot = apPlayer->GetNode();
	NiNode* pVMRoot   = apPlayer->pFirstPersonNode;
	if (!World::IsGameObject(pBodyRoot) || !World::IsGameObject(pVMRoot)) {
		PoseLine("dump: sem corpo (%p) ou sem viewmodel (%p).", pBodyRoot, pVMRoot);
		return;
	}
	const Stats& kStats = g_kStats;
	PoseLine("dump: isActuallyThirdPerson %u, partes ligadas %u, raízes restauradas: cabeça %u, braços %u, arma %u;"
	         " viewmodel %p \"%s\" culled %s; câmera (%.1f, %.1f, %.1f), raiz do VM (%.1f, %.1f, %.1f) a %.2f da câmera",
	         uint32_t(apPlayer->ucIsActuallyThirdPerson), g_uiParts, kStats.uiRoots[0], kStats.uiRoots[1], kStats.uiRoots[2],
	         pVMRoot, SafeName(pVMRoot), (pVMRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED) ? "sim" : "não",
	         arCamPos.x, arCamPos.y, arCamPos.z, pVMRoot->m_kWorld.m_Translate.x, pVMRoot->m_kWorld.m_Translate.y,
	         pVMRoot->m_kWorld.m_Translate.z, Dist(pVMRoot->m_kWorld.m_Translate, arCamPos));

	g_kBindBody.clear();
	g_kBindVM.clear();
	CollectBind(pBodyRoot, g_kBindBody, 0);
	CollectBind(pVMRoot, g_kBindVM, 0);
	PoseLine("ossos com repouso (skin): corpo %u, viewmodel %u", uint32_t(g_kBindBody.size()), uint32_t(g_kBindVM.size()));

	// Cadeias até a clavícula direita: as âncoras candidatas saem daqui.
	NiAVObject* pBodyClav = FindInSubtree(pBodyRoot, "Bip01 R Clavicle");
	NiAVObject* pVMClav   = FindInSubtree(pVMRoot, "Bip01 R Clavicle");
	if (apPlayer->ucIsActuallyThirdPerson || !pBodyClav || !IsCollapsed(pBodyClav))
		PoseLine("aviso: fora da 1ª pessoa com a arma empunhada (clavícula direita não colapsada): os pares valem, as"
		         " âncoras comparam com a pose de 3ª pessoa visível.");
	if (!g_bActive)
		PoseLine("aviso: tabela do mundo restaurado vazia neste frame (iVSFirstPersonBody 0 ou tipo Jogador desligado);"
		         " o dump não depende dela.");
	if (pBodyClav)
		DumpChain("do corpo (mundo restaurado)", pBodyRoot, pBodyClav, true);
	if (pVMClav)
		DumpChain("do viewmodel", pVMRoot, pVMClav, false);

	// Pares por escopo.
	const char* const kScopes[] = { "Bip01 L Clavicle", "Bip01 R Clavicle" };
	for (uint32_t s = 0; s < 3; s++) {
		const bool bWeapon = s == 2;
		const char* pScope = bWeapon ? "Weapon" : kScopes[s];
		NiAVObject *pBody = nullptr, *pVM = nullptr;
		uint32_t uiBodyCount = 0, uiVMCount = 0;
		if (bWeapon) {
			if (pBodyClav)
				pBody = FindInSubtree(pBodyClav, pScope, uiBodyCount);
			if (pVMClav)
				pVM = FindInSubtree(pVMClav, pScope, uiVMCount);
		}
		else {
			pBody = FindInSubtree(pBodyRoot, pScope, uiBodyCount);
			pVM   = FindInSubtree(pVMRoot, pScope, uiVMCount);
		}
		PoseLine("--- pares sob \"%s\": corpo %p (%u com o nome), viewmodel %p (%u com o nome) ---", pScope, pBody, uiBodyCount,
		         pVM, uiVMCount);
		if (!pBody || !pVM)
			continue;
		PairCount kCount;
		DumpPairs(pBody, pVM, pVMRoot, 1, kCount);
		uint32_t uiVMOnly = 0;
		DumpVMOnly(pVM, pBody, 1, uiVMOnly);
		PoseLine("resumo \"%s\": %u pares, %u sem par no viewmodel, %u só no viewmodel, %u com nome repetido no viewmodel,"
		         " %u subárvores BnB omitidas", pScope, kCount.uiPairs, kCount.uiMissing, uiVMOnly, kCount.uiDup, kCount.uiBnB);
	}

	// Âncoras: cada nó da cadeia do viewmodel com par no corpo, mais a cabeça; e as duas variantes de clavícula.
	PoseLine("--- âncoras: alvo previsto | distância à pose de 3ª pessoa | à âncora (no VM) | Δmira = rotação prevista ×"
	         " a do viewmodel ---");
	if (pVMClav) {
		NiAVObject* pChain[kMaxDepth + 1];
		uint32_t uiChain = 0;
		for (NiAVObject* p = pVMClav->m_pkParent; World::IsGameObject(p) && uiChain <= kMaxDepth; p = p->m_pkParent) {
			pChain[uiChain++] = p;
			if (p == pVMRoot)
				break;
		}
		bool bHead = false;
		for (uint32_t i = uiChain; i-- > 0;) {
			const char* pName = SafeName(pChain[i]);
			if (strcmp(pName, "-") && FindInSubtree(pBodyRoot, pName)) {
				DumpRigidAnchor(pBodyRoot, pVMRoot, pName);
				bHead = bHead || !strcmp(pName, "Bip01 Head");
			}
		}
		if (!bHead)
			DumpRigidAnchor(pBodyRoot, pVMRoot, "Bip01 Head");
	}
	DumpClavicleAnchor(pBodyRoot, pVMRoot, true);
	DumpClavicleAnchor(pBodyRoot, pVMRoot, false);
	PoseLine("(* = osso sem par no viewmodel no caminho, ficou com a rotação de 3ª pessoa)");
}

bool RunDumpPose(World::PlayerCharacter* apPlayer, const NiPoint3& arCamPos) {
	__try {
		DumpPoseImpl(apPlayer, arCamPos);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// --- Sonda de atraso do viewmodel ---
// Dois sinais: (1) o mundo da raiz e da mão direita do viewmodel muda entre o Collect e o apply do mesmo frame;
// (2) a câmera do frame no referencial da raiz do viewmodel: se a raiz segue a câmera do frame, Rᵀ·(câmera(N) − raiz)
// é constante; se está um frame atrás, constante é Rᵀ·(câmera(N−1) − raiz). Mede-se a dispersão de cada um ao longo
// da sonda (o jogador precisa andar, parar e mudar de direção). O sinal 1 não vê uma atualização feita depois do
// efeito do DR (no passe de 1ª pessoa); o 2 vê.
constexpr float kProbeJump = 300.0f;  // deslocamento da câmera num frame acima disto (porta, load) reinicia o par

struct Accum {
	double dSum[3], dSq[3];
	uint32_t uiCount;
	void Add(const NiPoint3& v) {
		const float f[3] = { v.x, v.y, v.z };
		for (int i = 0; i < 3; i++) {
			dSum[i] += f[i];
			dSq[i]  += double(f[i]) * f[i];
		}
		uiCount++;
	}
	// Desvio padrão (raiz da soma das variâncias dos 3 eixos).
	float Spread() const {
		if (uiCount < 2)
			return NAN;
		double d = 0.0;
		for (int i = 0; i < 3; i++) {
			const double dMean = dSum[i] / uiCount;
			d += std::max(0.0, dSq[i] / uiCount - dMean * dMean);
		}
		return float(sqrt(d));
	}
};

struct Probe {
	uint32_t    uiLeft;          // frames restantes; 0 = desligada
	bool        bPending;        // o apply deste frame ainda não comparou
	uint32_t    uiCollectFrame;  // FrameStats::CurrentFrameID do último Collect medido
	NiAVObject* pRoot;
	NiAVObject* pHand;
	NiTransform kRootAtCollect;
	NiTransform kHandAtCollect;
	bool        bHavePrev;       // kCamPrev é do frame imediatamente anterior
	NiPoint3    kCamPrev;
	NiMatrix3   kRootRotPrev;
	Accum       kNow, kPrev;     // Rᵀ·(câmera(N) − raiz) e Rᵀ·(câmera(N−1) − raiz)
	// Resultados.
	uint32_t uiFrames, uiLateFrames, uiLateChanged;
	float    fLatePos, fLateAng;
	float    fCamMoved, fRootTurned;
	float    fIncoherPos, fIncoherAng;  // mundo × pai∘local na cadeia do braço direito do viewmodel
};
Probe g_kProbe = {};

// Rᵀ·(a − b)
NiPoint3 ToLocal(const NiMatrix3& r, const NiPoint3& a, const NiPoint3& b) {
	const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
	NiPoint3 o;
	o.x = r.m_pEntry[0][0] * x + r.m_pEntry[1][0] * y + r.m_pEntry[2][0] * z;
	o.y = r.m_pEntry[0][1] * x + r.m_pEntry[1][1] * y + r.m_pEntry[2][1] * z;
	o.z = r.m_pEntry[0][2] * x + r.m_pEntry[1][2] * y + r.m_pEntry[2][2] * z;
	return o;
}

void FinishProbe() {
	const Probe& p = g_kProbe;
	const float fNow = p.kNow.Spread(), fPrev = p.kPrev.Spread();
	const char* pCam = p.kNow.uiCount < 30 || p.fCamMoved < 100.0f ? "inconclusiva (câmera quase parada ou poucos frames)"
	                 : fPrev < 0.5f * fNow                         ? "viewmodel UM FRAME ATRÁS da câmera no Collect"
	                 : fNow < 0.5f * fPrev                         ? "viewmodel na câmera do frame no Collect"
	                                                               : "indefinida (a raiz não segue a câmera?)";
	_MESSAGE("[pose] sonda do viewmodel: %u frames medidos | câmera andou %.0f un., raiz girou %.0f° | câmera no"
	         " referencial da raiz: dispersão %.2f com câmera(N), %.2f com câmera(N−1), %u pares → %s | apply do mesmo"
	         " frame: %u vistos, %u com o mundo mudado depois do Collect (máx. %.2f un., %.2f°; não vê atualização feita"
	         " depois do efeito) | coerência mundo × pai∘local no braço: até %.3f un., %.2f°",
	         p.uiFrames, p.fCamMoved, p.fRootTurned, fNow, fPrev, p.kNow.uiCount, pCam, p.uiLateFrames, p.uiLateChanged,
	         p.fLatePos, p.fLateAng, p.fIncoherPos, p.fIncoherAng);
	g_kProbe.uiLeft = 0;
}

__declspec(noinline) void ProbeCollectImpl(World::PlayerCharacter* apPlayer, const NiPoint3& arCamPos) {
	Probe& p = g_kProbe;
	const uint32_t uiFrame = FrameStats::CurrentFrameID();
	const bool bConsecutive = p.bHavePrev && uiFrame == p.uiCollectFrame + 1 && Dist(arCamPos, p.kCamPrev) < kProbeJump;
	p.bPending       = false;
	p.bHavePrev      = false;
	p.uiCollectFrame = uiFrame;
	NiNode* pRoot = apPlayer->pFirstPersonNode;
	NiAVObject* pHand = World::IsGameObject(pRoot) ? FindInSubtree(pRoot, "Bip01 R Hand") : nullptr;
	if (!pHand || !IsFiniteTransform(pRoot->m_kWorld))
		return;
	p.pRoot          = pRoot;
	p.pHand          = pHand;
	p.kRootAtCollect = pRoot->m_kWorld;
	p.kHandAtCollect = pHand->m_kWorld;
	p.bPending       = true;
	p.uiFrames++;

	const NiTransform& kRoot = pRoot->m_kWorld;
	if (bConsecutive) {
		p.kNow.Add(ToLocal(kRoot.m_Rotate, arCamPos, kRoot.m_Translate));
		p.kPrev.Add(ToLocal(kRoot.m_Rotate, p.kCamPrev, kRoot.m_Translate));
		p.fCamMoved   += Dist(arCamPos, p.kCamPrev);
		p.fRootTurned += RotAngle(p.kRootRotPrev, kRoot.m_Rotate);
	}
	p.kCamPrev     = arCamPos;
	p.kRootRotPrev = kRoot.m_Rotate;
	p.bHavePrev    = true;

	// Coerência: o mundo de cada osso da mão à clavícula já é pai∘local?
	uint32_t i = 0;
	for (NiAVObject* q = pHand; World::IsGameObject(q) && World::IsGameObject(q->m_pkParent) && i < kMaxDepth;
	     q = q->m_pkParent, i++) {
		NiTransform kExpected;
		Compose(q->m_pkParent->m_kWorld, q->m_kLocal, kExpected);
		p.fIncoherPos = std::max(p.fIncoherPos, Dist(kExpected.m_Translate, q->m_kWorld.m_Translate));
		p.fIncoherAng = std::max(p.fIncoherAng, RotAngle(kExpected.m_Rotate, q->m_kWorld.m_Rotate));
		if (!strcmp(SafeName(q), "Bip01 R Clavicle"))
			break;
	}
}

__declspec(noinline) void ProbeLateImpl() {
	Probe& p = g_kProbe;
	// Só no mesmo frame do Collect e com a mesma raiz do viewmodel: fora disso os ponteiros podem ser velhos.
	World::PlayerCharacter* pPlayer = World::PlayerCharacter::Get();
	if (FrameStats::CurrentFrameID() != p.uiCollectFrame || !pPlayer || pPlayer->pFirstPersonNode != p.pRoot)
		return;
	p.uiLateFrames++;
	const float fPos = std::max(Dist(p.pHand->m_kWorld.m_Translate, p.kHandAtCollect.m_Translate),
	                            Dist(p.pRoot->m_kWorld.m_Translate, p.kRootAtCollect.m_Translate));
	const float fAng = std::max(RotAngle(p.pHand->m_kWorld.m_Rotate, p.kHandAtCollect.m_Rotate),
	                            RotAngle(p.pRoot->m_kWorld.m_Rotate, p.kRootAtCollect.m_Rotate));
	p.fLatePos = std::max(p.fLatePos, fPos);
	p.fLateAng = std::max(p.fLateAng, fAng);
	p.uiLateChanged += fPos > 0.01f || fAng > 0.05f;
}

} // namespace

void DumpPose(World::PlayerCharacter* apPlayer, const NiPoint3& arCamPos) {
	g_uiPoseLines = 0;
	if (!apPlayer)
		return;
	if (!RunDumpPose(apPlayer, arCamPos))
		_MESSAGE("[pose] ERRO: leitura das árvores do jogador falhou no meio do dump.");
	g_kProbe        = {};
	g_kProbe.uiLeft = kProbeFrames;
	_MESSAGE("[pose] sonda do viewmodel ligada por %u frames: ande de lado e gire a câmera.", kProbeFrames);
}

void ProbeCollect(World::PlayerCharacter* apPlayer, const NiPoint3& arCamPos) {
	if (!g_kProbe.uiLeft)
		return;
	if (g_kProbe.uiLeft == 1 || !apPlayer) {
		FinishProbe();
		return;
	}
	g_kProbe.uiLeft--;
	__try {
		ProbeCollectImpl(apPlayer, arCamPos);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		_MESSAGE("[pose] ERRO: sonda do viewmodel falhou no Collect; desligada.");
		g_kProbe.uiLeft = 0;
	}
}

void ProbeLate() {
	if (!g_kProbe.uiLeft || !g_kProbe.bPending)
		return;
	g_kProbe.bPending = false;
	__try {
		ProbeLateImpl();
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		_MESSAGE("[pose] ERRO: sonda do viewmodel falhou no apply; desligada.");
		g_kProbe.uiLeft = 0;
	}
}

} // namespace PlayerBody
