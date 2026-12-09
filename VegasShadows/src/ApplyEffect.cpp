#include "ApplyEffect.hpp"

#include "FrameStats.hpp"
#include "FullscreenPass.hpp"
#include "GpuTimer.hpp"
#include "ImageSpaceShaderEx.hpp"
#include "PlayerBody.hpp"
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
constexpr uint32_t kMaskConsts     = 40;
constexpr uint32_t kTemporalConsts = 11;
constexpr uint32_t kBlurConsts     = 5;
constexpr uint32_t kApplyConsts = 10;

// Acúmulo temporal (D34): histórico inválido depois de uma pausa, de um salto da câmera ou com
// limiar de rejeição de profundidade relativa acima deste.
constexpr float kTemporalMaxGapSeconds = 0.25f;
constexpr float kTemporalMaxCamJump    = 300.0f;  // unidades por frame
constexpr float kTemporalRejectDepth   = 0.03f;

// Penumbra variável (D76): teto da distância receptor→oclusor (~2 km; a torre a 500 m dá d ≈ 35000).
constexpr float kPenumbraMaxDist  = 150000.0f;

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
// Histórico do acúmulo temporal, em ping-pong: o pass lê [1 - cur] e escreve [cur].
IDirect3DTexture9* pHistTex[2]  = {};
IDirect3DSurface9* pHistSurf[2] = {};
uint32_t           uiHistCur    = 0;
bool               bHistCreated = false;  // RTs recém-criados: conteúdo indefinido, histórico inválido

FullscreenPass::Shader kMaskShader = { "VSMask" };
FullscreenPass::Shader kTemporalShader = { "VSTemporal" };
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
	for (uint32_t i = 0; i < 2; i++) {
		if (pHistSurf[i]) { pHistSurf[i]->Release(); pHistSurf[i] = nullptr; }
		if (pHistTex[i])  { pHistTex[i]->Release();  pHistTex[i]  = nullptr; }
	}
	spBlurTexture = nullptr;
}

const char* FormatName(D3DFORMAT aeFormat) {
	return aeFormat == D3DFMT_A16B16G16R16F ? "A16B16G16R16F" : (aeFormat == D3DFMT_G16R16F ? "G16R16F" : "?");
}

// Máscara, histórico e blur H em 4 canais (R luz, G viewZ/far, B raio da penumbra, D76); o blur V, lido pelo
// Apply, fica em G16R16F.
bool CreateRT(IDirect3DTexture9*& arTex, IDirect3DSurface9*& arSurf, D3DFORMAT aeFormat) {
	IDirect3DDevice9* pDevice = NiDX9Renderer::GetSingleton()->GetD3DDevice();
	HRESULT hr = pDevice->CreateTexture(uiWidth, uiHeight, 1, D3DUSAGE_RENDERTARGET, aeFormat, D3DPOOL_DEFAULT,
	                                    &arTex, nullptr);
	if (SUCCEEDED(hr))
		hr = arTex->GetSurfaceLevel(0, &arSurf);
	if (FAILED(hr))
		_MESSAGE("ERRO: não foi possível criar um RT %ux%u %s (hr 0x%08X).", uiWidth, uiHeight, FormatName(aeFormat),
		         hr);
	return SUCCEEDED(hr);
}

