#pragma once
// Efeito de tela do Vegas Shadows, registrado no Depth Resolve com PrependPostDepthEffect.
// Roda logo depois da resolução do depth e antes da água e dos transparentes (DR main.cpp:112-132).
//
// Cadeia:
//   0 Mask : INTZ + atlas -> máscara (G16R16F: R = luz, G = depth linear / far)
//   1 Blur : máscara -> máscara suavizada (bilateral por profundidade)
//   2 Apply: máscara suavizada (+ INTZ, atlas e máscara crua nos modos debug, cópia da cena no plano B) -> cena

class ImageSpaceEffect;

namespace ApplyEffect {

// Cria texturas, shaders e o efeito. Chamar no kMessage_DeferredInit.
ImageSpaceEffect* Init();

// Recarrega os shaders (mensagem "Shader Loader" tipo 0).
void ReloadShaders();

// Recursos D3DPOOL_DEFAULT próprios (cópia da cena do plano B).
void OnDeviceReset(bool abBeforeReset);

// Resolução usada pela engine para o render target da cena (letterbox ou tela).
void GetScreenSize(uint32_t& aruiWidth, uint32_t& aruiHeight);

} // namespace ApplyEffect
