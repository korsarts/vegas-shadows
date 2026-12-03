// Vegas Shadows: sombras do sol em tempo real para Fallout: New Vegas, sobre o Depth Resolve.
// Fase 0: esqueleto. Carrega, exige o Depth Resolve e o Fallout Shader Loader, recusa rodar
// junto com o Vegas Shaders / New Vegas Reloaded e registra tudo em logs\VegasShadows.log.
// GPLv3. Baseado no Depth Resolve e no Vanilla Plus AO (pr0bability).

#include "nvse/PluginAPI.h"

#include "Version.hpp"

IDebugLog gLog("logs\\VegasShadows.log");

namespace {

constexpr uint32_t kMinShaderLoaderVersion = 131;
#ifdef VS_TEST_MIN_DR   // build de teste: força o caminho de "dependência desatualizada"
constexpr uint32_t kMinDepthResolveVersion = VS_TEST_MIN_DR;
#else
constexpr uint32_t kMinDepthResolveVersion = 130;
#endif

constexpr const char* kShaderLoaderModule = "Fallout Shader Loader.dll";
constexpr const char* kDepthResolveModule = "DepthResolve.dll";
constexpr const char* kConflictingModules[] = { "VegasShaders.dll", "NewVegasReloaded.dll" };

// Exportações guardadas para a Fase 1.
using PrependPostDepthEffect_t = void(__cdecl*)(void* apEffect);
using CreateShader_t           = void*;

NVSEMessagingInterface*   pMsgInterface          = nullptr;
PluginHandle              uiPluginHandle         = kPluginHandle_Invalid;
bool                      bDisabled              = false;
PrependPostDepthEffect_t  pPrependPostDepthEffect = nullptr;
CreateShader_t            pCreateVertexShader    = nullptr;
CreateShader_t            pCreatePixelShader     = nullptr;

void ShowError(const char* apText) {
	_MESSAGE("ERRO: %s", apText);
	wchar_t wcBuffer[512];
	if (!MultiByteToWideChar(CP_UTF8, 0, apText, -1, wcBuffer, 512))
		wcBuffer[0] = L'\0';
	MessageBoxW(nullptr, wcBuffer, L"Vegas Shadows", MB_OK | MB_ICONERROR);
}

// Retorna o nome do primeiro módulo incompatível carregado, ou nullptr.
const char* FindConflict() {
	for (const char* pName : kConflictingModules) {
		if (GetModuleHandleA(pName))
			return pName;
	}
	return nullptr;
}

// Versão de outro plugin, lida chamando o NVSEPlugin_Query dele (como o VPAO faz).
// Retorna 0 se o módulo não exportar a função.
uint32_t QueryPluginVersion(HMODULE ahModule, const NVSEInterface* apNVSE) {
	auto pQuery = reinterpret_cast<_NVSEPlugin_Query>(GetProcAddress(ahModule, "NVSEPlugin_Query"));
	if (!pQuery)
		return 0;
	PluginInfo kInfo = {};
	pQuery(apNVSE, &kInfo);
	return kInfo.version;
}

bool RequireDependency(const char* apModule, const char* apDisplayName, uint32_t auiMinVersion,
                       const NVSEInterface* apNVSE, HMODULE& arModule) {
	char cBuffer[256];
	arModule = GetModuleHandleA(apModule);
	if (!arModule) {
		sprintf_s(cBuffer, "%s não foi encontrado.\nO Vegas Shadows precisa dele e foi desativado.", apDisplayName);
		ShowError(cBuffer);
		return false;
	}
	uint32_t uiVersion = QueryPluginVersion(arModule, apNVSE);
	_MESSAGE("%s encontrado, versão %u (mínimo %u)", apDisplayName, uiVersion, auiMinVersion);
	if (uiVersion < auiMinVersion) {
		sprintf_s(cBuffer, "%s está desatualizado (versão %u, mínimo %u).\nO Vegas Shadows foi desativado.",
		          apDisplayName, uiVersion, auiMinVersion);
		ShowError(cBuffer);
		return false;
	}
	return true;
}

void MessageHandler(NVSEMessagingInterface::Message* apMsg) {
	switch (apMsg->type) {
	case NVSEMessagingInterface::kMessage_PostLoad:
		// Cobre o caso de o VS/NVR ter sido carregado depois de nós.
		if (const char* pConflict = FindConflict()) {
			bDisabled = true;
			_MESSAGE("Desativado: %s detectado (PostLoad).", pConflict);
		}
		else {
			_MESSAGE("PostLoad: nenhum conflito.");
		}
		break;
	case NVSEMessagingInterface::kMessage_DeferredInit:
		if (bDisabled) {
			_MESSAGE("DeferredInit: desativado, nada a fazer.");
			break;
		}
		_MESSAGE("DeferredInit: pronto (Fase 0, nenhum efeito registrado).");
		break;
	default:
		break;
	}
}

} // namespace