void CreateMaskTextures() {
	ReleaseMaskTextures();
	if (!CreateRT(pMaskTex, pMaskSurf, D3DFMT_A16B16G16R16F) || !CreateRT(pBlurHTex, pBlurHSurf, D3DFMT_A16B16G16R16F) ||
	    !CreateRT(pBlurTex, pBlurSurf, D3DFMT_G16R16F)) {
		ReleaseMaskTextures();
		return;
	}
	pBlurTex->AddRef();  // a referência criada vai para o wrapper
	spBlurTexture = BSD3DTexture::CreateObject(pBlurTex);
	_MESSAGE("Máscara e blur criados: %ux%u, máscara e H A16B16G16R16F, V G16R16F (%p, H %p, V %p; NiTexture do "
	         "blur %p)", uiWidth, uiHeight,
	         pMaskTex, pBlurHTex, pBlurTex, spBlurTexture.m_pObject);

	// Sem o histórico a sombra continua, só sem o acúmulo temporal.
	if (CreateRT(pHistTex[0], pHistSurf[0], D3DFMT_A16B16G16R16F) &&
	    CreateRT(pHistTex[1], pHistSurf[1], D3DFMT_A16B16G16R16F)) {
		_MESSAGE("Histórico do acúmulo temporal criado: 2 × %ux%u A16B16G16R16F (%p, %p)", uiWidth, uiHeight, pHistTex[0],
		         pHistTex[1]);
	}
	else {
		for (uint32_t i = 0; i < 2; i++) {
			if (pHistSurf[i]) { pHistSurf[i]->Release(); pHistSurf[i] = nullptr; }
			if (pHistTex[i])  { pHistTex[i]->Release();  pHistTex[i]  = nullptr; }
		}
		_MESSAGE("ERRO: histórico do acúmulo temporal não criado; a máscara segue sem ele.");
	}
	uiHistCur    = 0;
	bHistCreated = true;
}

bool HasHistory() { return pHistSurf[0] && pHistSurf[1]; }

// Constantes dos três passes, calculadas uma vez por frame.
struct PassConstants {
	float fMask[kMaskConsts * 4];
	float fTemporal[kTemporalConsts * 4];
	float fTemporalDebug[kTemporalConsts * 4];  // igual, com o modo 11 (pass só de visualização)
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

	// Frame anterior, para o acúmulo temporal.
	D3DXMATRIX        kPrevViewProjRel;  // viewproj relativa à câmera anterior
	float             fPrevCamPos[3];
	float             fPrevNear;
	float             fPrevFar;
	LONGLONG          llPrevQpc;
	bool              bPrevShadow;       // g_kShadowFrame.bValid no frame anterior
	uint32_t          uiPrevMode;        // modo debug no frame anterior (o histórico de outro modo não serve)
	bool              bHistValid;        // o histórico [1 - cur] corresponde ao frame anterior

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
		D3DXMatrixIdentity(&pEffect->kPrevViewProjRel);
		for (uint32_t i = 0; i < 3; i++)
			pEffect->fPrevCamPos[i] = 0.0f;
		pEffect->fPrevNear   = pEffect->fPrevFar = 0.0f;
		pEffect->llPrevQpc   = 0;
		pEffect->bPrevShadow = false;
		pEffect->uiPrevMode  = 0;
		pEffect->bHistValid  = false;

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
		PlayerBody::ProbeLate();  // v0.4 passo 3a: o viewmodel mudou depois do Collect?

		// Constantes regravadas aqui, com as matrizes deste frame, seja qual for a ordem em que
		// o jogo chama UpdateParams e Render.
		UpdateParamsEx(apParam);

		// Máscara e blur pelo device; a engine só desenha o pass de aplicação.
		RenderManualPasses();

