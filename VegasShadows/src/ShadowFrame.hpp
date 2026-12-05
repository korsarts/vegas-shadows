#pragma once
// Estado da sombra calculado no hook (antes da cena) e lido pelo efeito (depois do depth).
// Tudo em espaço do mundo relativo à câmera do hook (kCamPos).

#include <d3dx9math.h>

#include "Gamebryo/NiColor.hpp"
#include "Gamebryo/NiPoint3.hpp"

constexpr uint32_t kCascadeCount = 4;  // Near, Middle, Far, Lod: quadrantes (i % 2, i / 2) do atlas

struct ShadowCascade {
	D3DXMATRIX kLightView;            // relativa à câmera
	D3DXMATRIX kViewProj;             // relativa à câmera, com texel snap
	float      fCenter[3]  = {};      // centro da esfera, relativo à câmera
	float      fRadius     = 0.0f;
	float      fTexelWorld = 0.0f;    // tamanho de um texel em unidades do jogo
	float      fSliceNear  = 0.0f;    // fatia do frustum coberta (distância à câmera)
	float      fSliceFar   = 0.0f;
	bool       bCameraCentered = false;  // esfera centrada na câmera (v0.2, passo 3): a transição da máscara vale em toda a volta
	NiPoint3   kCamPos     = { 0.0f, 0.0f, 0.0f };  // câmera do hook quando a cascata foi desenhada (D39)
	NiPoint3   kSunDir     = { 0.0f, 0.0f, 1.0f };  // sol com que ela foi desenhada (D39)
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
	uint32_t      uiCascadeRes = 0;

	// LOD de terreno (lidos no hook, finitos): área carregada relativa a kCamPos, com a meia-extensão
	// menos 15 (VS RenderPass.cpp:719-723), e o fLODLandDrop do jogo. Extensão 0 = sem drop.
	float         fLoadedRange[4] = {};
	float         fLodLandDrop    = 0.0f;
};

extern ShadowFrame g_kShadowFrame;
