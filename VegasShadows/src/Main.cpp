// Vegas Shadows: sombras do sol em tempo real para Fallout: New Vegas, sobre o Depth Resolve.
// Carrega, exige o Depth Resolve e o Fallout Shader Loader, recusa rodar junto com o
// Vegas Shaders / New Vegas Reloaded e registra tudo em logs\VegasShadows.log.
// Fase 2: sombra do sol (cascata Near, geometria estática opaca) desenhada no hook por frame e aplicada
// pelo efeito de tela registrado no DR (máscara -> blur -> aplicar); reset do device.
// GPLv3. Baseado no Depth Resolve e no Vanilla Plus AO (pr0bability).

#include "ApplyEffect.hpp"
#include "GpuTimer.hpp"
#include "Settings.hpp"
#include "ShadowMaps.hpp"
#include "StackGuard.hpp"
#include "Version.hpp"

#include "Bethesda/BSMemory.hpp"
#include "Bethesda/BSShader.hpp"
#include "Bethesda/ImageSpaceEffect.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

#include "nvse/PluginAPI.h"

BS_ALLOCATORS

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

using PrependPostDepthEffect_t = void(__cdecl*)(ImageSpaceEffect* apEffect);

NVSEMessagingInterface*   pMsgInterface          = nullptr;
PluginHandle              uiPluginHandle         = kPluginHandle_Invalid;
bool                      bDisabled              = false;
PrependPostDepthEffect_t  pPrependPostDepthEffect = nullptr;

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

// Recursos D3DPOOL_DEFAULT precisam sair antes do reset do device e voltar depois
// (alt-tab, troca de resolução). Sem isso o Reset falha e o jogo cai.
bool DeviceResetCallback(bool abBeforeReset, void*) {
	_MESSAGE("Reset do device: %s", abBeforeReset ? "antes" : "depois");
	if (!abBeforeReset) {
		NiDX9Renderer* pRenderer = NiDX9Renderer::GetSingleton();
		if (!pRenderer || !pRenderer->GetD3DDevice()) {
			_MESSAGE("ERRO: device indisponível no callback de reset.");
			return false;
		}
	}
	ShadowMaps::OnDeviceReset(abBeforeReset);
	ApplyEffect::OnDeviceReset(abBeforeReset);
	GpuTimer::OnDeviceReset(abBeforeReset);
	return true;
}

void DeferredInit() {
	Settings::Load();

	ImageSpaceEffect* pEffect = ApplyEffect::Init();
	pPrependPostDepthEffect(pEffect);
	_MESSAGE("Efeito registrado no Depth Resolve (PrependPostDepthEffect).");

	if (!ShadowMaps::Init())
		_MESSAGE("Aviso: atlas/hook indisponível; só o efeito de tela vai rodar.");

	NiDX9Renderer::GetSingleton()->AddResetNotificationFunc(DeviceResetCallback, nullptr);
	_MESSAGE("DeferredInit: pronto.");
}

// "Shader Loader" tipo 0: o usuário pediu a recarga dos shaders com o jogo aberto. Os outros tipos chegam
// o tempo todo (quase todo frame): até a 0.0.22 um if sem chaves recarregava o atlas em cada um deles.
void ShaderLoaderHandler(NVSEMessagingInterface::Message* apMsg) {
	if (apMsg->type == 0) {
		if (!bDisabled) {
			ApplyEffect::ReloadShaders();
			ShadowMaps::ReloadShaders();
		}
		return;
	}
	// Diagnóstico: cada tipo diferente de 0, uma vez (até 8 tipos).
	static uint32_t uiSeen[8] = {};
	static uint32_t uiSeenCount = 0;
	for (uint32_t i = 0; i < uiSeenCount; i++)
		if (uiSeen[i] == apMsg->type)
			return;
	if (uiSeenCount < _countof(uiSeen)) {
		uiSeen[uiSeenCount++] = apMsg->type;
		_MESSAGE("Shader Loader: mensagem tipo %u (dado %u bytes) ignorada; só o tipo 0 recarrega.", apMsg->type,
		         apMsg->dataLen);
	}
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
		DeferredInit();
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
	BSShader::pCreateVertexShader = reinterpret_cast<pfn_CreateVertexShader*>(GetProcAddress(hShaderLoader, "CreateVertexShader"));
	BSShader::pCreatePixelShader  = reinterpret_cast<pfn_CreatePixelShader*>(GetProcAddress(hShaderLoader, "CreatePixelShader"));
	_MESSAGE("PrependPostDepthEffect = %p, CreateVertexShader = %p, CreatePixelShader = %p",
	         pPrependPostDepthEffect, BSShader::pCreateVertexShader, BSShader::pCreatePixelShader);
	if (!pPrependPostDepthEffect || !BSShader::pCreateVertexShader || !BSShader::pCreatePixelShader) {
		ShowError("Exportações do Depth Resolve ou do Shader Loader não encontradas.\nO Vegas Shadows foi desativado.");
		return false;
	}

	pMsgInterface  = static_cast<NVSEMessagingInterface*>(nvse->QueryInterface(kInterface_Messaging));
	uiPluginHandle = nvse->GetPluginHandle();
	if (!pMsgInterface || !pMsgInterface->RegisterListener(uiPluginHandle, "NVSE", MessageHandler)) {
		_MESSAGE("ERRO: não foi possível registrar o listener NVSE.");
		return false;
	}
	if (!pMsgInterface->RegisterListener(uiPluginHandle, "Shader Loader", ShaderLoaderHandler))
		_MESSAGE("Aviso: listener do Shader Loader não registrado (sem recarga a quente).");

	StackGuard::Install();
	_MESSAGE("Carregado.");
	return true;
}

BOOL WINAPI DllMain(HANDLE, DWORD, LPVOID) {
	return TRUE;
}
