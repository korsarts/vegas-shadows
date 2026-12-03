#include "ApplyEffect.hpp"

#include "FrameStats.hpp"
#include "ImageSpaceShaderEx.hpp"
#include "Settings.hpp"

#include "Bethesda/BSMemory.hpp"
#include "Bethesda/BSRenderedTexture.hpp"
#include "Bethesda/BSShader.hpp"
#include "Bethesda/BSShaderManager.hpp"
#include "Bethesda/ImageSpaceEffect.hpp"
#include "Bethesda/ImageSpaceManager.hpp"
#include "Bethesda/ImageSpaceShaderParam.hpp"
#include "Bethesda/ImageSpaceTexture.hpp"
#include "Gamebryo/NiCamera.hpp"
#include "Gamebryo/NiDX9Renderer.hpp"
#include "Misc/BSD3DTexture.hpp"

#include <cmath>
#include <new>

// Nomes dos shaders: Shaders\Loose\VegasShadows\IS<nome>.vso/.pso.
extern const char sVSMask[]  = "VSMask";
extern const char sVSApply[] = "VSApply";

void ShaderEx::LoadShaderFiles(ImageSpaceShader* apShader, const char* apName) {
	char cName[128];
	sprintf_s(cName, "VegasShadows\\IS%s.vso", apName);
	apShader->spVertexShader = BSShader::pCreateVertexShader(cName);
	if (!apShader->spVertexShader)
		_MESSAGE("ERRO: shader não carregado: %s", cName);

	sprintf_s(cName, "VegasShadows\\IS%s.pso", apName);
	apShader->spPixelShader = BSShader::pCreatePixelShader(cName);
	if (!apShader->spPixelShader)
		_MESSAGE("ERRO: shader não carregado: %s", cName);
}

namespace ApplyEffect {

namespace {

// Índices em kTextures. 0 e 1 são do jogo: destino e origem (o DR passa o mesmo RT nos dois).
enum : uint32_t {
	kTex_Dest      = 0,
	kTex_Source    = 1,
	kTex_Depth     = 2,  // INTZ do Depth Resolve
	kTex_Mask      = 3,
	kTex_SceneCopy = 4,  // plano B; no modo blend aponta para a máscara (entrada nunca nula)
	kTex_Count
};

enum : uint32_t {
	kPass_Mask  = 0,
	kPass_Apply = 1,
	kPass_Count
};

constexpr float kGridUnits = 70.0f;  // 1 m em unidades do jogo (dM2NI)

using ShaderMask  = ShaderEx::ImageSpaceShaderEx<sVSMask, 1>;
using ShaderApply = ShaderEx::ImageSpaceShaderEx<sVSApply, 3>;

uint32_t             uiWidth  = 0;
uint32_t             uiHeight = 0;
BSRenderedTexturePtr spMaskRT = nullptr;
NiTexturePtr         spSceneCopy = nullptr;  // BSD3DTexture sobre textura D3DPOOL_DEFAULT
D3DFORMAT            eSceneCopyFormat = D3DFMT_UNKNOWN;
bool                 bSceneCopyFailed = false;

ShaderMask*  pShaderMask  = nullptr;
ShaderApply* pShaderApply = nullptr;

// Plano B só vale com a cópia pronta; sem ela, cai no blend (nunca sobrescreve a cena).
bool UseSceneCopy() {
	return Settings::ApplyMode() == Settings::kApply_Copy && spSceneCopy;
}

bool UseMultiplyBlend() {
	if (UseSceneCopy())
		return false;
	uint32_t uiMode = Settings::DebugMode();
	return uiMode == Settings::kDebug_Off || uiMode == Settings::kDebug_BlendTest;
}

IDirect3DTexture9* GetD3DTexture2D(NiTexture* apTexture) {
	if (!apTexture || !apTexture->GetDX9RendererData())
		return nullptr;
	IDirect3DBaseTexture9* pBase = apTexture->GetDX9RendererData()->GetD3DTexture();
	if (!pBase || pBase->GetType() != D3DRTYPE_TEXTURE)
		return nullptr;
	return static_cast<IDirect3DTexture9*>(pBase);
}

class ImageSpaceEffectShadow : public ImageSpaceEffect {
private:
	static void* vtable[8];

public:
	ImageSpaceTexture kBuffers[3];  // depth, máscara, cópia da cena
	D3DXMATRIX        kView;        // última view/projeção perspectiva capturada (câmera do mundo)
	D3DXMATRIX        kProj;
	D3DXMATRIX        kInvViewProj; // viewproj relativa à câmera, invertida
	float             fViewCamPos[3];
	float             fGridOffset[3];

