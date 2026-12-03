#!/usr/bin/env bash
# Configura (se preciso) e compila. Alvos: vs (padrão: VegasShadows), dr (Depth Resolve), fxcw,
# jipfix (JIP Name Suffix Fix).
#   tools/build.sh [vs|dr|fxcw|jipfix] [Release|RelWithDebInfo|Debug]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TC="$ROOT/VegasShadows/cmake/clang-cl-xwin.cmake"
what="${1:-vs}"; cfg="${2:-}"
case "$what" in
  vs)   src="$ROOT/VegasShadows" ;;
  dr)   src="$ROOT/tools/build-dr" ;;
  fxcw) src="$ROOT/tools/fxcw" ;;
  jipfix) src="$ROOT/JIPNameSuffixFix" ;;
  *) echo "alvo desconhecido: $what" >&2; exit 2 ;;
esac
bld="$ROOT/build/$what"
if [ ! -f "$bld/build.ninja" ] || [ -n "$cfg" ]; then
  cmake -G Ninja -S "$src" -B "$bld" --toolchain "$TC" ${cfg:+-DCMAKE_BUILD_TYPE=$cfg} >/dev/null
fi
ninja -C "$bld"
