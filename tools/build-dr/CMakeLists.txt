# Recompila o Depth Resolve (third_party/fnv-depth-resolve @2140d27) com clang-cl/xwin,
# como validação da toolchain. Espelha DepthResolve.vcxproj (Release|Win32) sem alterar o fonte.
cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0091 NEW)
cmake_policy(SET CMP0141 NEW)
project(DepthResolveRebuild CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(DR   "${ROOT}/third_party/fnv-depth-resolve")
set(D3DX "${ROOT}/third_party/d3dx/build/native")
if(NOT EXISTS "${DR}/DepthResolve/main.cpp")
  message(FATAL_ERROR "Rode tools/fetch-deps.sh antes.")
endif()

file(GLOB_RECURSE DR_SRC CONFIGURE_DEPENDS
  "${DR}/DepthResolve/*.cpp" "${DR}/shared/*.cpp")

add_library(DepthResolve SHARED ${DR_SRC})
target_compile_features(DepthResolve PRIVATE cxx_std_23)
target_compile_options(DepthResolve PRIVATE /std:c++latest /O2 /Oi /Gy
  "/FIshared/Defines.hpp")   # o vcxproj usa "shared/defines.hpp" (caixa errada no Linux)
target_compile_definitions(DepthResolve PRIVATE
  WIN32 NDEBUG _WINDOWS _USRDLL GAME NVSE_PLUGIN_EXAMPLE_EXPORTS
  RUNTIME_VERSION=0x040020D0 RUNTIME WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(DepthResolve PRIVATE
  "${DR}/DepthResolve" "${DR}" "${DR}/nvse" "${DR}/nvse/nvse"
  "${DR}/DepthResolve/internal" "${DR}/DepthResolve/internal/Game"
  "${DR}/external" "${DR}/external/nvapi" "${D3DX}/include"
  "${VS_CASEFIX_DIR}")
target_link_options(DepthResolve PRIVATE /DEBUG /OPT:REF /OPT:ICF)
target_link_libraries(DepthResolve PRIVATE
  d3d9 dxguid version
  "${DR}/external/nvapi/x86/nvapi.lib"
  "${D3DX}/release/lib/x86/d3dx9.lib")
