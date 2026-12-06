#include "PlayerBody.hpp"

#include "Game/World.hpp"

#include "Gamebryo/NiNode.hpp"

#include <algorithm>
#include <cmath>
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
__declspec(noinline) void UpdateImpl(NiNode* apRoot) {
	g_kStack.push_back({ apRoot, -1, 0, 0 });
	while (!g_kStack.empty()) {
		const StackItem kItem = g_kStack.back();
		g_kStack.pop_back();
		NiAVObject* pObject = kItem.pObject;
		int32_t     iSelf   = -1;
		uint8_t     ucPart  = kItem.ucPart;

		if (kItem.iParent >= 0) {
			// Dentro de uma subárvore restaurada: o nó Weapon sob os braços vira a parte arma.
			if (ucPart == kPart_Arms && !strcmp(SafeName(pObject), "Weapon")) {
				ucPart = kPart_Weapon;
				g_kStats.uiRoots[2]++;
				NoteRoot(pObject);
			}
			Entry e;
			e.pObject = pObject;
			e.ucPart  = ucPart;
			Compose(g_kTable[kItem.iParent].kWorld, pObject->m_kLocal, e.kWorld);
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
				g_kStack.push_back({ pChild, iSelf, iSelf >= 0 ? ucPart : uint8_t(0), uint8_t(kItem.ucDepth + 1) });
		}
	}
}

bool RunUpdate(NiNode* apRoot) {
	__try {
		UpdateImpl(apRoot);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// "[jogador]" quando o conjunto de raízes muda (no máximo kMaxRootLogs por sessão).
void LogRootsIfChanged() {
	bool bSame = g_uiRoots == g_uiLastRoots;
	for (uint32_t i = 0; bSame && i < g_uiRoots; i++)
		bSame = g_pRoots[i] == g_pLastRoots[i];
	if (bSame)
		return;
	g_uiLastRoots = g_uiRoots;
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
	_MESSAGE("[jogador] raízes do colapso: %s | partes ligadas %u, nós restaurados %u%s", g_uiRoots ? g_szRoots : "nenhuma",
	         g_uiParts, g_kStats.uiNodes, g_uiRootLogs == kMaxRootLogs ? " (última linha destas na sessão)" : "");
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
	g_kStats  = {};
	g_uiRoots = 0;
}

void Update(World::PlayerCharacter* apPlayer, uint32_t auiParts) {
	Clear();
	g_uiParts = auiParts & kPart_All;
	NiNode* pRoot = apPlayer ? apPlayer->GetNode() : nullptr;
	if (g_uiParts && pRoot && !apPlayer->ucIsActuallyThirdPerson &&
	    !(pRoot->m_uiFlags.GetField() & NiAVObject::NiFlags::APP_CULLED)) {
		g_kStack.clear();
		if (!RunUpdate(pRoot)) {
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

} // namespace PlayerBody
