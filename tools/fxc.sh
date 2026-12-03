#!/usr/bin/env bash
# Roda o fxcw.exe (fxc mínimo) no Wine com o d3dcompiler_47.dll nativo da Microsoft.
# Mesma linha de comando do fxc; caminhos podem ser Unix (convertidos com winepath).
#   tools/fxc.sh /T ps_3_0 /E Main /DPS /Fo out.pso shader.hlsl
#   tools/fxc.sh /dumpbin out.pso
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="$ROOT/tools/bin"
D3DCOMPILER_DLL="${D3DCOMPILER_DLL:-$HOME/.local/share/lutris/runtime/d3d_extras/v2/x32/d3dcompiler_47.dll}"
export WINEPREFIX="${VS_WINEPREFIX:-$HOME/.local/share/vegasshadows-wine}"
export WINEDLLOVERRIDES="d3dcompiler_47=n"
export WINEDEBUG="${WINEDEBUG:--all}"

if [ ! -x "$BIN/fxcw.exe" ] && [ ! -f "$BIN/fxcw.exe" ]; then
  cmake -G Ninja -S "$ROOT/tools/fxcw" -B "$ROOT/build/fxcw" \
        --toolchain "$ROOT/VegasShadows/cmake/clang-cl-xwin.cmake" >/dev/null
  ninja -C "$ROOT/build/fxcw" >/dev/null
  mkdir -p "$BIN"; cp "$ROOT/build/fxcw/fxcw.exe" "$BIN/"
fi
if [ ! -f "$BIN/d3dcompiler_47.dll" ]; then
  [ -f "$D3DCOMPILER_DLL" ] || { echo "d3dcompiler_47.dll x86 nativo não encontrado; defina D3DCOMPILER_DLL" >&2; exit 1; }
  cp "$D3DCOMPILER_DLL" "$BIN/"
fi

# Prefixo Wine próprio, criado sem Mono/Gecko (senão o wineboot fica esperando uma janela).
if [ ! -f "$WINEPREFIX/system.reg" ]; then
  WINEDLLOVERRIDES="mscoree,mshtml=" wineboot -i >/dev/null 2>&1
  wineserver -w
fi

# Converte para caminho Windows: o valor de /Fo /Fc /dumpbin e o arquivo de entrada.
# Opções (/T, /E, /DX, /O3...) e os valores de /T /E /D passam sem mudança.
towin() { winepath -w "$(realpath -m "$1")"; }
args=(); prev=""
for a in "$@"; do
  case "$prev" in
    /Fo|/Fc|/dumpbin) a="$(towin "$a")" ;;
    /T|/E|/D) ;;
    *) if [[ "$a" =~ ^/[A-Za-z][A-Za-z0-9_=]*$ && ! -e "$a" ]]; then :; else a="$(towin "$a")"; fi ;;
  esac
  args+=("$a"); prev="$a"
done
exec wine "$BIN/fxcw.exe" "${args[@]}"
