// JIP Name Suffix Fix: corrige um crash latente do JIP LN NVSE 57.30 (decisão D27 no
// VegasShadows-Progresso.md).
//
// AppendNameSuffix (jip_nvse.dll, RVA 0x9F80), usada pelo AttachModel com sufixo ("*xyz*caminho"),
// copia o nome do nó com duas leituras movups fixas de 16 bytes, ou seja, lê sempre 32 bytes a partir do
// nome, qualquer que seja o tamanho dele. Quando a string do nome fica a menos de 32 bytes do fim da
// última página comprometida da pool, a 2ª leitura (RVA 0x9F91) cai numa página não mapeada e o jogo
// cai no load (EXCEPTION_ACCESS_VIOLATION em AppendNameSuffix+0x11). Qualquer mudança no layout das
// alocações (outro mod, outro save) decide se o crash acontece.
//
// O patch troca a entrada da função por um jump para SafeAppendNameSuffix, que faz o mesmo mas copia
// só min(tamanho, 32) bytes. Só é aplicado se os 64 bytes da função forem exatamente os do 57.30.
// GPLv3.

#include "Utils/DebugLog.hpp"
#include "SafeWrite/SafeWrite.hpp"

#include "nvse/PluginAPI.h"

IDebugLog gLog("logs\\JIPNameSuffixFix.log");

namespace {

constexpr uint32_t kVersion = 1;
constexpr const char* kJIPModule = "jip_nvse.dll";

// RVAs no jip_nvse.dll 57.30 (base preferida 0x10000000; a base real muda a cada execução).
constexpr uintptr_t kAppendNameSuffixRVA = 0x9F80;
constexpr uintptr_t kSetNameRVA          = 0x3E50;   // alvo do call em 0x9FB7

// AppendNameSuffix do 57.30, 0x9F80–0x9FBF. O rel32 do call é relativo ao próprio módulo e não muda
// com a realocação.
constexpr uint8_t kSignature[0x40] = {
	0x8B, 0x41, 0x08,                     // mov   eax, [ecx+8]          ; nome (NiFixedString)
	0x85, 0xC0,                           // test  eax, eax
	0x74, 0x38,                           // jz    ret
	0x8B, 0x50, 0xFC,                     // mov   edx, [eax-4]          ; tamanho
	0x85, 0xD2,                           // test  edx, edx
	0x74, 0x31,                           // jz    ret
	0x0F, 0x10, 0x08,                     // movups xmm1, [eax]
	0x0F, 0x10, 0x50, 0x10,               // movups xmm2, [eax+0x10]     ; <- o crash
	0xB8, 0x20, 0x00, 0x00, 0x00,         // mov   eax, 0x20
	0x3B, 0xD0,                           // cmp   edx, eax
	0x0F, 0x47, 0xD0,                     // cmova edx, eax
	0x83, 0xEC, 0x34,                     // sub   esp, 0x34
	0x0F, 0x11, 0x0C, 0x24,               // movups [esp], xmm1
	0x0F, 0x11, 0x54, 0x24, 0x10,         // movups [esp+0x10], xmm2
	0x0F, 0x11, 0x04, 0x14,               // movups [esp+edx], xmm0      ; sufixo
	0x03, 0xD3,                           // add   edx, ebx              ; + tamanho do sufixo
	0xC6, 0x04, 0x14, 0x00,               // mov   byte [esp+edx], 0
	0x8B, 0xD4,                           // mov   edx, esp
	0xE8, 0x94, 0x9E, 0xFF, 0xFF,         // call  NiObjectNET::SetName (0x3E50)
	0x83, 0xC4, 0x34,                     // add   esp, 0x34
	0xC3,                                 // ret
};

uintptr_t g_uiSetName = 0;

// Mesmo contrato do original: ecx = NiAVObject*, xmm0 = sufixo (16 bytes), ebx = tamanho do sufixo.
// Preserva ecx (o chamador em 0x9FC0 usa ecx depois do call), ebx, esi, edi e xmm0; altera eax e edx.
// O SetName do JIP também preserva ecx. Resultado idêntico ao do original; a única diferença é que
// do nome só se leem min(tamanho, 32) bytes.
__declspec(naked) void SafeAppendNameSuffix() {
	__asm {
		mov   eax, [ecx + 8]
		test  eax, eax
		jz    done
		mov   edx, [eax - 4]
		test  edx, edx
		jz    done
		cmp   edx, 0x20
		jbe   length_ok
		mov   edx, 0x20
	length_ok:
		sub   esp, 0x34
		push  esi
		push  edi
		push  ecx
		mov   esi, eax
		lea   edi, [esp + 0xC]                 // início do buffer (acima dos 3 push)
		mov   ecx, edx
		rep   movsb
		pop   ecx
		pop   edi
		pop   esi
		movups xmmword ptr [esp + edx], xmm0   // edx <= 0x20: escreve até esp+0x30
		add   edx, ebx
		mov   byte ptr [esp + edx], 0
		mov   edx, esp
		call  dword ptr [g_uiSetName]
		add   esp, 0x34
	done:
		ret
	}
}

void ApplyPatch() {
	HMODULE hJIP = GetModuleHandleA(kJIPModule);
	if (!hJIP) {
		_MESSAGE("%s não está carregado: nada a corrigir.", kJIPModule);
		return;
	}
	const uintptr_t uiBase   = reinterpret_cast<uintptr_t>(hJIP);
	const uintptr_t uiTarget = uiBase + kAppendNameSuffixRVA;
	_MESSAGE("%s carregado em %08X; AppendNameSuffix esperada em %08X.", kJIPModule, uiBase, uiTarget);

	const uint8_t* pCode = reinterpret_cast<const uint8_t*>(uiTarget);
	for (size_t i = 0; i < sizeof(kSignature); ++i) {
		if (pCode[i] != kSignature[i]) {
			_MESSAGE("Assinatura não confere no byte +0x%02X (%02X, esperado %02X): não é o JIP 57.30 ou a "
			         "função já foi alterada. Nada feito.", static_cast<unsigned>(i), pCode[i], kSignature[i]);
			return;
		}
	}

	g_uiSetName = uiBase + kSetNameRVA;
	WriteRelJump(uiTarget, reinterpret_cast<SIZE_T>(&SafeAppendNameSuffix));
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(uiTarget), 5);
	_MESSAGE("Assinatura ok (JIP 57.30). Patch aplicado: %08X -> %p (SetName %08X).",
	         uiTarget, &SafeAppendNameSuffix, g_uiSetName);
}

