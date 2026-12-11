#pragma once
// Efeito de tela do Vegas Shadows, registrado no Depth Resolve com PrependPostDepthEffect.
// Roda logo depois da resolução do depth e antes da água e dos transparentes (DR main.cpp:112-132).
//
// Cadeia (máscara e blur desenhados pelo device, ver FullscreenPass.hpp; a engine só faz o Apply):
//   Mask : INTZ + atlas -> máscara (A16B16G16R16F: R = luz, G = depth linear / far,
//          B = raio da penumbra em mundo, 0 até a Fase 2 da v0.7, D76)
//   Blur : máscara (+ atlas nos modos debug) -> máscara suavizada (bilateral por profundidade); H em
//          A16B16G16R16F (repassa o B), V em G16R16F (R e G, lidos pelo Apply)
//   Apply: máscara suavizada + INTZ -> cena (blend multiplicativo)

class ImageSpaceEffect;

namespace ApplyEffect {

// Cria texturas, shaders e o efeito. Chamar no kMessage_DeferredInit.
ImageSpaceEffect* Init();

// Recarrega os shaders (mensagem "Shader Loader" tipo 0).
void ReloadShaders();

// Máscara e blur ficam em D3DPOOL_DEFAULT: liberar antes do reset, recriar depois.
void OnDeviceReset(bool abBeforeReset);

// Resolução usada pela engine para o render target da cena (letterbox ou tela).
void GetScreenSize(uint32_t& aruiWidth, uint32_t& aruiHeight);

} // namespace ApplyEffect
