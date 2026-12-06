#include "StackGuard.hpp"

#include "Version.hpp"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace StackGuard {

namespace {

// Nada aqui usa o heap na hora do estouro: a thread congelada pode estar com o lock do heap (ou do loader) na mão.
constexpr uint32_t kMaxRegions   = 4096;   // regiões executáveis de imagem
constexpr uint32_t kHistSize     = 65536;  // tabela aberta do histograma (potência de 2)
constexpr uint32_t kFirstHits    = 64;     // endereços de código mais perto do topo (frames recentes)
constexpr uint32_t kLastHits     = 32;     // mais perto da base (loop principal)
constexpr uint32_t kTopHist      = 20;
constexpr uint32_t kMaxEbpFrames = 64;

struct Region {
	uintptr_t   uiBegin;
	uintptr_t   uiEnd;
	uintptr_t   uiModule;  // AllocationBase: base da imagem
	const char* pName;
};

struct HistEntry {
	uintptr_t uiAddr;
	uint32_t  uiCount;
};

HANDLE          g_hFired    = nullptr;
HANDLE          g_hFile     = INVALID_HANDLE_VALUE;  // aberto no Install: CreateFile com caminho relativo aloca no heap
volatile LONG   g_lFired    = 0;
uintptr_t       g_uiExeBase = 0;
char            g_cExeName[MAX_PATH] = "FalloutNV.exe";

// Capturados pelo handler, na thread que estourou.
volatile uintptr_t g_uiEip = 0, g_uiEsp = 0, g_uiEbp = 0, g_uiFault = 0;
volatile uintptr_t g_uiStackBase = 0, g_uiStackLimit = 0;
volatile DWORD     g_uiThread = 0;

Region    g_kRegions[kMaxRegions];
uint32_t  g_uiRegions = 0;
HistEntry g_kHist[kHistSize];
uintptr_t g_uiFirst[kFirstHits];
uintptr_t g_uiLast[kLastHits];
char      g_cOut[96 * 1024];
uint32_t  g_uiOutLen = 0;

void Append(const char* apFormat, ...) {
	if (g_uiOutLen >= sizeof(g_cOut) - 1)
		return;
	va_list kArgs;
	va_start(kArgs, apFormat);
	const int iLen = vsnprintf(g_cOut + g_uiOutLen, sizeof(g_cOut) - g_uiOutLen, apFormat, kArgs);
	va_end(kArgs);
	if (iLen > 0)
		g_uiOutLen = (g_uiOutLen + uint32_t(iLen) < sizeof(g_cOut)) ? g_uiOutLen + uint32_t(iLen) : sizeof(g_cOut) - 1;
}

// Nome da imagem pelo diretório de exportação (sem o lock do loader). O executável vem do Install.
const char* ImageNameImpl(uintptr_t auiBase) {
	const auto* pDos = reinterpret_cast<const IMAGE_DOS_HEADER*>(auiBase);
	if (!auiBase || pDos->e_magic != IMAGE_DOS_SIGNATURE)
		return "?";
	const auto* pNt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(auiBase + pDos->e_lfanew);
	if (pNt->Signature != IMAGE_NT_SIGNATURE)
		return "?";
	const IMAGE_DATA_DIRECTORY& kDir = pNt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
	if (!kDir.VirtualAddress || !kDir.Size)
		return "?";
	const auto* pExp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(auiBase + kDir.VirtualAddress);
	return pExp->Name ? reinterpret_cast<const char*>(auiBase + pExp->Name) : "?";
}

// As outras threads seguem rodando: uma DLL pode sair entre o VirtualQuery e a leitura do cabeçalho.
const char* ImageName(uintptr_t auiBase) {
	if (auiBase == g_uiExeBase)
		return g_cExeName;
	__try {
		return ImageNameImpl(auiBase);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return "?";
	}
}

// Mapa das páginas executáveis de imagens, uma passada pelo espaço de endereços.
void BuildRegions() {
	constexpr DWORD kExec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
	g_uiRegions = 0;
	uintptr_t uiAddr = 0x10000;
	MEMORY_BASIC_INFORMATION kInfo;
	while (g_uiRegions < kMaxRegions && VirtualQuery(reinterpret_cast<const void*>(uiAddr), &kInfo, sizeof(kInfo))) {
		const uintptr_t uiBegin = reinterpret_cast<uintptr_t>(kInfo.BaseAddress);
		const uintptr_t uiEnd   = uiBegin + kInfo.RegionSize;
		if (kInfo.State == MEM_COMMIT && kInfo.Type == MEM_IMAGE && (kInfo.Protect & kExec)) {
			const uintptr_t uiModule = reinterpret_cast<uintptr_t>(kInfo.AllocationBase);
			g_kRegions[g_uiRegions++] = { uiBegin, uiEnd, uiModule, ImageName(uiModule) };
		}
		if (uiEnd <= uiAddr)
			break;
		uiAddr = uiEnd;
	}
}

const Region* FindRegion(uintptr_t auiAddr) {
	uint32_t lo = 0, hi = g_uiRegions;  // regiões em ordem crescente
	while (lo < hi) {
		const uint32_t mid = (lo + hi) / 2;
		if (auiAddr < g_kRegions[mid].uiBegin)
			hi = mid;
		else if (auiAddr >= g_kRegions[mid].uiEnd)
			lo = mid + 1;
		else
			return &g_kRegions[mid];
	}
	return nullptr;
}

void AppendAddr(uintptr_t auiAddr) {
	if (const Region* r = FindRegion(auiAddr))
		Append("%08X %s+0x%X", uint32_t(auiAddr), r->pName, uint32_t(auiAddr - r->uiModule));
	else
		Append("%08X ?", uint32_t(auiAddr));
}

void HistAdd(uintptr_t auiAddr) {
	uint32_t h = uint32_t(auiAddr * 2654435761u) & (kHistSize - 1);
	for (uint32_t n = 0; n < kHistSize; n++, h = (h + 1) & (kHistSize - 1)) {
		if (g_kHist[h].uiAddr == auiAddr) {
			g_kHist[h].uiCount++;
			return;
		}
		if (!g_kHist[h].uiAddr) {
			g_kHist[h] = { auiAddr, 1 };
			return;
		}
	}
}

void WriteReport() {
	const uintptr_t uiEsp = g_uiEsp, uiEbp = g_uiEbp, uiBase = g_uiStackBase;
	BuildRegions();
	const uintptr_t uiSelf = reinterpret_cast<uintptr_t>(&__ImageBase);

	Append("Vegas Shadows %s: EXCEPTION_STACK_OVERFLOW (0xC00000FD) capturado.\r\n", VEGAS_SHADOWS_VERSION_STR);
	Append("Thread %u | pilha %08X-%08X (limite atual %08X), usados %u KB\r\n", uint32_t(g_uiThread),
	       uint32_t(uiEsp), uint32_t(uiBase), uint32_t(g_uiStackLimit), uint32_t((uiBase - uiEsp) / 1024));
	Append("eip ");
	AppendAddr(g_uiEip);
	Append(" | esp %08X ebp %08X | escrita em %08X\r\n", uint32_t(uiEsp), uint32_t(uiEbp), uint32_t(g_uiFault));
	Append("Regiões de código mapeadas: %u\r\n", g_uiRegions);

	// Cadeia de EBP (vale para o código com frame pointer; o FPO do jogo pode quebrá-la cedo).
	Append("\r\n[cadeia de EBP]\r\n");
	uintptr_t uiFrame = uiEbp;
	for (uint32_t i = 0; i < kMaxEbpFrames; i++) {
		if (uiFrame < uiEsp || uiFrame + 8 > uiBase || (uiFrame & 3))
			break;
		const uintptr_t uiRet  = reinterpret_cast<const uintptr_t*>(uiFrame)[1];
		const uintptr_t uiNext = reinterpret_cast<const uintptr_t*>(uiFrame)[0];
		Append("  %2u ebp %08X ret ", i, uint32_t(uiFrame));
		AppendAddr(uiRet);
		Append("\r\n");
		if (uiNext <= uiFrame)
			break;
		uiFrame = uiNext;
	}

	// Varredura bruta da pilha: todo dword que aponta para código de imagem.
	uint32_t uiHits = 0, uiSelfHits = 0;
	const uintptr_t uiScan = (uiEsp + 3) & ~uintptr_t(3);
	if (uiScan && uiBase > uiScan) {
		for (const uintptr_t* p = reinterpret_cast<const uintptr_t*>(uiScan); reinterpret_cast<uintptr_t>(p) < uiBase; p++) {
			const uintptr_t v = *p;
			const Region* r = FindRegion(v);
			if (!r)
				continue;
			if (uiHits < kFirstHits)
				g_uiFirst[uiHits] = reinterpret_cast<uintptr_t>(p);
			g_uiLast[uiHits % kLastHits] = reinterpret_cast<uintptr_t>(p);
			uiHits++;
			uiSelfHits += r->uiModule == uiSelf;
			HistAdd(v);
		}
	}
	Append("\r\n[varredura] %u endereços de código na pilha; VegasShadows.dll em %u deles\r\n", uiHits, uiSelfHits);

	Append("\r\n[histograma] os %u endereços mais frequentes (recursão = poucos endereços repetidos)\r\n", kTopHist);
	uint32_t uiPrevCount = 0xFFFFFFFFu;
	uintptr_t uiPrevAddr = 0;
	for (uint32_t k = 0; k < kTopHist; k++) {
		// Próximo maior (contagem, endereço) abaixo do anterior.
		const HistEntry* pBest = nullptr;
		for (const HistEntry& e : g_kHist) {
			if (!e.uiAddr)
				continue;
			const bool bBelowPrev = e.uiCount < uiPrevCount || (e.uiCount == uiPrevCount && e.uiAddr > uiPrevAddr);
			if (!bBelowPrev)
				continue;
			if (!pBest || e.uiCount > pBest->uiCount || (e.uiCount == pBest->uiCount && e.uiAddr < pBest->uiAddr))
				pBest = &e;
		}
		if (!pBest)
			break;
		Append("  %6u × ", pBest->uiCount);
		AppendAddr(pBest->uiAddr);
		Append("\r\n");
		uiPrevCount = pBest->uiCount;
		uiPrevAddr  = pBest->uiAddr;
	}

	const uint32_t uiFirst = uiHits < kFirstHits ? uiHits : kFirstHits;
	Append("\r\n[topo] %u primeiros endereços de código a partir do esp (frames mais recentes)\r\n", uiFirst);
	for (uint32_t i = 0; i < uiFirst; i++) {
		const uintptr_t uiSlot = g_uiFirst[i];
		Append("  [esp+%05X] ", uint32_t(uiSlot - uiEsp));
		AppendAddr(*reinterpret_cast<const uintptr_t*>(uiSlot));
		Append("\r\n");
	}

	const uint32_t uiLast = uiHits < kLastHits ? uiHits : kLastHits;
	Append("\r\n[base] %u últimos endereços de código (perto da base da pilha)\r\n", uiLast);
	for (uint32_t i = 0; i < uiLast; i++) {
		const uintptr_t uiSlot = g_uiLast[(uiHits - uiLast + i) % kLastHits];
		Append("  [base-%05X] ", uint32_t(uiBase - uiSlot));
		AppendAddr(*reinterpret_cast<const uintptr_t*>(uiSlot));
		Append("\r\n");
	}

	Append("\r\n[módulos com código]\r\n");
	uintptr_t uiLastModule = 0;
	for (uint32_t i = 0; i < g_uiRegions; i++) {
		if (g_kRegions[i].uiModule == uiLastModule)
			continue;
		uiLastModule = g_kRegions[i].uiModule;
		Append("  %08X %s\r\n", uint32_t(uiLastModule), g_kRegions[i].pName);
	}

	Append("\r\nProcesso encerrado pelo Vegas Shadows (TerminateProcess).\r\n");
	// Só WriteFile: nada de _MESSAGE (lock do FILE* do CRT) nem CreateFile (heap) com a thread congelada.
	if (g_hFile != INVALID_HANDLE_VALUE) {
		DWORD uiWritten = 0;
		WriteFile(g_hFile, g_cOut, g_uiOutLen, &uiWritten, nullptr);
		FlushFileBuffers(g_hFile);
	}
}

DWORD WINAPI WatchThread(LPVOID) {
	// Aquece o printf: a primeira chamada da thread aloca os dados por thread do CRT (heap), aqui e não no estouro.
	char cWarm[32];
	snprintf(cWarm, sizeof(cWarm), "%u %s %.1f", 1u, "x", 1.0);
	WaitForSingleObject(g_hFired, INFINITE);
	WriteReport();
	TerminateProcess(GetCurrentProcess(), 0xC00000FD);
	return 0;
}

// Roda na thread que estourou, com poucos KB de pilha: só copia registradores e acorda a vigia.
LONG CALLBACK Handler(EXCEPTION_POINTERS* apInfo) {
	const EXCEPTION_RECORD* pRecord = apInfo->ExceptionRecord;
	if (pRecord->ExceptionCode != EXCEPTION_STACK_OVERFLOW)
		return EXCEPTION_CONTINUE_SEARCH;
	if (InterlockedExchange(&g_lFired, 1) == 0) {
		const CONTEXT* pCtx = apInfo->ContextRecord;
		const NT_TIB*  pTib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
		g_uiEip        = pCtx->Eip;
		g_uiEsp        = pCtx->Esp;
		g_uiEbp        = pCtx->Ebp;
		g_uiFault      = pRecord->NumberParameters >= 2 ? pRecord->ExceptionInformation[1] : 0;
		g_uiStackBase  = reinterpret_cast<uintptr_t>(pTib->StackBase);
		g_uiStackLimit = reinterpret_cast<uintptr_t>(pTib->StackLimit);
		g_uiThread     = GetCurrentThreadId();
		SetEvent(g_hFired);
	}
	for (;;)
		Sleep(INFINITE);  // a vigia encerra o processo
}

} // namespace

