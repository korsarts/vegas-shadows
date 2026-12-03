#pragma once
// Efeito de tela do Vegas Shadows, registrado no Depth Resolve com PrependPostDepthEffect.
// Roda logo depois da resolução do depth e antes da água e dos transparentes (DR main.cpp:112-132).
//
// Cadeia (Fase 1; a Fase 2 põe a sombra na máscara e o blur no meio):
//   0 Mask : INTZ -> máscara (G16R16F)
//   1 Apply: máscara (+ INTZ, + cópia da cena no plano B) -> cena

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
