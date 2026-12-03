// Include forçado (/FI) em todas as unidades: o DebugLog.cpp e o SafeWrite.cpp vendorizados do DR
// esperam o que o Defines.hpp do DR/VPAO inclui, sem os headers de D3D e do jogo.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <cstdio>
#include <share.h>
#include <utility>
#define EXTERN_DLL_EXPORT extern "C" __declspec(dllexport)