	static ImageSpaceEffectShadow* CreateObject() {
		ImageSpaceEffectShadow* pEffect = NiNew<ImageSpaceEffectShadow>();

		// Construtor do ImageSpaceEffect do jogo. O NiNew só aloca: os membros próprios são
		// construídos à parte, depois.
		ThisCall(0xBA4080, pEffect);
		for (ImageSpaceTexture& rBuffer : pEffect->kBuffers)
			new (&rBuffer) ImageSpaceTexture();
		D3DXMatrixIdentity(&pEffect->kView);
		D3DXMatrixIdentity(&pEffect->kProj);
		D3DXMatrixIdentity(&pEffect->kInvViewProj);
		for (uint32_t i = 0; i < 3; i++)
			pEffect->fViewCamPos[i] = pEffect->fGridOffset[i] = 0.0f;

		if (!vtable[0]) [[unlikely]] {
			for (uint32_t i = 0; i < _countof(vtable); i++)
				vtable[i] = ((void***)pEffect)[0][i];
			ReplaceVTableEntry(vtable, 1, &ImageSpaceEffectShadow::RenderEx);
			ReplaceVTableEntry(vtable, 2, &ImageSpaceEffectShadow::SetupEx);
			ReplaceVTableEntry(vtable, 4, &ImageSpaceEffectShadow::BorrowTexturesEx);
			ReplaceVTableEntry(vtable, 5, &ImageSpaceEffectShadow::ReturnTexturesEx);
			ReplaceVTableEntry(vtable, 6, &ImageSpaceEffectShadow::IsActiveEx);
			ReplaceVTableEntry(vtable, 7, &ImageSpaceEffectShadow::UpdateParamsEx);
		}
		((DWORD*)pEffect)[0] = (DWORD)vtable;

		pEffect->kTextures.SetSize(kTex_Count);
		return pEffect;
	}

	void RenderEx(NiGeometry* apScreenShape, NiDX9Renderer* apRenderer, ImageSpaceEffectParam* apParam, bool abEndFrame) {
		// Se o RenderEffect já trocou para a câmera de tela (ortográfica), vale a captura feita
		// no IsActive, que o DR chama antes, ainda com a câmera do mundo.
		bool bPerspective = CaptureMatrices();
		NiPoint3 kCamPos;
		kCamPos.x = fViewCamPos[0]; kCamPos.y = fViewCamPos[1]; kCamPos.z = fViewCamPos[2];
		FrameStats::OnEffectRender(kProj, kView, kCamPos, BSShaderManager::pCamera, bPerspective);

		if (Settings::ApplyMode() == Settings::kApply_Copy)
			CopyScene();

		// Constantes regravadas aqui, com as matrizes deste frame, seja qual for a ordem em que
		// o jogo chama UpdateParams e Render.
		UpdateParamsEx(apParam);

		// ImageSpaceEffect::Render original: desenha os passes em ordem.
		ThisCall(0xBA3F20, this, apScreenShape, apRenderer, apParam, abEndFrame);
	}

	void SetupEx(ImageSpaceManager* apISManager, ImageSpaceEffectParam* apParam) {
		SetEffectCount(kPass_Count);

		ImageSpaceShaderParam* pMaskParam = ImageSpaceShaderParam::CreateObject();
		pMaskParam->ResizeConstantGroup(0, 3);
		SetEffect(kPass_Mask, pShaderMask, pMaskParam, kTex_Mask);
		SetEffectInputs(kPass_Mask, kTex_Depth, NiTexturingProperty::FILTER_NEAREST);

		ImageSpaceShaderParam* pApplyParam = ImageSpaceShaderParam::CreateObject();
		pApplyParam->ResizeConstantGroup(0, 7);
		SetEffect(kPass_Apply, pShaderApply, pApplyParam, kTex_Dest);
		SetEffectInputs(kPass_Apply, kTex_Mask, kTex_Depth, kTex_SceneCopy,
		                NiTexturingProperty::FILTER_NEAREST, NiTexturingProperty::FILTER_NEAREST,
		                NiTexturingProperty::FILTER_NEAREST);
	}