void MessageHandler(NVSEMessagingInterface::Message* apMsg) {
	// PostLoad: todos os plugins já estão carregados (o JIP pode carregar depois de nós) e nenhum save
	// foi carregado ainda.
	if (apMsg->type == NVSEMessagingInterface::kMessage_PostLoad)
		ApplyPatch();
}

} // namespace

EXTERN_DLL_EXPORT bool NVSEPlugin_Query(const NVSEInterface* nvse, PluginInfo* info) {
	info->infoVersion = PluginInfo::kInfoVersion;
	info->name        = "JIP Name Suffix Fix";
	info->version     = kVersion;
	return !nvse->isEditor;
}

EXTERN_DLL_EXPORT bool NVSEPlugin_Load(NVSEInterface* nvse) {
	_MESSAGE("JIP Name Suffix Fix %u (build %s %s)", kVersion, __DATE__, __TIME__);
	auto* pMsg = static_cast<NVSEMessagingInterface*>(nvse->QueryInterface(kInterface_Messaging));
	if (!pMsg || !pMsg->RegisterListener(nvse->GetPluginHandle(), "NVSE", MessageHandler)) {
		_MESSAGE("ERRO: não foi possível registrar o listener NVSE.");
		return false;
	}
	return true;
}

BOOL WINAPI DllMain(HANDLE, DWORD, LPVOID) {
	return TRUE;
}
