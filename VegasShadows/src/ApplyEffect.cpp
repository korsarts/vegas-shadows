#include "ApplyEffect.hpp"

#include "FrameStats.hpp"
#include "FullscreenPass.hpp"
#include "ImageSpaceShaderEx.hpp"
#include "Settings.hpp"
#include "ShadowFrame.hpp"
#include "ShadowMaps.hpp"
#include "Game/World.hpp"

#include "Bethesda/BSFogProperty.hpp"
#include "Bethesda/BSMemory.hpp"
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

// Nome do shader de aplicação: Shaders\Loose\VegasShadows\ISVSApply.vso/.pso.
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

// Índices em kTextures, dentro do envelope comprovado pelo VPAO (4 texturas, 2 entradas por pass).
// 0 e 1 são do jogo: destino e origem (o DR passa o mesmo RT nos dois).
enum : uint32_t {
	kTex_Dest  = 0,
	kTex_Source = 1,
	kTex_Depth = 2,  // INTZ do Depth Resolve
	kTex_Blur  = 3,  // máscara com blur (pass manual)
	kTex_Count
};

constexpr float kGridUnits = 70.0f;  // 1 m em unidades do jogo (dM2NI)

// Registradores das constantes de cada pass (iguais aos shaders; conferidos com fxc /dumpbin).
constexpr uint32_t kMaskConsts  = 31;
constexpr uint32_t kBlurConsts  = 2;
constexpr uint32_t kApplyConsts = 10;

using ShaderApply = ShaderEx::ImageSpaceShaderEx<sVSApply, 2>;

uint32_t uiWidth  = 0;
uint32_t uiHeight = 0;

// Máscara e blur: texturas próprias em D3DPOOL_DEFAULT (liberadas/recriadas no reset).
IDirect3DTexture9* pMaskTex  = nullptr;
IDirect3DSurface9* pMaskSurf = nullptr;
IDirect3DTexture9* pBlurHTex  = nullptr;  // pass H do blur
IDirect3DSurface9* pBlurHSurf = nullptr;
IDirect3DTexture9* pBlurTex  = nullptr;  // pass V (final); referência própria (o wrapper tem outra)
IDirect3DSurface9* pBlurSurf = nullptr;
NiTexturePtr       spBlurTexture = nullptr;

FullscreenPass::Shader kMaskShader = { "VSMask" };
FullscreenPass::Shader kBlurShader = { "VSBlur" };
ShaderApply*           pShaderApply = nullptr;