	void BorrowTexturesEx(ImageSpaceEffectParam* apParam) {
		kBuffers[0].SetTexture(ImageSpaceManager::GetDepthTexture());
		kBuffers[1].SetTexture(spMaskRT.m_pObject);
		if (UseSceneCopy())
			kBuffers[2].SetTexture(spSceneCopy.m_pObject);
		else
			kBuffers[2].SetTexture(spMaskRT.m_pObject);

		kTextures.SetAt(kTex_Depth, &kBuffers[0]);
		kTextures.SetAt(kTex_Mask, &kBuffers[1]);
		kTextures.SetAt(kTex_SceneCopy, &kBuffers[2]);
	}

	void ReturnTexturesEx() {
		for (uint32_t i = kTex_Depth; i < kTex_Count; i++) {
			if (kTextures.GetAt(i))
				kTextures.GetAt(i)->ClearTexture();
			kTextures.SetAt(i, nullptr);
		}
	}

	// O DR só chama o efeito quando o mundo está sendo renderizado (accumulator principal).
	// Interiores ficam de fora na v0.1.
	bool IsActiveEx() {
		bool bActive = Settings::bEnabled.Bool() && !BSShaderManager::bIsInInterior;
		FrameStats::OnEffectIsActive(bActive);
		if (bActive)
			CaptureMatrices();
		return bActive;
	}

	bool UpdateParamsEx(ImageSpaceEffectParam* apParam) {
		NiCamera* pCamera = BSShaderManager::pCamera;
		float fNear = pCamera ? pCamera->m_kViewFrustum.m_fNear : 5.0f;
		float fFar  = pCamera ? pCamera->m_kViewFrustum.m_fFar : 300000.0f;
		float fMode = static_cast<float>(Settings::DebugMode());
		float fCopy = UseSceneCopy() ? 1.0f : 0.0f;

		auto* pMaskParam = static_cast<ImageSpaceShaderParam*>(kEffectParams.GetAt(kPass_Mask));
		pMaskParam->SetPixelConstants(0, fNear, fFar, fFar - fNear, fNear * fFar);
		pMaskParam->SetPixelConstants(1, fMode, 0.0f, 0.0f, 0.0f);
		pMaskParam->SetPixelConstants(2, float(uiWidth), float(uiHeight), 1.0f / uiWidth, 1.0f / uiHeight);

		auto* pApplyParam = static_cast<ImageSpaceShaderParam*>(kEffectParams.GetAt(kPass_Apply));
		pApplyParam->SetPixelConstants(0, fNear, fFar, fFar - fNear, fNear * fFar);
		pApplyParam->SetPixelConstants(1, fMode, fCopy, 0.0f, 0.0f);
		pApplyParam->SetPixelConstants(2, fGridOffset[0], fGridOffset[1], fGridOffset[2], 1.0f / kGridUnits);
		pApplyParam->SetPixelMatrix(3, kInvViewProj);  // c3-c6
		return true;
	}

