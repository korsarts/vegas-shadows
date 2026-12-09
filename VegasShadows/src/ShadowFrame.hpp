#pragma once
// Estado da sombra calculado no hook (antes da cena) e lido pelo efeito (depois do depth).
// Tudo em espaço do mundo relativo à câmera do hook (kCamPos).

#include <d3dx9math.h>

#include "Gamebryo/NiColor.hpp"
#include "Gamebryo/NiPoint3.hpp"

constexpr uint32_t kCascadeCount = 4;  // Near, Middle, Far, Lod: posições (i % 2, i / 2) do atlas

// Atlas 2×2 generalizado (v0.3 passo 2, D55): cada cascata com o seu lado; linha 0 = cascatas 0 e 1, linha 1 = 2 e 3.
// A coluna tem a largura da maior das duas cascatas dela, a linha a altura da maior das duas. Com as 4 iguais (R), o
// atlas é 2R × 2R com quadrantes de R, como até a 0.2.1. Cada cascata fica no canto superior esquerdo da sua célula.
struct AtlasLayout {
	uint32_t uiRes[kCascadeCount] = {};  // lado de cada cascata
	uint32_t uiX[kCascadeCount]   = {};  // canto superior esquerdo, em texels
	uint32_t uiY[kCascadeCount]   = {};
	uint32_t uiWidth  = 0;
	uint32_t uiHeight = 0;
	bool operator==(const AtlasLayout&) const = default;
};

inline AtlasLayout MakeAtlasLayout(const uint32_t (&auiRes)[kCascadeCount]) {
	auto Max = [](uint32_t a, uint32_t b) { return a > b ? a : b; };
	const uint32_t uiCol0 = Max(auiRes[0], auiRes[2]), uiCol1 = Max(auiRes[1], auiRes[3]);
	const uint32_t uiRow0 = Max(auiRes[0], auiRes[1]), uiRow1 = Max(auiRes[2], auiRes[3]);
	AtlasLayout k;
	for (uint32_t i = 0; i < kCascadeCount; i++) {
		k.uiRes[i] = auiRes[i];
		k.uiX[i]   = (i % 2) ? uiCol0 : 0;
		k.uiY[i]   = (i / 2) ? uiRow0 : 0;
	}
	k.uiWidth  = uiCol0 + uiCol1;
	k.uiHeight = uiRow0 + uiRow1;
	return k;
}

// Frustum da câmera para o corte dos casters (v0.5, D64, D65): os 4 planos laterais do frustum inteiro, abertos pela
// margem angular (fVSCasterMargin) e empurrados kViewSlack para fora, relativos a kCamPos, normal para dentro. kRays:
// os 4 cantos sem margem (distância 1), para saber se a vista de um frame posterior saiu desta (kStale_View).
// bCulled: o corte tirou algo da cascata no desenho (só nela o kStale_View vale; 0.4.2).
constexpr float kViewSlack = 256.0f;  // folga de translação dos planos (unidades): a câmera andar menos que isso não deixa a cascata velha

struct CasterView {
	D3DXPLANE   kPlanes[4] = {};
	D3DXVECTOR3 kRays[4]   = {};
	NiPoint3    kCamPos    = { 0.0f, 0.0f, 0.0f };
	float       fSlack     = 0.0f;   // folga de translação embutida nos planos (unidades)
	bool        bValid     = false;
	bool        bCulled    = false;
};

struct ShadowCascade {
	D3DXMATRIX kLightView;            // relativa à câmera
	D3DXMATRIX kViewProj;             // relativa à câmera, com texel snap
	float      fCenter[3]  = {};      // centro da esfera, relativo à câmera
	float      fRadius     = 0.0f;
	float      fTexelWorld = 0.0f;    // tamanho de um texel em unidades do jogo
	float      fDepthRange = 0.0f;    // faixa de z da ortográfica (unidades): 2·raio, mais o recuo X do olho na cascata 0 (D78)
	float      fSliceNear  = 0.0f;    // fatia do frustum coberta (distância à câmera)
	float      fSliceFar   = 0.0f;
	bool       bCameraCentered = false;  // esfera centrada na câmera (v0.2, passo 3): a transição da máscara vale em toda a volta
	NiPoint3   kCamPos     = { 0.0f, 0.0f, 0.0f };  // câmera do hook quando a cascata foi desenhada (D39)
	NiPoint3   kSunDir     = { 0.0f, 0.0f, 1.0f };  // sol com que ela foi desenhada (D39)
	CasterView kView;                                 // vista do frame em que ela foi desenhada (v0.5, D65)
};

