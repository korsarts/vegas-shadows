#pragma once
// ImageSpaceShader próprio, no modelo do ImageSpaceShaderTemplate do Vanilla Plus AO
// (VPAO main.cpp:63-118): objeto do jogo criado com NiNew + construtor 0xC04570, com cópias
// próprias das duas vtables (BSShader e ImageSpaceEffect).
//
// Diferenças em relação ao VPAO:
//  - os shaders vêm de Shaders\Loose\VegasShadows\IS<nome>.vso/.pso;
//  - opcionalmente, um wrapper no Render do lado ImageSpaceEffect liga o blend
//    multiplicativo (cena × saída do shader) enquanto o pass desenha. Assim o pass de
//    aplicação não precisa ler a textura em que escreve.

#include "Bethesda/BSRenderState.hpp"
#include "Bethesda/ImageSpaceShader.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"

namespace ShaderEx {

// Retorna true se o pass deve desenhar com blend multiplicativo neste frame.
using BlendPredicate = bool (*)();

// Carrega IS<nome>.vso/.pso pelo Shader Loader. Implementado em ApplyEffect.cpp.
void LoadShaderFiles(ImageSpaceShader* apShader, const char* apName);

// Liga o blend multiplicativo pelo cache de estado da engine, com lock para o Render do shader
// não desligar. Guarda e devolve os contadores de lock exatamente como estavam.
class ScopedMultiplyBlend {
public:
	ScopedMultiplyBlend() {
		pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
		pDevice->GetRenderState(D3DRS_ALPHABLENDENABLE, &dwOldEnable);
		pDevice->GetRenderState(D3DRS_SRCBLEND, &dwOldSrc);
		pDevice->GetRenderState(D3DRS_DESTBLEND, &dwOldDst);
		pDevice->GetRenderState(D3DRS_BLENDOP, &dwOldOp);

		eTypeEnable = BSRenderState::uiD3D2BSRS[D3DRS_ALPHABLENDENABLE];
		eTypeSrc    = BSRenderState::uiD3D2BSRS[D3DRS_SRCBLEND];
		eTypeDst    = BSRenderState::uiD3D2BSRS[D3DRS_DESTBLEND];
		eTypeOp     = BSRenderState::uiD3D2BSRS[D3DRS_BLENDOP];
		SaveLocks();

		// Primeiro sem lock (sempre aplica), depois com lock (impede o shader de trocar).
		for (BSRenderStateLock eLock : { BSRSL_NONE, BSRSL_LOCK }) {
			BSRenderState::SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD, eLock);
			BSRenderState::SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ZERO, eLock);
			BSRenderState::SetRenderState(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR, eLock);
			BSRenderState::SetAlphaBlendEnable(true, eLock);
		}
	}

	~ScopedMultiplyBlend() {
		RestoreLocks();
		BSRenderState::SetRenderState(D3DRS_BLENDOP, dwOldOp, BSRSL_NONE);
		BSRenderState::SetRenderState(D3DRS_SRCBLEND, dwOldSrc, BSRSL_NONE);
		BSRenderState::SetRenderState(D3DRS_DESTBLEND, dwOldDst, BSRSL_NONE);
		BSRenderState::SetAlphaBlendEnable(dwOldEnable != 0, BSRSL_NONE);
	}

	ScopedMultiplyBlend(const ScopedMultiplyBlend&) = delete;
	ScopedMultiplyBlend& operator=(const ScopedMultiplyBlend&) = delete;