	// Matrizes da câmera do mundo (como o VPAO faz com a projeção). Só aceita projeção
	// perspectiva: a câmera de tela do image space é ortográfica (_44 = 1).
	// Medido na Fase 1: a view D3D do jogo já é relativa à câmera (translação 0), então a
	// posição da câmera no mundo vem do NiCamera. A translação da view é zerada mesmo assim,
	// por garantia.
	bool CaptureMatrices() {
		NiDX9Renderer* pRenderer = NiDX9Renderer::GetSingleton();
		const D3DXMATRIX& kCurProj = pRenderer->m_kD3DProj;
		if (kCurProj._44 != 0.0f || kCurProj._34 == 0.0f)
			return false;
		kView = pRenderer->m_kD3DView;
		kProj = kCurProj;

		NiCamera* pCamera = BSShaderManager::pCamera;
		if (pCamera) {
			const NiPoint3& kPos = pCamera->m_kWorld.m_Translate;
			fViewCamPos[0] = kPos.x;
			fViewCamPos[1] = kPos.y;
			fViewCamPos[2] = kPos.z;
		}

		D3DXMATRIX kViewRel = kView;
		kViewRel._41 = kViewRel._42 = kViewRel._43 = 0.0f;
		D3DXMATRIX kViewProjRel = kViewRel * kProj;
		D3DXMatrixInverse(&kInvViewProj, nullptr, &kViewProjRel);

		// Fração da posição da câmera em unidades da grade, em double (coordenadas grandes).
		for (uint32_t i = 0; i < 3; i++) {
			double dCells = double(fViewCamPos[i]) / kGridUnits;
			fGridOffset[i] = static_cast<float>(dCells - floor(dCells));
		}
		return true;
	}

	// Plano B: copia a cena para uma textura própria; o pass de aplicação lê a cópia.
	void CopyScene() {
		static bool bLoggedFailure = false;
		ImageSpaceTexture* pSourceTex = kTextures.GetAt(kTex_Source);
		NiTexture* pSource = pSourceTex ? pSourceTex->GetTexture() : nullptr;
		const char* pOrigin = "kTextures[1]";
		if (!pSource) {
			BSRenderedTexture* pCurrent = BSShaderManager::GetCurrentRenderTarget();
			pSource = pCurrent ? pCurrent->GetTexture(0) : nullptr;
			pOrigin = "GetCurrentRenderTarget";
		}
		IDirect3DTexture9* pSrcTex = GetD3DTexture2D(pSource);
		if (!pSrcTex) {
			if (!bLoggedFailure) {
				bLoggedFailure = true;
				IDirect3DBaseTexture9* pBase = pSource && pSource->GetDX9RendererData()
				                             ? pSource->GetDX9RendererData()->GetD3DTexture() : nullptr;
				_MESSAGE("Plano B: origem da cópia indisponível (kTextures[1] %p, rendered %u, NiTexture %p via %s,"
				         " D3D %p tipo %d, RT atual %p). Usando o blend.",
				         pSourceTex, pSourceTex ? pSourceTex->bIsRenderedTexture : 0, pSource, pOrigin,
				         pBase, pBase ? int(pBase->GetType()) : -1, BSShaderManager::GetCurrentRenderTarget());
			}
			return;
		}

		D3DSURFACE_DESC kDesc;
		pSrcTex->GetLevelDesc(0, &kDesc);
		if (!EnsureSceneCopy(kDesc))
			return;

		IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
		IDirect3DSurface9* pSrcSurf = nullptr;
		IDirect3DSurface9* pDstSurf = nullptr;
		pSrcTex->GetSurfaceLevel(0, &pSrcSurf);
		GetD3DTexture2D(spSceneCopy)->GetSurfaceLevel(0, &pDstSurf);
		if (pSrcSurf && pDstSurf)
			pDevice->StretchRect(pSrcSurf, nullptr, pDstSurf, nullptr, D3DTEXF_POINT);
		if (pSrcSurf) pSrcSurf->Release();
		if (pDstSurf) pDstSurf->Release();
	}