bool UseMultiplyBlend() {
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

void ReleaseMaskTextures() {
	if (pMaskSurf) { pMaskSurf->Release(); pMaskSurf = nullptr; }
	if (pMaskTex)  { pMaskTex->Release();  pMaskTex  = nullptr; }
	if (pBlurHSurf) { pBlurHSurf->Release(); pBlurHSurf = nullptr; }
	if (pBlurHTex)  { pBlurHTex->Release();  pBlurHTex  = nullptr; }
	if (pBlurSurf) { pBlurSurf->Release(); pBlurSurf = nullptr; }
	if (pBlurTex)  { pBlurTex->Release();  pBlurTex  = nullptr; }
	spBlurTexture = nullptr;
}

bool CreateRT(IDirect3DTexture9*& arTex, IDirect3DSurface9*& arSurf) {
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
	HRESULT hr = pDevice->CreateTexture(uiWidth, uiHeight, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G16R16F,
	                                    D3DPOOL_DEFAULT, &arTex, nullptr);
	if (SUCCEEDED(hr))
		hr = arTex->GetSurfaceLevel(0, &arSurf);
	if (FAILED(hr))
		_MESSAGE("ERRO: não foi possível criar um RT %ux%u G16R16F (hr 0x%08X).", uiWidth, uiHeight, hr);
	return SUCCEEDED(hr);
}

void CreateMaskTextures() {
	ReleaseMaskTextures();
	if (!CreateRT(pMaskTex, pMaskSurf) || !CreateRT(pBlurHTex, pBlurHSurf) || !CreateRT(pBlurTex, pBlurSurf)) {
		ReleaseMaskTextures();
		return;
	}
	pBlurTex->AddRef();  // a referência criada vai para o wrapper
	spBlurTexture = BSD3DTexture::CreateObject(pBlurTex);
	_MESSAGE("Máscara e blur criados: %ux%u G16R16F (%p, H %p, V %p; NiTexture do blur %p)", uiWidth, uiHeight,
	         pMaskTex, pBlurHTex, pBlurTex, spBlurTexture.m_pObject);
}

// Constantes dos três passes, calculadas uma vez por frame.
struct PassConstants {
	float fMask[kMaskConsts * 4];
	float fBlurH[kBlurConsts * 4];
	float fBlurV[kBlurConsts * 4];
	float fApply[kApplyConsts * 4];
};

void SetReg(float* apDst, uint32_t auiReg, float x, float y, float z, float w) {
	apDst[auiReg * 4 + 0] = x;
	apDst[auiReg * 4 + 1] = y;
	apDst[auiReg * 4 + 2] = z;
	apDst[auiReg * 4 + 3] = w;
}

void SetMatrix(float* apDst, uint32_t auiReg, const D3DXMATRIX& arMatrix) {
	memcpy(&apDst[auiReg * 4], &arMatrix, sizeof(D3DMATRIX));  // row_major nos shaders
}

class ImageSpaceEffectShadow : public ImageSpaceEffect {
private:
	static void* vtable[8];

public:
	ImageSpaceTexture kBuffers[kTex_Count - kTex_Depth];  // depth, blur
	D3DXMATRIX        kView;        // última view/projeção perspectiva capturada (câmera do mundo)
	D3DXMATRIX        kProj;
	D3DXMATRIX        kInvViewProj; // viewproj relativa à câmera, invertida
	float             fViewCamPos[3];
	float             fGridOffset[3];
	PassConstants     kConsts;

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
		memset(&pEffect->kConsts, 0, sizeof(PassConstants));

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

		// Constantes regravadas aqui, com as matrizes deste frame, seja qual for a ordem em que
		// o jogo chama UpdateParams e Render.
		UpdateParamsEx(apParam);

		// Máscara e blur pelo device; a engine só desenha o pass de aplicação.
		RenderManualPasses();

		// ImageSpaceEffect::Render original: desenha o pass de aplicação.
		ThisCall(0xBA3F20, this, apScreenShape, apRenderer, apParam, abEndFrame);
	}

	void RenderManualPasses() {
		if (!pMaskSurf || !pBlurHSurf || !pBlurSurf)
			return;
		IDirect3DTexture9* pDepth = GetD3DTexture2D(ImageSpaceManager::GetDepthTexture());
		IDirect3DTexture9* pAtlas = ShadowMaps::GetAtlasD3D();
		if (!pDepth)
			return;
		IDirect3DTexture9* pAtlasOrDepth = pAtlas ? pAtlas : pDepth;  // sem atlas, AtlasData.w = 0

		FullscreenPass::Draw(kMaskShader, pMaskSurf, uiWidth, uiHeight, pDepth, pAtlasOrDepth, kConsts.fMask,
		                     kMaskConsts);
		FullscreenPass::Draw(kBlurShader, pBlurHSurf, uiWidth, uiHeight, pMaskTex, pAtlasOrDepth, kConsts.fBlurH,
		                     kBlurConsts);
		FullscreenPass::Draw(kBlurShader, pBlurSurf, uiWidth, uiHeight, pBlurHTex, pAtlasOrDepth, kConsts.fBlurV,
		                     kBlurConsts);

		if (Settings::DumpStage() == 2) {
			FullscreenPass::DumpRenderTarget(pMaskSurf, "VegasShadows_mask.dds");
			FullscreenPass::DumpRenderTarget(pBlurSurf, "VegasShadows_blur.dds");
			Settings::SetDumpStage(0);
		}
	}

	void SetupEx(ImageSpaceManager* apISManager, ImageSpaceEffectParam* apParam) {
		SetEffectCount(1);

		ImageSpaceShaderParam* pApplyParam = ImageSpaceShaderParam::CreateObject();
		pApplyParam->ResizeConstantGroup(0, kApplyConsts);
		SetEffect(0, pShaderApply, pApplyParam, kTex_Dest);
		SetEffectInputs(0, kTex_Blur, kTex_Depth, NiTexturingProperty::FILTER_NEAREST,
		                NiTexturingProperty::FILTER_NEAREST);
	}

	void BorrowTexturesEx(ImageSpaceEffectParam* apParam) {
		NiTexture* pDepth = ImageSpaceManager::GetDepthTexture();
		kBuffers[0].SetTexture(pDepth);
		// Sem blur (recursos perdidos), o depth fica no lugar: a entrada nunca é nula.
		kBuffers[1].SetTexture(spBlurTexture ? spBlurTexture.m_pObject : pDepth);
		kTextures.SetAt(kTex_Depth, &kBuffers[0]);
		kTextures.SetAt(kTex_Blur, &kBuffers[1]);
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
		// Sem os passes manuais (RTs perdidos, shaders faltando ou sem depth) o Apply leria um blur
		// velho ou vazio: melhor ficar inativo.
		bool bActive = Settings::bEnabled.Bool() && !BSShaderManager::bIsInInterior &&
		               !Settings::Skip(Settings::kSkip_Effect) && spBlurTexture && pMaskSurf && pBlurHSurf &&
		               kMaskShader.IsValid() && kBlurShader.IsValid() &&
		               GetD3DTexture2D(ImageSpaceManager::GetDepthTexture());
		FrameStats::OnEffectIsActive(bActive);
		if (bActive)
			CaptureMatrices();
		return bActive;
	}

	bool UpdateParamsEx(ImageSpaceEffectParam* apParam) {
		ComputeConstants();
		auto* pApplyParam = static_cast<ImageSpaceShaderParam*>(kEffectParams.GetAt(0));
		if (pApplyParam)
			pApplyParam->CopyPixelConstants(0, kConsts.fApply, sizeof(kConsts.fApply));
		return true;
	}

	void ComputeConstants() {
		NiCamera* pCamera = BSShaderManager::pCamera;
		const float fNear = pCamera ? pCamera->m_kViewFrustum.m_fNear : 5.0f;
		const float fFar  = pCamera ? pCamera->m_kViewFrustum.m_fFar : 300000.0f;
		const float fMode = static_cast<float>(Settings::DebugMode());
		const float fAspect = float(uiWidth) / float(uiHeight ? uiHeight : 1);

		const ShadowFrame& kFrame = g_kShadowFrame;
		const bool bShadow = kFrame.bValid && ShadowMaps::GetAtlasD3D();

		// O atlas foi feito com a câmera do hook; o efeito reconstrói relativo à câmera atual.
		// pos_hook = pos_efeito + (câmera_efeito - câmera_hook).
		float fDelta[3] = { 0.0f, 0.0f, 0.0f };
		if (bShadow) {
			fDelta[0] = fViewCamPos[0] - kFrame.kCamPos.x;
			fDelta[1] = fViewCamPos[1] - kFrame.kCamPos.y;
			fDelta[2] = fViewCamPos[2] - kFrame.kCamPos.z;
		}
		D3DXMATRIX kShift;
		D3DXMatrixTranslation(&kShift, fDelta[0], fDelta[1], fDelta[2]);

		const uint32_t uiAtlas    = ShadowMaps::GetAtlasSize();
		const float    fQuadScale = uiAtlas ? float(kFrame.uiCascadeRes) / float(uiAtlas) : 0.5f;

		float* m = kConsts.fMask;
		SetReg(m, 0, fNear, fFar, fFar - fNear, fNear * fFar);
		SetReg(m, 1, fMode, Settings::uSlopeMode.UInt() == 1 ? 1.0f : 0.0f,
		       fminf(fmaxf(Settings::fSlopeMin.Float(), 0.0f), 1.0f), (Settings::uBackFace.UInt() >= 2 ? 2.0f : float(Settings::uBackFace.UInt())));
		SetReg(m, 2, float(uiWidth), float(uiHeight), 1.0f / uiWidth, 1.0f / uiHeight);
		SetMatrix(m, 3, kInvViewProj);  // c3-c6
		float fOffsets[kCascadeCount];
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			const ShadowCascade& c = kFrame.kCascades[i];
			const D3DXMATRIX kShadowViewProj = kShift * c.kViewProj;
			SetMatrix(m, 7 + 4 * i, kShadowViewProj);  // c7-c22
			// Sem sombra, raio 0: nenhum pixel cai numa cascata.
			SetReg(m, 23 + i, c.fCenter[0] - fDelta[0], c.fCenter[1] - fDelta[1], c.fCenter[2] - fDelta[2],
			       bShadow ? c.fRadius : 0.0f);  // c23-c26
			fOffsets[i] = fmaxf(Settings::fNormalOffset.Float(), 0.0f) * c.fTexelWorld;
		}
		SetReg(m, 27, kFrame.kSunDir.x, kFrame.kSunDir.y, kFrame.kSunDir.z, 0.0f);
		SetReg(m, 28, uiAtlas ? 1.0f / uiAtlas : 0.0f, fQuadScale, fmaxf(Settings::fDepthBias.Float(), 0.0f), bShadow ? 1.0f : 0.0f);
		SetReg(m, 29, fOffsets[0], fOffsets[1], fOffsets[2], fOffsets[3]);
		SetReg(m, 30, fmaxf(Settings::fHandoverBlend.Float(), 0.0f), fmaxf(kFrame.kCascades[kCascadeCount - 1].fSliceFar, 1.0f),
		       0.0f, 0.0f);

		// Blur separável: H (1 texel em x) e V (1 texel em y, final). Rejeição acima de 2 % de
		// diferença de profundidade relativa (VS DepthBlur: 3500 / far ≈ 1,2 %).
		const float fHasAtlas = ShadowMaps::GetAtlasD3D() ? 1.0f : 0.0f;
		const float fSharp    = fmaxf(Settings::fBlurSharpness.Float(), 0.0f);  // negativo daria exp -> inf
		SetReg(kConsts.fBlurH, 0, 1.0f / uiWidth, 0.0f, fSharp, 0.0f);
		SetReg(kConsts.fBlurH, 1, fMode, fAspect, 0.02f, fHasAtlas);
		SetReg(kConsts.fBlurV, 0, 0.0f, 1.0f / uiHeight, fSharp, 1.0f);
		SetReg(kConsts.fBlurV, 1, fMode, fAspect, 0.02f, fHasAtlas);

		// Névoa (como o VPAO main.cpp:250-265): sem névoa, começa longe e não atenua.
		float fFogStart = 500000.0f, fFogEnd = 600000.0f, fFogPower = 1.0f;
		if (BSFogProperty* pFog = World::GetFogProperty()) {
			fFogStart = pFog->fStartDistance;
			fFogEnd   = pFog->fEndDistance;
			fFogPower = pFog->fPower > 0.0f ? pFog->fPower : 1.0f;
		}
		const float fFogInvSpan = fFogEnd > fFogStart + 1.0f ? 1.0f / (fFogEnd - fFogStart) : 0.0f;

		// Cor do céu em linear, normalizada pela luminância (só o tom; a intensidade vem do Darkness).
		float fSky[3] = { powf(fmaxf(kFrame.kSkyColor.r, 0.0f), 2.2f), powf(fmaxf(kFrame.kSkyColor.g, 0.0f), 2.2f),
		                  powf(fmaxf(kFrame.kSkyColor.b, 0.0f), 2.2f) };
		const float fSkyLuma = 0.2126f * fSky[0] + 0.7152f * fSky[1] + 0.0722f * fSky[2];
		for (float& f : fSky)
			f = fSkyLuma > 1e-4f ? fminf(f / fSkyLuma, 2.0f) : 1.0f;

		const float fVisible = bShadow ? kFrame.fStrength * (1.0f - fmaxf(kFrame.fFade, kFrame.fHorizonFade)) : 0.0f;

		float* a = kConsts.fApply;
		SetReg(a, 0, fNear, fFar, fFar - fNear, fNear * fFar);
		SetReg(a, 1, fMode, 0.0f, 0.0f, 0.0f);
		SetReg(a, 2, fGridOffset[0], fGridOffset[1], fGridOffset[2], 1.0f / kGridUnits);
		SetMatrix(a, 3, kInvViewProj);  // c3-c6
		SetReg(a, 7, fVisible, Settings::fDarkness.Float(), Settings::fSkyTint.Float(), 0.0f);
		SetReg(a, 8, fFogStart, fFogInvSpan, fFogPower, 0.0f);
		SetReg(a, 9, fSky[0], fSky[1], fSky[2], 1.0f);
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
};

