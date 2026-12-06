#pragma once
// Atlas das cascatas e hook de entrada por frame.
// Fase 2: a cada frame de exterior calcula o sol e a cascata Near, percorre as células carregadas
// e desenha a geometria estática opaca no quadrante 0 do atlas. O resultado fica em g_kShadowFrame.

#include "ShadowFrame.hpp"

struct IDirect3DTexture9;

namespace ShadowMaps {

// Cria o atlas, carrega os shaders do mapa e instala o hook em 0x00870C3C. Chamar no kMessage_DeferredInit.
bool Init();

// Atlas e depth-stencil ficam em D3DPOOL_DEFAULT: liberar antes do reset, recriar depois.
void OnDeviceReset(bool abBeforeReset);

// Recarrega os shaders do mapa (mensagem "Shader Loader" tipo 0).
void ReloadShaders();

// Atlas para os passes manuais do efeito de tela (nullptr se não existir).
IDirect3DTexture9* GetAtlasD3D();
// Posição e lado de cada cascata no atlas atual, e o tamanho dele (D55).
const AtlasLayout& GetAtlasLayout();

} // namespace ShadowMaps