	static bool EnsureSceneCopy(const D3DSURFACE_DESC& arDesc) {
		if (spSceneCopy && eSceneCopyFormat == arDesc.Format) {
			D3DSURFACE_DESC kOwn;
			GetD3DTexture2D(spSceneCopy)->GetLevelDesc(0, &kOwn);
			if (kOwn.Width == arDesc.Width && kOwn.Height == arDesc.Height)
				return true;
		}
		spSceneCopy = nullptr;
		if (bSceneCopyFailed)
			return false;

		IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
		IDirect3DTexture9* pTexture = nullptr;
		HRESULT hr = pDevice->CreateTexture(arDesc.Width, arDesc.Height, 1, D3DUSAGE_RENDERTARGET, arDesc.Format,
		                                    D3DPOOL_DEFAULT, &pTexture, nullptr);
		if (FAILED(hr) || !pTexture) {
			_MESSAGE("ERRO: não foi possível criar a cópia da cena (%ux%u, formato %u, hr 0x%08X). Plano B desativado.",
			         arDesc.Width, arDesc.Height, arDesc.Format, hr);
			bSceneCopyFailed = true;
			return false;
		}
		spSceneCopy      = BSD3DTexture::CreateObject(pTexture);
		eSceneCopyFormat = arDesc.Format;
		_MESSAGE("Cópia da cena criada (%ux%u, formato %u)", arDesc.Width, arDesc.Height, arDesc.Format);
		return true;
	}
};

void* ImageSpaceEffectShadow::vtable[8] = {};

ImageSpaceEffectShadow* pEffect = nullptr;

void CreateMaskTexture() {
	NiTexture::FormatPrefs kPrefs(NiTexture::FormatPrefs::DOUBLE_COLOR_32, NiTexture::FormatPrefs::ALPHA_DEFAULT,
	                              NiTexture::FormatPrefs::NO);

	bool      bPrevUseCustomFormat = BSRenderedTexture::bUseCustomFormat;
	bool      bPrevIsRT            = BSRenderedTexture::bIsRenderTarget;
	D3DFORMAT ePrevFormat          = BSRenderedTexture::eFormat;

	BSRenderedTexture::bUseCustomFormat = true;
	BSRenderedTexture::bIsRenderTarget  = true;
	BSRenderedTexture::eFormat          = D3DFMT_G16R16F;
	spMaskRT = BSRenderedTexture::CreateTexture("VegasShadowsMask", uiWidth, uiHeight, kPrefs,
	                                            Ni2DBuffer::MULTISAMPLE_NONE, false, nullptr, 0, 0);

	BSRenderedTexture::bUseCustomFormat = bPrevUseCustomFormat;
	BSRenderedTexture::bIsRenderTarget  = bPrevIsRT;
	BSRenderedTexture::eFormat          = ePrevFormat;

	_MESSAGE("Máscara criada: %ux%u G16R16F (%p)", uiWidth, uiHeight, spMaskRT.m_pObject);
}

} // namespace

void GetScreenSize(uint32_t& aruiWidth, uint32_t& aruiHeight) {
	if (BSShaderManager::bLetterBox) {
		aruiWidth  = BSShaderManager::iLetterboxWidth;
		aruiHeight = BSShaderManager::iLetterboxHeight;
	}
	else {
		NiDX9Renderer* pRenderer = NiDX9Renderer::GetSingleton();
		aruiWidth  = pRenderer->GetScreenWidth();
		aruiHeight = pRenderer->GetScreenHeight();
	}
}

ImageSpaceEffect* Init() {
	GetScreenSize(uiWidth, uiHeight);
	CreateMaskTexture();

	pShaderMask  = ShaderMask::CreateObject();
	pShaderApply = ShaderApply::CreateObject(&UseMultiplyBlend);
	pEffect      = ImageSpaceEffectShadow::CreateObject();

	pShaderMask->ReloadShaders();
	pShaderApply->ReloadShaders();
	pEffect->Setup(ImageSpaceManager::GetSingleton(), nullptr);

	_MESSAGE("Efeito criado (%p): shaders mask %p, apply %p", pEffect, pShaderMask, pShaderApply);
	return pEffect;
}

void ReloadShaders() {
	if (!pShaderMask)
		return;
	pShaderMask->ReloadShaders();
	pShaderApply->ReloadShaders();
	_MESSAGE("Shaders recarregados.");
}

void OnDeviceReset(bool abBeforeReset) {
	if (abBeforeReset) {
		spSceneCopy      = nullptr;  // recriada sob demanda no próximo frame
		bSceneCopyFailed = false;
	}
	else {
		uint32_t uiNewWidth, uiNewHeight;
		GetScreenSize(uiNewWidth, uiNewHeight);
		if (uiNewWidth != uiWidth || uiNewHeight != uiHeight) {
			_MESSAGE("Resolução mudou de %ux%u para %ux%u: recriando a máscara.", uiWidth, uiHeight, uiNewWidth, uiNewHeight);
			uiWidth  = uiNewWidth;
			uiHeight = uiNewHeight;
			CreateMaskTexture();
		}
	}
}

} // namespace ApplyEffect