EXTERN_DLL_EXPORT bool NVSEPlugin_Query(const NVSEInterface* nvse, PluginInfo* info) {
	info->infoVersion = PluginInfo::kInfoVersion;
	info->name        = "Vegas Shadows";
	info->version     = VEGAS_SHADOWS_VERSION;
	return !nvse->isEditor;
}

EXTERN_DLL_EXPORT bool NVSEPlugin_Load(NVSEInterface* nvse) {
	_MESSAGE("Vegas Shadows %s (build %s %s)", VEGAS_SHADOWS_VERSION_STR, __DATE__, __TIME__);
	_MESSAGE("Runtime 0x%08X, xNVSE 0x%08X", nvse->runtimeVersion, nvse->nvseVersion);

	if (const char* pConflict = FindConflict()) {
		_MESSAGE("Desativado: %s detectado. O Vegas Shaders / NVR já desenha sombras e usa o mesmo hook.", pConflict);
		return false;
	}

	HMODULE hShaderLoader = nullptr, hDepthResolve = nullptr;
	if (!RequireDependency(kShaderLoaderModule, "Fallout Shader Loader", kMinShaderLoaderVersion, nvse, hShaderLoader))
		return false;
	if (!RequireDependency(kDepthResolveModule, "Depth Resolve", kMinDepthResolveVersion, nvse, hDepthResolve))
		return false;

	pPrependPostDepthEffect = reinterpret_cast<PrependPostDepthEffect_t>(GetProcAddress(hDepthResolve, "PrependPostDepthEffect"));
	pCreateVertexShader     = reinterpret_cast<CreateShader_t>(GetProcAddress(hShaderLoader, "CreateVertexShader"));
	pCreatePixelShader      = reinterpret_cast<CreateShader_t>(GetProcAddress(hShaderLoader, "CreatePixelShader"));
	_MESSAGE("PrependPostDepthEffect = %p, CreateVertexShader = %p, CreatePixelShader = %p",
	         pPrependPostDepthEffect, pCreateVertexShader, pCreatePixelShader);
	if (!pPrependPostDepthEffect || !pCreateVertexShader || !pCreatePixelShader) {
		ShowError("Exportações do Depth Resolve ou do Shader Loader não encontradas.\nO Vegas Shadows foi desativado.");
		return false;
	}

	pMsgInterface  = static_cast<NVSEMessagingInterface*>(nvse->QueryInterface(kInterface_Messaging));
	uiPluginHandle = nvse->GetPluginHandle();
	if (!pMsgInterface || !pMsgInterface->RegisterListener(uiPluginHandle, "NVSE", MessageHandler)) {
		_MESSAGE("ERRO: não foi possível registrar o listener NVSE.");
		return false;
	}

	_MESSAGE("Carregado.");
	return true;
}

BOOL WINAPI DllMain(HANDLE, DWORD, LPVOID) {
	return TRUE;
}