void Install() {
	if (g_hFired)
		return;
	g_uiExeBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
	char cPath[MAX_PATH];
	const DWORD uiLen = GetModuleFileNameA(nullptr, cPath, MAX_PATH);
	if (uiLen && uiLen < MAX_PATH) {
		const char* pSlash = strrchr(cPath, '\\');
		strncpy_s(g_cExeName, pSlash ? pSlash + 1 : cPath, _TRUNCATE);
	}
	// Vazio a cada sessão: arquivo vazio = nenhum estouro de pilha.
	g_hFile = CreateFileA("logs\\VegasShadows_pilha.log", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
	                      CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (g_hFile == INVALID_HANDLE_VALUE) {
		_MESSAGE("Aviso: captura de estouro de pilha indisponível (CreateFile %u).", GetLastError());
		return;
	}
	g_hFired = CreateEventA(nullptr, TRUE, FALSE, nullptr);
	if (!g_hFired) {
		_MESSAGE("Aviso: captura de estouro de pilha indisponível (CreateEvent %u).", GetLastError());
		return;
	}
	HANDLE hThread = CreateThread(nullptr, 256 * 1024, WatchThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
	if (!hThread) {
		_MESSAGE("Aviso: captura de estouro de pilha indisponível (CreateThread %u).", GetLastError());
		CloseHandle(g_hFired);
		g_hFired = nullptr;
		return;
	}
	CloseHandle(hThread);
	if (!AddVectoredExceptionHandler(1, Handler)) {
		_MESSAGE("Aviso: captura de estouro de pilha indisponível (AddVectoredExceptionHandler).");
		return;  // a vigia fica esperando um evento que nunca vem: inofensivo
	}
	_MESSAGE("Captura de estouro de pilha instalada (logs\\VegasShadows_pilha.log).");
}

} // namespace StackGuard
