#!/usr/bin/env bash
# Baixa as dependências fixadas em third_party/ (fora do git).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TP="$ROOT/third_party"
mkdir -p "$TP"

clone_pinned() { # url dir commit
  if [ ! -d "$TP/$2/.git" ]; then git clone -q "$1" "$TP/$2"; fi
  git -C "$TP/$2" fetch -q origin
  git -C "$TP/$2" checkout -q "$3"
  echo "$2 @ $(git -C "$TP/$2" rev-parse --short HEAD)"
}
clone_pinned https://github.com/pr0bability/fnv-depth-resolve     fnv-depth-resolve     2140d27
clone_pinned https://github.com/pr0bability/fnv-vanilla-plus-ao   fnv-vanilla-plus-ao   b1e4a88
# Vegas Shaders: só referência para portar a lógica da sombra (D1); não entra no build.
clone_pinned https://github.com/adeesababa/VegasShaders            VegasShaders          4d06d96

# Patches mínimos de compatibilidade com clang-cl no clone do DR (só para tools/build-dr).
git -C "$TP/fnv-depth-resolve" checkout -q -- .
for p in "$ROOT"/tools/build-dr/patches/*.patch; do
  [ -e "$p" ] || continue
  git -C "$TP/fnv-depth-resolve" apply "$p"
  echo "patch aplicado: $(basename "$p")"
done

D3DX_VER=9.29.952.8
D3DX_DIR="$TP/d3dx"
if [ ! -f "$D3DX_DIR/.ok" ]; then
  tmp="$(mktemp -d)"
  curl -fsSL -o "$tmp/d3dx.nupkg" "https://www.nuget.org/api/v2/package/Microsoft.DXSDK.D3DX/$D3DX_VER"
  rm -rf "$D3DX_DIR"; mkdir -p "$D3DX_DIR"
  (cd "$D3DX_DIR" && 7z x -y -bso0 "$tmp/d3dx.nupkg" 'build/native/*')
  rm -rf "$tmp"; touch "$D3DX_DIR/.ok"
fi
echo "d3dx $D3DX_VER -> $D3DX_DIR/build/native"
