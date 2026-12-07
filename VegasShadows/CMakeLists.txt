cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0091 NEW)
cmake_policy(SET CMP0141 NEW)
project(VegasShadows CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(EXT  "${CMAKE_CURRENT_SOURCE_DIR}/external")
set(D3DX "${ROOT}/third_party/d3dx/build/native")
if(NOT EXISTS "${D3DX}/include/d3dx9math.h")
  message(FATAL_ERROR "Rode tools/fetch-deps.sh antes (falta o D3DX).")
endif()

# Árvore única de headers do jogo: a do VPAO (superconjunto da do DR). Do DR ficam só
# shared/ (SafeWrite, DebugLog) e nvse/. Ver external/README.md.
set(GAME "${EXT}/vpao/internal")

# Opções comuns a todos os alvos nativos do jogo (mesmas do DR/VPAO).
function(vs_game_target tgt)
  target_compile_options(${tgt} PRIVATE /std:c++latest /utf-8 /Gy
    "$<$<CONFIG:Release,RelWithDebInfo>:/O2;/Oi>"
    "/FI${EXT}/vpao/Defines.hpp")
  target_compile_definitions(${tgt} PRIVATE
    WIN32 _WINDOWS _USRDLL GAME RUNTIME RUNTIME_VERSION=0x040020D0
    WIN32_LEAN_AND_MEAN NOMINMAX
    "$<$<CONFIG:Release,RelWithDebInfo>:NDEBUG>")
  target_include_directories(${tgt} PRIVATE
    "${EXT}/dr" "${EXT}/dr/shared" "${EXT}/dr/nvse"
    "${GAME}" "${GAME}/Game"
    "${D3DX}/include" "${VS_CASEFIX_DIR}")
  target_link_options(${tgt} PRIVATE /DEBUG "$<$<CONFIG:Release,RelWithDebInfo>:/OPT:REF;/OPT:ICF>")
endfunction()

# .cpp da árvore do jogo, na lista do VanillaPlusAO.vcxproj, menos:
#  - ImageSpaceShader.cpp: caminho "VPAO\\" fixo; o nosso carregador está em src/ImageSpaceShaderEx.hpp;
#  - BSShaderAccumulator.cpp (precisaria do patch __restrict) e ShadowScene*.cpp: entram quando forem usados.
set(GAME_SOURCES
  Game/Bethesda/BSMemory.cpp Game/Bethesda/BSRenderedTexture.cpp Game/Bethesda/BSRenderState.cpp
  Game/Bethesda/BSShader.cpp Game/Bethesda/BSShaderManager.cpp Game/Bethesda/BSTextureManager.cpp
  Game/Bethesda/ImageSpaceEffect.cpp Game/Bethesda/ImageSpaceManager.cpp
  Game/Bethesda/ImageSpaceShaderParam.cpp Game/Bethesda/ImageSpaceTexture.cpp Game/Bethesda/TESMain.cpp
  Game/Gamebryo/NiAVObject.cpp Game/Gamebryo/NiD3DTextureStage.cpp Game/Gamebryo/NiDX9Renderer.cpp
  Game/Gamebryo/NiDX9TextureData.cpp Game/Gamebryo/NiFixedString.cpp Game/Gamebryo/NiGlobalStringTable.cpp
  Game/Gamebryo/NiMatrix3.cpp Game/Gamebryo/NiMemManager.cpp Game/Gamebryo/NiMemObject.cpp
  Game/Gamebryo/NiMemory.cpp Game/Gamebryo/NiObject.cpp Game/Gamebryo/NiObjectNET.cpp
  Game/Gamebryo/NiPoint3.cpp Game/Gamebryo/NiPoint4.cpp Game/Gamebryo/NiRefObject.cpp
  Game/Gamebryo/NiRenderer.cpp Game/Gamebryo/NiTexture.cpp
  Misc/BSD3DTexture.cpp)
list(TRANSFORM GAME_SOURCES PREPEND "${GAME}/")

add_library(VegasShadows SHARED
  src/Main.cpp
  src/Settings.cpp
  src/ApplyEffect.cpp
  src/ShadowMaps.cpp
  src/Sun.cpp
  src/Cascades.cpp
  src/CasterWalk.cpp
  src/CasterDraw.cpp
  src/PlayerBody.cpp
  src/FullscreenPass.cpp
  src/FrameStats.cpp
  src/GpuTimer.cpp
  src/StaticProbe.cpp
  src/StaticCache.cpp
  src/StackGuard.cpp
  ${GAME_SOURCES}
  "${EXT}/dr/shared/Utils/DebugLog.cpp"
  "${EXT}/dr/shared/SafeWrite/SafeWrite.cpp")
vs_game_target(VegasShadows)
target_include_directories(VegasShadows PRIVATE src)
target_link_libraries(VegasShadows PRIVATE d3d9 dxguid version user32
  "${D3DX}/release/lib/x86/d3dx9.lib")

# Teste: -DVS_TEST_MIN_DR=999 gera uma DLL que recusa o DR instalado (MessageBox + return false).
set(VS_TEST_MIN_DR "" CACHE STRING "Versão mínima do DR forçada (só para teste)")
if(VS_TEST_MIN_DR)
  target_compile_definitions(VegasShadows PRIVATE VS_TEST_MIN_DR=${VS_TEST_MIN_DR})
  message(WARNING "Build de TESTE: Depth Resolve mínimo = ${VS_TEST_MIN_DR}")
endif()

# DLL falsa chamada VegasShaders.dll, só para testar a detecção de conflito.
# tests/ não é versionado: num clone do repositório o alvo simplesmente não existe.
option(VS_BUILD_TESTS "Gerar as DLLs de teste" ON)
if(VS_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fake_vs/FakeVS.cpp")
  add_library(fake_vs SHARED tests/fake_vs/FakeVS.cpp)
  vs_game_target(fake_vs)
  set_target_properties(fake_vs PROPERTIES OUTPUT_NAME VegasShaders)
endif()

# Shaders: HLSL -> fxc (Wine, tools/fxc.sh) -> build/vs/shaders/IS<nome>.vso|.pso.
# O deploy copia para Shaders/Loose/VegasShadows/, de onde o Shader Loader carrega.
set(VS_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(VS_SHADERS VSMask VSTemporal VSBlur VSApply VSShadowMap VSShadowMapAlpha VSShadowMapSkinned VSShadowMapLeaf VSShadowMapLodLand VSCacheCopy)
set(VS_SHADER_OUTPUTS "")
file(GLOB VS_SHADER_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/src/Shaders/*.hlsli")
foreach(name IN LISTS VS_SHADERS)
  set(src "${CMAKE_CURRENT_SOURCE_DIR}/src/Shaders/${name}.hlsl")
  foreach(stage IN ITEMS vs ps)
    string(TOUPPER "${stage}" STAGE)
    set(out "${VS_SHADER_DIR}/IS${name}.${stage}o")
    add_custom_command(OUTPUT "${out}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${VS_SHADER_DIR}"
      COMMAND "${ROOT}/tools/fxc.sh" /T ${stage}_3_0 /E Main /D${STAGE} /O3 /Fo "${out}" "${src}"
      DEPENDS "${src}" ${VS_SHADER_INCLUDES} "${ROOT}/tools/fxc.sh"
      COMMENT "fxc ${name} (${stage}_3_0)"
      VERBATIM)
    list(APPEND VS_SHADER_OUTPUTS "${out}")
  endforeach()
endforeach()
add_custom_target(vs_shaders ALL DEPENDS ${VS_SHADER_OUTPUTS})
add_dependencies(VegasShadows vs_shaders)