// Motivo da divisão 0/1 estar ligada ou não neste frame (D78), para o log.
enum NearSplitReason : uint8_t {
	kSplit_Active = 0,
	kSplit_Option,   // α = 0, iVSCascadeCenter 0, iVSDebugSkip 4 ou sem sombra
	kSplit_Type,     // um tipo de caster vai só até a cascata 0
	kSplit_Sphere,   // a esfera da cascata 1 usada não contém a da 0
	kSplit_Sun,      // sol da cascata 1 usada diferente do da 0
	kSplit_Margin,   // margem do plano grande demais diante de X
	kSplit_Count
};

struct ShadowFrame {
	bool       bValid       = false;  // as 4 cascatas do atlas são válidas (as de longe podem ser de frames anteriores, D39)
	uint32_t   uiFrame      = 0;

	// Sol
	NiPoint3   kSunDir      = { 0.0f, 0.0f, 1.0f };  // aponta para o sol (quantizada e suavizada: a das cascatas)
	NiPoint3   kRawSunDir   = { 0.0f, 0.0f, 1.0f };  // direção real, antes da quantização
	bool       bMoon        = false;                 // a direção vem do disco da lua
	float      fDayLight    = 1.0f;
	float      fFade        = 0.0f;  // 1 = sem sombra (transição dia/noite)
	float      fHorizonFade = 0.0f;  // 1 = sem sombra (sol rente ao horizonte)
	float      fStrength    = 1.0f;  // luz direcional / (direcional + ambiente)
	NiColor    kSkyColor    = { 1.0f, 1.0f, 1.0f };
	float      fFogStart    = -1.0f;  // BSFogProperty do jogo (só para o log; -1 = sem névoa)
	float      fFogEnd      = -1.0f;
	float      fFogPower    = -1.0f;

	// Cascatas
	NiPoint3      kCamPos      = { 0.0f, 0.0f, 0.0f };  // posição da câmera do mundo no hook
	ShadowCascade kCascades[kCascadeCount];
	float         fFovFactor   = 1.0f;                  // raio × tan(FOV padrão / 2) / tan(FOV atual / 2)
	CasterView    kView;                                // vista deste frame (v0.5): copiada nas cascatas desenhadas
	uint32_t      uiCascadeRes[kCascadeCount] = {};     // lado de cada cascata no atlas (D55)

	// Divisão entre as cascatas 0 e 1 (D78): a 0 guarda só os casters até X à frente da fatia dela (olho recuado X, z
	// verdadeiro sem RasterZ, clipping no near) e a cascata 1 dá o oclusor distante na máscara (taps com z < fSplitZ1).
	// fNearSplitX > 0 sempre que a configuração permite (o olho recua mesmo no fallback); bNearSplit é a decisão do
	// frame, tomada no hook com a cascata 1 que a máscara vai usar.
	float         fNearSplitX   = 0.0f;
	bool          bNearSplit    = false;
	float         fSplitZ1      = 0.0f;   // near da cascata 0 no z verdadeiro da cascata 1, com a margem
	uint8_t       ucSplitReason = 0;      // NearSplitReason

	// LOD de terreno (lidos no hook, finitos): área carregada relativa a kCamPos, com a meia-extensão
	// menos 15 (VS RenderPass.cpp:719-723), e o fLODLandDrop do jogo. Extensão 0 = sem drop.
	float         fLoadedRange[4] = {};
	float         fLodLandDrop    = 0.0f;
};

extern ShadowFrame g_kShadowFrame;
