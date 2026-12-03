# Toolchain: clang-cl + lld-link + SDK/CRT do xwin -> Windows x86 (i686-pc-windows-msvc).
# Uso: cmake -G Ninja -B build -S <src> --toolchain VegasShadows/cmake/clang-cl-xwin.cmake
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_VERSION 10.0)
set(CMAKE_SYSTEM_PROCESSOR X86)

if(DEFINED ENV{XWIN_ROOT})
  set(XWIN_ROOT "$ENV{XWIN_ROOT}" CACHE PATH "Raiz do xwin splat")
else()
  set(XWIN_ROOT "$ENV{HOME}/.local/share/xwin" CACHE PATH "Raiz do xwin splat")
endif()
if(NOT EXISTS "${XWIN_ROOT}/crt/include")
  message(FATAL_ERROR "xwin não encontrado em ${XWIN_ROOT}. Rode: xwin --accept-license --arch x86 splat --output ${XWIN_ROOT}")
endif()

set(CMAKE_C_COMPILER   clang-cl)
set(CMAKE_CXX_COMPILER clang-cl)
set(CMAKE_LINKER       lld-link)
set(CMAKE_AR           llvm-lib)
set(CMAKE_RC_COMPILER  llvm-rc)
set(CMAKE_MT           llvm-mt)
set(CMAKE_C_COMPILER_TARGET   i686-pc-windows-msvc)
set(CMAKE_CXX_COMPILER_TARGET i686-pc-windows-msvc)

# Teste de compilador sem tentar rodar binários Windows.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(_xw_inc
  "/imsvc${XWIN_ROOT}/crt/include"
  "/imsvc${XWIN_ROOT}/sdk/include/ucrt"
  "/imsvc${XWIN_ROOT}/sdk/include/um"
  "/imsvc${XWIN_ROOT}/sdk/include/shared")
string(JOIN " " _xw_inc_str ${_xw_inc})

# Ruído típico de código MSVC compilado com clang.
set(_quiet "-Wno-microsoft -Wno-ignored-pragma-optimize -Wno-pragma-pack -Wno-unused-command-line-argument -Wno-invalid-offsetof -Wno-nonportable-include-path -Wno-ignored-attributes -Wno-unknown-pragmas -Wno-deprecated-declarations -Wno-language-extension-token -Wno-gnu-anonymous-struct -Wno-nested-anon-types -Wno-delayed-template-parsing-in-cxx20 -Wno-new-returns-null -Wno-ignored-pragmas")

# Compatibilidade com o MSVC exigida pelo código do DR/VPAO:
#  /Zc:twoPhase-            templates com membros inexistentes ainda não instanciados (BSString.hpp)
#  -Wno-invalid-token-paste macro NiNewRTTI faz "Classe##::" (o MSVC aceita)
set(_mscompat "/Zc:twoPhase- -Wno-invalid-token-paste")

set(CMAKE_C_FLAGS_INIT   "${_xw_inc_str} /arch:SSE2 ${_quiet}")
set(CMAKE_CXX_FLAGS_INIT "${_xw_inc_str} /arch:SSE2 /EHsc ${_quiet} ${_mscompat}")

# Pasta com headers de encaminhamento para includes com caixa diferente do arquivo.
set(VS_CASEFIX_DIR "${CMAKE_CURRENT_LIST_DIR}/casefix")
set(CMAKE_RC_FLAGS_INIT  "${_xw_inc_str}")

set(_xw_lib
  "/libpath:${XWIN_ROOT}/crt/lib/x86"
  "/libpath:${XWIN_ROOT}/sdk/lib/ucrt/x86"
  "/libpath:${XWIN_ROOT}/sdk/lib/um/x86")
string(JOIN " " _xw_lib_str ${_xw_lib})
foreach(t EXE SHARED MODULE)
  set(CMAKE_${t}_LINKER_FLAGS_INIT "${_xw_lib_str} /manifest:no")
endforeach()

# /MD (CRT em DLL), igual ao DR e ao VPAO.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
# PDB sempre (o CrashLogger usa); /Z7 embute no .obj e o lld-link gera o .pdb.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "Embedded")

set(CMAKE_FIND_ROOT_PATH "${XWIN_ROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
