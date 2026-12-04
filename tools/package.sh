#!/usr/bin/env bash
# Monta o zip de release do Vegas Shadows a partir do build (build/vs) e de VegasShadows/package/.
#   tools/package.sh  -> build/package/VegasShadows-<versão>.zip e VegasShadows-<versão>-pdb.zip
# A versão vem de VegasShadows/src/Version.hpp; o JSON do MCM tem que pedir a mesma versão inteira.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${VS_BUILD_DIR:-$ROOT/build/vs}"
PKG="$ROOT/VegasShadows/package"
OUT="$ROOT/build/package"
STAGE="$OUT/stage"

VER_HPP="$ROOT/VegasShadows/src/Version.hpp"
VERSION="$(sed -n 's/^#define VEGAS_SHADOWS_VERSION_STR *"\(.*\)"/\1/p' "$VER_HPP")"
VERSION_INT="$(sed -n 's/^#define VEGAS_SHADOWS_VERSION  *\([0-9]*\)$/\1/p' "$VER_HPP")"
[ -n "$VERSION" ] && [ -n "$VERSION_INT" ] || { echo "versão não encontrada em $VER_HPP" >&2; exit 1; }

MCM_VER="$(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print([r["version"] for r in d["requirements"] if r["type"]=="dll"][0])' "$PKG/MCM/VegasShadows.json")"
[ "$MCM_VER" = "$VERSION_INT" ] || { echo "MCM pede a versão $MCM_VER, a DLL é $VERSION_INT (rode tools/gen-mcm.py)" >&2; exit 1; }
grep -q "<Version>$VERSION</Version>" "$PKG/fomod/info.xml" || { echo "fomod/info.xml não está na versão $VERSION" >&2; exit 1; }

for f in VegasShadows.dll VegasShadows.pdb; do
  [ -f "$BUILD/$f" ] || { echo "falta $BUILD/$f (rode tools/build.sh)" >&2; exit 1; }
done
shopt -s nullglob
shaders=("$BUILD"/shaders/IS*.vso "$BUILD"/shaders/IS*.pso)
[ ${#shaders[@]} -eq 16 ] || { echo "esperados 16 shaders em $BUILD/shaders, achados ${#shaders[@]}" >&2; exit 1; }

rm -rf "$STAGE"
mkdir -p "$STAGE/NVSE/Plugins" "$STAGE/Shaders/Loose/VegasShadows" "$STAGE/MCM/Translations" "$STAGE/fomod"
cp "$BUILD/VegasShadows.dll" "$PKG/NVSE/Plugins/VegasShadows.ini" "$STAGE/NVSE/Plugins/"
cp "${shaders[@]}" "$STAGE/Shaders/Loose/VegasShadows/"
cp "$PKG/MCM/VegasShadows.json" "$STAGE/MCM/"
cp "$PKG/MCM/Translations/VegasShadows.ini" "$STAGE/MCM/Translations/"
cp "$PKG/fomod/info.xml" "$STAGE/fomod/"
cp "$ROOT/README.md" "$ROOT/LICENSE" "$STAGE/"

ZIP="$OUT/VegasShadows-$VERSION.zip"
PDB_ZIP="$OUT/VegasShadows-$VERSION-pdb.zip"
rm -f "$ZIP" "$PDB_ZIP"
(cd "$STAGE" && zip -qrX "$ZIP" .)
(cd "$BUILD" && zip -qX "$PDB_ZIP" VegasShadows.pdb)
rm -rf "$STAGE"
echo "Pacote: $ZIP"
echo "Símbolos: $PDB_ZIP"
