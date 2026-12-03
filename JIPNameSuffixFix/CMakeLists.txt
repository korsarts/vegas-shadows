# JIP Name Suffix Fix: plugin xNVSE separado que corrige a leitura além do fim do nome em
# AppendNameSuffix do JIP LN NVSE 57.30 (decisão D27 no VegasShadows-Progresso.md).
# Build: tools/build.sh jipfix  ->  build/jipfix/JIPNameSuffixFix.dll
cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0091 NEW)
cmake_policy(SET CMP0141 NEW)
project(JIPNameSuffixFix CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(DR "${ROOT}/VegasShadows/external/dr")   # só leitura: DebugLog, SafeWrite e headers do xNVSE

add_library(JIPNameSuffixFix SHARED
  src/Main.cpp
  "${DR}/shared/Utils/DebugLog.cpp"
  "${DR}/shared/SafeWrite/SafeWrite.cpp")
target_compile_options(JIPNameSuffixFix PRIVATE /std:c++latest /utf-8 /Gy
  "$<$<CONFIG:Release,RelWithDebInfo>:/O2;/Oi>"
  "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/Prelude.hpp")
target_compile_definitions(JIPNameSuffixFix PRIVATE
  WIN32 _WINDOWS _USRDLL RUNTIME RUNTIME_VERSION=0x040020D0 WIN32_LEAN_AND_MEAN NOMINMAX
  "$<$<CONFIG:Release,RelWithDebInfo>:NDEBUG>")
target_include_directories(JIPNameSuffixFix PRIVATE "${DR}" "${DR}/shared" "${DR}/nvse")
target_link_options(JIPNameSuffixFix PRIVATE /DEBUG "$<$<CONFIG:Release,RelWithDebInfo>:/OPT:REF;/OPT:ICF>")
