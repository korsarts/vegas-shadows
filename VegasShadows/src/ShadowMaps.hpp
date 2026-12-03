#pragma once
// Atlas das cascatas e hook de entrada por frame.
// Fase 1: o atlas é só limpo (nenhum caster), para validar o hook, o save/restore de estado,
// a trava de 1×/frame e o reset do device sem mudar a imagem do jogo.

namespace ShadowMaps {

// Cria o atlas e instala o hook em 0x00870C3C. Chamar no kMessage_DeferredInit.
bool Init();

// Atlas e depth-stencil ficam em D3DPOOL_DEFAULT: liberar antes do reset, recriar depois.
void OnDeviceReset(bool abBeforeReset);

} // namespace ShadowMaps