void* ImageSpaceEffectShadow::vtable[8] = {};

ImageSpaceEffectShadow* pEffect = nullptr;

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
	CreateMaskTextures();

	kMaskShader.Load();
	kBlurShader.Load();
	pShaderApply = ShaderApply::CreateObject(&UseMultiplyBlend);
	pEffect      = ImageSpaceEffectShadow::CreateObject();

	pShaderApply->ReloadShaders();
	pEffect->Setup(ImageSpaceManager::GetSingleton(), nullptr);

	_MESSAGE("Efeito criado (%p): apply %p na engine; máscara e blur como passes manuais (%s, %s).", pEffect,
	         pShaderApply, kMaskShader.IsValid() ? "ok" : "FALTANDO", kBlurShader.IsValid() ? "ok" : "FALTANDO");
	return pEffect;
}

void ReloadShaders() {
	if (!pShaderApply)
		return;
	kMaskShader.Load();
	kBlurShader.Load();
	pShaderApply->ReloadShaders();
	_MESSAGE("Shaders recarregados.");
}

void OnDeviceReset(bool abBeforeReset) {
	if (abBeforeReset) {
		ReleaseMaskTextures();
		_MESSAGE("Reset do device: máscara e blur liberados.");
	}
	else {
		uint32_t uiNewWidth, uiNewHeight;
		GetScreenSize(uiNewWidth, uiNewHeight);
		if (uiNewWidth != uiWidth || uiNewHeight != uiHeight)
			_MESSAGE("Resolução mudou de %ux%u para %ux%u.", uiWidth, uiHeight, uiNewWidth, uiNewHeight);
		uiWidth  = uiNewWidth;
		uiHeight = uiNewHeight;
		CreateMaskTextures();
	}
}

} // namespace ApplyEffect