private:
	IDirect3DDevice9*  pDevice;
	DWORD              dwOldEnable, dwOldSrc, dwOldDst, dwOldOp;
	BSRenderStateType  eTypeEnable, eTypeSrc, eTypeDst, eTypeOp;
	DWORD              dwLockEnable, dwLockSrc, dwLockDst, dwLockOp;

	// Estados que a engine não mapeia caem fora da tabela de locks: não mexer neles.
	static DWORD GetLock(BSRenderStateType aeType) {
		return aeType < BSRS_COUNT ? BSRenderState::iLocks[aeType] : 0;
	}
	static void SetLock(BSRenderStateType aeType, DWORD adwValue) {
		if (aeType < BSRS_COUNT)
			BSRenderState::iLocks[aeType] = adwValue;
	}
	void SaveLocks() {
		dwLockEnable = GetLock(eTypeEnable);
		dwLockSrc    = GetLock(eTypeSrc);
		dwLockDst    = GetLock(eTypeDst);
		dwLockOp     = GetLock(eTypeOp);
	}
	void RestoreLocks() const {
		// SRC e DESTBLEND podem cair no mesmo tipo BS; os valores salvos são então iguais
		// e a ordem não importa.
		SetLock(eTypeOp, dwLockOp);
		SetLock(eTypeDst, dwLockDst);
		SetLock(eTypeSrc, dwLockSrc);
		SetLock(eTypeEnable, dwLockEnable);
	}
};

template<const char* sName, uint32_t uiTextures>
class ImageSpaceShaderEx : public ImageSpaceShader {
private:
	static void*          BSShader_vtable[85];
	static void*          ImageSpaceEffect_vtable[8];
	static uint32_t       uiOrigRender;
	static BlendPredicate pfnBlend;

	// Lado ImageSpaceEffect do objeto: o "this" do Render é o subobjeto em +0x6C.
	class EffectSide : public ImageSpaceEffect {
	public:
		void RenderEx(NiGeometry* apScreenShape, NiDX9Renderer* apRenderer, ImageSpaceEffectParam* apParam, bool abEndFrame) {
			if (pfnBlend && pfnBlend()) {
				ScopedMultiplyBlend kBlend;
				ThisCall(uiOrigRender, this, apScreenShape, apRenderer, apParam, abEndFrame);
			}
			else {
				ThisCall(uiOrigRender, this, apScreenShape, apRenderer, apParam, abEndFrame);
			}
		}
	};

public:
	static ImageSpaceShaderEx* CreateObject(BlendPredicate apfnBlend = nullptr) {
		ImageSpaceShaderEx* pShader = NiNew<ImageSpaceShaderEx>();

		// Construtor do ImageSpaceShader do jogo; depois trocamos os ponteiros de vtable.
		ThisCall(0xC04570, pShader);

		if (!BSShader_vtable[0]) [[unlikely]] {
			for (uint32_t i = 0; i < _countof(BSShader_vtable); i++)
				BSShader_vtable[i] = ((void***)pShader)[0][i];
			ReplaceVTableEntry(BSShader_vtable, 72, &ImageSpaceShaderEx::ReloadShadersEx);
		}
		((DWORD*)pShader)[0] = (DWORD)BSShader_vtable;

		static_assert(sizeof(BSShader) == 27 * sizeof(DWORD));
		if (!ImageSpaceEffect_vtable[0]) [[unlikely]] {
			for (uint32_t i = 0; i < _countof(ImageSpaceEffect_vtable); i++)
				ImageSpaceEffect_vtable[i] = ((void***)pShader + 27)[0][i];
			if (apfnBlend) {
				uiOrigRender = (uint32_t)ImageSpaceEffect_vtable[1];
				pfnBlend     = apfnBlend;
				ReplaceVTableEntry(ImageSpaceEffect_vtable, 1, &EffectSide::RenderEx);
			}
		}
		((DWORD*)pShader + 27)[0] = (DWORD)ImageSpaceEffect_vtable;

		pShader->kTextures.SetSize(uiTextures);
		return pShader;
	}

	bool ReloadShadersEx() {
		ShaderEx::LoadShaderFiles(this, sName);
		return PresetStages();
	}
};

template<const char* sName, uint32_t uiTextures>
void* ImageSpaceShaderEx<sName, uiTextures>::BSShader_vtable[85] = {};
template<const char* sName, uint32_t uiTextures>
void* ImageSpaceShaderEx<sName, uiTextures>::ImageSpaceEffect_vtable[8] = {};
template<const char* sName, uint32_t uiTextures>
uint32_t ImageSpaceShaderEx<sName, uiTextures>::uiOrigRender = 0;
template<const char* sName, uint32_t uiTextures>
BlendPredicate ImageSpaceShaderEx<sName, uiTextures>::pfnBlend = nullptr;

} // namespace ShaderEx