		// ImageSpaceEffect::Render original: desenha o pass de aplicação.
		GpuTimer::Begin(GpuTimer::kSeg_Apply);
		ThisCall(0xBA3F20, this, apScreenShape, apRenderer, apParam, abEndFrame);
		GpuTimer::End(GpuTimer::kSeg_Apply);
	}

	void RenderManualPasses() {
		if (!pMaskSurf || !pBlurHSurf || !pBlurSurf)
			return;
		IDirect3DTexture9* pDepth = GetD3DTexture2D(ImageSpaceManager::GetDepthTexture());
		IDirect3DTexture9* pAtlas = ShadowMaps::GetAtlasD3D();
		if (!pDepth)
			return;
		IDirect3DTexture9* pAtlasOrDepth = pAtlas ? pAtlas : pDepth;  // sem atlas, AtlasData.w = 0

		GpuTimer::Begin(GpuTimer::kSeg_Mask);
		FullscreenPass::Draw(kMaskShader, pMaskSurf, uiWidth, uiHeight, pDepth, pAtlasOrDepth, kConsts.fMask,
		                     kMaskConsts);
		GpuTimer::End(GpuTimer::kSeg_Mask);

		// Acúmulo temporal: escreve o histórico [cur] e o blur lê dele.
		IDirect3DTexture9* pBlurInput = pMaskTex;
		const uint32_t     uiCur      = uiHistCur;
		bool bTemporalDebug = false;
		if (PrepareTemporal()) {
			GpuTimer::Begin(GpuTimer::kSeg_Temporal);
			FullscreenPass::Draw(kTemporalShader, pHistSurf[uiCur], uiWidth, uiHeight, pMaskTex, pHistTex[1 - uiCur],
			                     kConsts.fTemporal, kTemporalConsts);
			// Modo 11: a classificação vai num pass à parte, direto para a entrada do blur V (que repassa
			// os modos >= 9), para não gravar a visualização no histórico.
			if (Settings::DebugMode() == Settings::kDebug_Temporal) {
				FullscreenPass::Draw(kTemporalShader, pBlurHSurf, uiWidth, uiHeight, pMaskTex, pHistTex[1 - uiCur],
				                     kConsts.fTemporalDebug, kTemporalConsts);
				bTemporalDebug = true;
			}
			GpuTimer::End(GpuTimer::kSeg_Temporal);
			pBlurInput = pHistTex[uiCur];
			uiHistCur  = 1 - uiCur;
			bHistValid = true;  // o próximo frame lê o que acabou de ser escrito
		}
		else {
			bHistValid = false;
		}

		GpuTimer::Begin(GpuTimer::kSeg_Blur);
		if (!bTemporalDebug)
			FullscreenPass::Draw(kBlurShader, pBlurHSurf, uiWidth, uiHeight, pBlurInput, pAtlasOrDepth, kConsts.fBlurH,
			                     kBlurConsts);
		FullscreenPass::Draw(kBlurShader, pBlurSurf, uiWidth, uiHeight, pBlurHTex, pAtlasOrDepth, kConsts.fBlurV,
		                     kBlurConsts);
		GpuTimer::End(GpuTimer::kSeg_Blur);

		if (Settings::DumpStage() == 2) {
			FullscreenPass::DumpRenderTarget(pMaskSurf, "VegasShadows_mask.dds");
			if (pBlurInput != pMaskTex)
				FullscreenPass::DumpRenderTarget(pHistSurf[uiCur], "VegasShadows_temporal.dds");
			FullscreenPass::DumpRenderTarget(pBlurSurf, "VegasShadows_blur.dds");
			Settings::SetDumpStage(0);
		}
	}

	// Decide se o pass temporal roda neste frame, calcula as constantes dele e guarda o estado
	// deste frame para o próximo. Com o histórico inválido o pass roda mesmo assim, só copiando a
	// máscara (TemporalParams.w = 0), para semear o histórico.
	bool PrepareTemporal() {
		LARGE_INTEGER kNow, kFreq;
		QueryPerformanceCounter(&kNow);
		QueryPerformanceFrequency(&kFreq);
		const float fSeconds = llPrevQpc && kFreq.QuadPart ? float(double(kNow.QuadPart - llPrevQpc) / double(kFreq.QuadPart)) : 1e9f;

		NiCamera* pCamera = BSShaderManager::pCamera;
		const float fNear = pCamera ? pCamera->m_kViewFrustum.m_fNear : 5.0f;
		const float fFar  = pCamera ? pCamera->m_kViewFrustum.m_fFar : 300000.0f;
		const bool  bShadow = g_kShadowFrame.bValid && ShadowMaps::GetAtlasD3D();

		D3DXMATRIX kViewRel = kView;
		kViewRel._41 = kViewRel._42 = kViewRel._43 = 0.0f;
		const D3DXMATRIX kViewProjRel = kViewRel * kProj;

		const float fDelta[3] = { fViewCamPos[0] - fPrevCamPos[0], fViewCamPos[1] - fPrevCamPos[1],
		                          fViewCamPos[2] - fPrevCamPos[2] };
		const float fJump = sqrtf(fDelta[0] * fDelta[0] + fDelta[1] * fDelta[1] + fDelta[2] * fDelta[2]);

		const uint32_t uiMode    = Settings::DebugMode();
		const bool     bShadowMode = uiMode == Settings::kDebug_Off || uiMode == Settings::kDebug_RawMask ||
		                             uiMode == Settings::kDebug_Mask || uiMode == Settings::kDebug_Cascade ||
		                             uiMode == Settings::kDebug_Temporal || uiMode == Settings::kDebug_Penumbra;
		const float    fWeight = fminf(Settings::fTemporal.Float(), 0.98f);
		const bool     bRun    = fWeight > 0.0f && bShadowMode && HasHistory() && kTemporalShader.IsValid();

		const bool bValid = bRun && bHistValid && !bHistCreated && fSeconds <= kTemporalMaxGapSeconds &&
		                    fJump <= kTemporalMaxCamJump && std::isfinite(fJump) && fNear == fPrevNear &&
		                    fFar == fPrevFar && bShadow == bPrevShadow && uiMode == uiPrevMode;

		if (bRun) {
			// Peso definido a 60 fps: α = peso^(dt·60), com dt entre 1 ms e 0,1 s.
			const float fDt    = fminf(fmaxf(fSeconds, 0.001f), 0.1f);
			const float fAlpha = powf(fWeight, fDt * 60.0f);

			// Posição relativa à câmera anterior = relativa à atual + (atual - anterior).
			D3DXMATRIX kShift;
			D3DXMatrixTranslation(&kShift, fDelta[0], fDelta[1], fDelta[2]);
			const D3DXMATRIX kPrev = kShift * kPrevViewProjRel;

			float* t = kConsts.fTemporal;
			SetReg(t, 0, fNear, fFar, fFar - fNear, fNear * fFar);
			// O pass que grava o histórico roda sempre como modo 0; o modo 11 tem pass próprio.
			SetReg(t, 1, fAlpha, kTemporalRejectDepth, 0.0f, bValid ? 1.0f : 0.0f);
			SetReg(t, 2, float(uiWidth), float(uiHeight), 1.0f / uiWidth, 1.0f / uiHeight);
			SetMatrix(t, 3, kInvViewProj);  // c3-c6
			SetMatrix(t, 7, kPrev);         // c7-c10
			memcpy(kConsts.fTemporalDebug, t, sizeof(kConsts.fTemporalDebug));
			kConsts.fTemporalDebug[1 * 4 + 2] = float(Settings::kDebug_Temporal);
			bHistCreated = false;
		}

		kPrevViewProjRel = kViewProjRel;
		for (uint32_t i = 0; i < 3; i++)
			fPrevCamPos[i] = fViewCamPos[i];
		fPrevNear   = fNear;
		fPrevFar    = fFar;
		llPrevQpc   = kNow.QuadPart;
		bPrevShadow = bShadow;
		uiPrevMode  = uiMode;
		return bRun;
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


		// Atlas 2×2 generalizado (D55): retângulo de cada cascata em UV.
		const AtlasLayout& kLayout = ShadowMaps::GetAtlasLayout();
		const float fInvW = kLayout.uiWidth ? 1.0f / float(kLayout.uiWidth) : 0.0f;
		const float fInvH = kLayout.uiHeight ? 1.0f / float(kLayout.uiHeight) : 0.0f;

		float* m = kConsts.fMask;
		SetReg(m, 0, fNear, fFar, fFar - fNear, fNear * fFar);
		SetReg(m, 1, fMode, Settings::uSlopeMode.UInt() == 1 ? 1.0f : 0.0f,
		       fminf(fmaxf(Settings::fSlopeMin.Float(), 0.0f), 1.0f), (Settings::uBackFace.UInt() >= 2 ? 2.0f : float(Settings::uBackFace.UInt())));
		SetReg(m, 2, float(uiWidth), float(uiHeight), 1.0f / uiWidth, 1.0f / uiHeight);
		SetMatrix(m, 3, kInvViewProj);  // c3-c6
		float fOffsets[kCascadeCount];
		float fFarSide[kCascadeCount];
		for (uint32_t i = 0; i < kCascadeCount; i++) {
			const ShadowCascade& c = kFrame.kCascades[i];
			fFarSide[i] = c.bCameraCentered ? 0.0f : 1.0f;
			// Cada cascata foi feita com a câmera do hook do frame em que foi desenhada (as de longe podem ser
			// de frames anteriores, D39); o efeito reconstrói relativo à câmera atual.
			// pos_cascata = pos_efeito + (câmera_efeito - câmera_cascata).
			float fDelta[3] = { 0.0f, 0.0f, 0.0f };
			if (bShadow) {
				fDelta[0] = fViewCamPos[0] - c.kCamPos.x;
				fDelta[1] = fViewCamPos[1] - c.kCamPos.y;
				fDelta[2] = fViewCamPos[2] - c.kCamPos.z;
			}
			D3DXMATRIX kShift;
			D3DXMatrixTranslation(&kShift, fDelta[0], fDelta[1], fDelta[2]);
			const D3DXMATRIX kShadowViewProj = kShift * c.kViewProj;
			SetMatrix(m, 7 + 4 * i, kShadowViewProj);  // c7-c22
			// Sem sombra, raio 0: nenhum pixel cai numa cascata.
			SetReg(m, 23 + i, c.fCenter[0] - fDelta[0], c.fCenter[1] - fDelta[1], c.fCenter[2] - fDelta[2],
			       bShadow ? c.fRadius : 0.0f);  // c23-c26
			fOffsets[i] = fmaxf(Settings::fNormalOffset.Float(), 0.0f) * c.fTexelWorld;
		}
		SetReg(m, 27, kFrame.kSunDir.x, kFrame.kSunDir.y, kFrame.kSunDir.z, 0.0f);
		SetReg(m, 28, fInvW, fInvH, fmaxf(Settings::fDepthBias.Float(), 0.0f), bShadow ? 1.0f : 0.0f);
		SetReg(m, 29, fOffsets[0], fOffsets[1], fOffsets[2], fOffsets[3]);
		SetReg(m, 30, fmaxf(Settings::fHandoverBlend.Float(), 0.0f), fmaxf(kFrame.kCascades[kCascadeCount - 1].fSliceFar, 1.0f),
		       0.0f, 0.0f);
		SetReg(m, 31, fFarSide[0], fFarSide[1], fFarSide[2], fFarSide[3]);  // transição só do lado de longe (D36) ou em toda a volta
		SetReg(m, 32, Settings::CascadeDarkness(0), Settings::CascadeDarkness(1), Settings::CascadeDarkness(2),
		       Settings::CascadeDarkness(3));  // escuridão por cascata (D55)
		for (uint32_t i = 0; i < kCascadeCount; i++)  // c33-c36
			SetReg(m, 33 + i, float(kLayout.uiX[i]) * fInvW, float(kLayout.uiY[i]) * fInvH, float(kLayout.uiRes[i]) * fInvW,
			       float(kLayout.uiRes[i]) * fInvH);
		// Penumbra (D76): faixa de z da ortográfica de cada cascata (0 a 2R, mais o recuo X na cascata 0, D78) e
		// r = d · tan(α/2).
		SetReg(m, 37, kFrame.kCascades[0].fDepthRange, kFrame.kCascades[1].fDepthRange, kFrame.kCascades[2].fDepthRange,
		       kFrame.kCascades[3].fDepthRange);
		const float fTanHalf = bShadow ? tanf(Settings::PenumbraAngle() * 0.5f * (3.14159265f / 180.0f)) : 0.0f;
		SetReg(m, 38, fTanHalf, kPenumbraMaxDist, 0.0f, 0.0f);
		// Divisão 0/1 (D78): c39 = (near da cascata 0 no z da cascata 1, 1 = ativa, escala do bias da cascata 0, 0). O bias
		// do atlas é em clip z; com a faixa da cascata 0 maior que 2R, a escala o mantém nas mesmas unidades do mundo.
		const ShadowCascade& c0 = kFrame.kCascades[0];
		const float fBiasScale0 = c0.fDepthRange > 0.0f ? fminf(2.0f * c0.fRadius / c0.fDepthRange, 1.0f) : 1.0f;
		const bool  bSplit      = bShadow && kFrame.bNearSplit;
		SetReg(m, 39, bSplit ? kFrame.fSplitZ1 : 0.0f, bSplit ? 1.0f : 0.0f, fBiasScale0, 0.0f);

		// Blur separável: H (1 texel em x) e V (1 texel em y, final). Rejeição acima de 2 % de
		// diferença de profundidade relativa (VS DepthBlur: 3500 / far ≈ 1,2 %).
		const float fHasAtlas = ShadowMaps::GetAtlasD3D() ? 1.0f : 0.0f;
		const float fSharp    = fmaxf(Settings::fBlurSharpness.Float(), 0.0f);  // negativo daria exp -> inf
		SetReg(kConsts.fBlurH, 0, 1.0f / uiWidth, 0.0f, fSharp, 0.0f);
		// Modo 4: o atlas aparece com a proporção dele (largura/altura), encostado à esquerda.
		const float fAtlasAspect = kLayout.uiWidth ? fAspect * float(kLayout.uiHeight) / float(kLayout.uiWidth) : fAspect;
		SetReg(kConsts.fBlurH, 1, fMode, fAtlasAspect, 0.02f, fHasAtlas);
		SetReg(kConsts.fBlurV, 0, 0.0f, 1.0f / uiHeight, fSharp, 1.0f);
		SetReg(kConsts.fBlurV, 1, fMode, fAtlasAspect, 0.02f, fHasAtlas);
		// Penumbra (D76): c2 = (ligado, raio mín. px, raio máx. px, far), c3 = (tan fovX/2, tan fovY/2, mundo por px a
		// 1 unidade, 1 = dilatação só no lado aceso, o padrão). Ligado com α > 0 e sombra no modo (fTanHalf já é 0 sem eles, e
		// com iVSSoftShadows 0, que zera o α).
		const float fTanX = kProj._11 != 0.0f ? 1.0f / kProj._11 : 1.0f;
		const float fTanY = kProj._22 != 0.0f ? 1.0f / kProj._22 : 1.0f;
		const float fMaxPx = Settings::PenumbraMaxPx();
		const float fSoft  = fTanHalf > 0.0f ? 1.0f : 0.0f;
		const float fLitDilate = Settings::Skip(Settings::kSkip_LitDilate) ? 0.0f : 1.0f;  // padrão: só no lado aceso (62º teste)
		for (float* b : { kConsts.fBlurH, kConsts.fBlurV }) {
			SetReg(b, 2, fSoft, Settings::PenumbraMinPx(), fMaxPx, fFar);
			SetReg(b, 3, fTanX, fTanY, 2.0f * fTanY / float(uiHeight ? uiHeight : 1), fLitDilate);
			// Ajuste (Fase 5): c4 = (taps da dilatação, taps da gaussiana, tolerância de profundidade, curva da dilatação).
			SetReg(b, 4, float(Settings::BlurDilTaps()), float(Settings::BlurGaussTaps()), Settings::BlurDepthTol(),
			       Settings::BlurDilCurve());
		}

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
	kTemporalShader.Load();
	kBlurShader.Load();
	pShaderApply = ShaderApply::CreateObject(&UseMultiplyBlend);
	pEffect      = ImageSpaceEffectShadow::CreateObject();

	pShaderApply->ReloadShaders();
	pEffect->Setup(ImageSpaceManager::GetSingleton(), nullptr);

	_MESSAGE("Efeito criado (%p): apply %p na engine; máscara, temporal e blur como passes manuais (%s, %s, %s).",
	         pEffect, pShaderApply, kMaskShader.IsValid() ? "ok" : "FALTANDO",
	         kTemporalShader.IsValid() ? "ok" : "FALTANDO", kBlurShader.IsValid() ? "ok" : "FALTANDO");
	return pEffect;
}

void ReloadShaders() {
	if (!pShaderApply)
		return;
	kMaskShader.Load();
	kTemporalShader.Load();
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
