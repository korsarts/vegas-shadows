#!/usr/bin/env python3
# Gera VegasShadows/package/MCM/VegasShadows.json (formato do MCM Extender, modelo do VPAO).
# Uso: tools/gen-mcm.py VegasShadows/package/MCM/VegasShadows.json <versão inteira mínima da DLL>
# Toda chave "$X" usada aqui precisa existir em package/MCM/Translations/VegasShadows.ini (só inglês).
import json, sys
VERSION = int(sys.argv[2])
out = sys.argv[1]

def hdr(t): return {"title": "$" + t, "type": 0, "enable": 1}
def opt(t, typ, gs, ini, default, scale=None, strings=None, suffix=None):
    o = {"title": "$" + t, "type": typ, "enable": 1, "mouse": "$" + t + "Mouse",
         "vars": [{"gameSetting": gs, "configINI": ini, "default": default}]}
    if scale:
        dec, inc, lo, hi = scale
        o["scale"] = {"valueDecimal": dec, "valueIncrement": inc, "valueMin": lo, "valueMax": hi}
    if strings: o["strings"] = ["$" + s for s in strings]
    if suffix: o["suffix"] = suffix
    return o

def page(title, left, right, active=False):
    sm = {"listTitle": "$" + title, "pageTitle": "$" + title, "columns": 2, "enable": 1}
    if active: sm["active"] = 1
    opts = {}
    for i, o in enumerate(left):  opts[str(2 * i + 1)] = o   # coluna da esquerda: chaves ímpares
    for i, o in enumerate(right): opts[str(2 * i + 2)] = o   # coluna da direita: chaves pares
    sm["options"] = opts
    return sm

general = page("PageGeneral", [
    hdr("HeaderShadows"),
    opt("Enable", 5, "iVSEnabled", "General:bEnabled", 1),
    opt("Preset", 1, "iVSPreset", "General:uPreset", 3, strings=["Custom", "Low", "Medium", "High", "Ultra"]),
    opt("Resolution", 2, "iVSCascadeRes", "Shadows:uCascadeResolution", 2048, scale=(0, 1024, 1024, 4096)),
    opt("Distance", 2.5, "fVSDistance", "Shadows:fDistance", 10000, scale=(0, 500, 3000, 30000)),
    opt("FarInterval", 2.5, "iVSFarCascadeInterval", "Shadows:uFarCascadeInterval", 4, scale=(0, 1, 1, 4)),
    opt("MidInterval", 2.5, "iVSMidCascadeInterval", "Shadows:uMidCascadeInterval", 2, scale=(0, 1, 1, 2)),
    opt("StaticCache", 5, "iVSStaticCache", "Shadows:bStaticCache", 0),
], [
    hdr("HeaderLook"),
    opt("Darkness", 2.5, "fVSDarkness", "Shadows:fDarkness", 0.6, scale=(2, 0.05, 0, 1)),
    opt("SkyTint", 2.5, "fVSSkyTint", "Shadows:fSkyTint", 0.5, scale=(2, 0.05, 0, 1)),
    opt("BackFace", 1, "iVSBackFace", "Shadows:uBackFace", 2, strings=["BackFaceMap", "BackFaceLit", "BackFaceShadow"]),
], active=True)

casters = page("PageCasters", [
    hdr("HeaderObjects"),
    opt("Actors", 1, "iVSActorShadows", "Shadows:uActorShadows", 3, strings=["None", "ActorsNPCs", "ActorsPlayer", "Both"]),
    opt("Trees", 1, "iVSTreeShadows", "Shadows:uTreeShadows", 3, strings=["None", "TreesTrunks", "TreesLeaves", "Both"]),
    opt("MinRadius", 2.5, "fVSMinRadiusTexels", "Shadows:fMinRadiusTexels", 2, scale=(1, 0.5, 0.5, 10)),
    opt("MidMinRadius", 2.5, "fVSMidMinRadiusTexels", "Shadows:fMidMinRadiusTexels", 4, scale=(1, 0.5, 1, 20)),
    opt("FarMinRadius", 2.5, "fVSFarMinRadiusTexels", "Shadows:fFarMinRadiusTexels", 30, scale=(0, 5, 5, 100)),
    opt("ActorMinRadius", 2.5, "fVSActorMinRadiusTexels", "Shadows:fActorMinRadiusTexels", 3, scale=(1, 0.5, 0, 20)),
], [
    hdr("HeaderTerrain"),
    opt("TerrainCascades", 2, "iVSTerrainCascades", "Shadows:uTerrainCascades", 4, scale=(0, 1, 0, 4)),
    opt("LodTerrain", 2, "iVSLodTerrain", "Shadows:uLodTerrainCascades", 4, scale=(0, 1, 0, 4)),
    opt("LodObjects", 2, "iVSLodObjects", "Shadows:uLodObjectCascades", 4, scale=(0, 1, 0, 4)),
])

advanced = page("PageAdvanced", [
    hdr("HeaderCascades"),
    opt("NearCascade", 2.5, "fVSNearCascade", "Shadows:fNearCascade", 1000, scale=(0, 100, 0, 3000)),
    opt("Lambda", 2.5, "fVSCascadeLambda", "Shadows:fCascadeLambda", 0.5, scale=(2, 0.05, 0, 1)),
    opt("CascadeCenter", 1, "iVSCascadeCenter", "Shadows:uCascadeCenter", 1, strings=["CenterAhead", "CenterCamera"]),
    opt("Handover", 2.5, "fVSHandoverBlend", "Shadows:fHandoverBlend", 70, scale=(0, 10, 0, 500)),
    opt("BlurSharpness", 2.5, "fVSBlurSharpness", "Shadows:fBlurSharpness", 40, scale=(0, 5, 0, 200)),
    hdr("HeaderSun"),
    opt("Temporal", 2.5, "fVSTemporal", "Shadows:fTemporal", 0.9, scale=(2, 0.05, 0, 0.95)),
    opt("QuantizeSun", 5, "iVSQuantizeSun", "Shadows:bQuantizeSun", 0),
    opt("SunStep", 2.5, "fVSSunStep", "Shadows:fSunStep", 15, scale=(0, 1, 1, 45)),
    opt("SunGlide", 2.5, "fVSSunGlide", "Shadows:fSunGlide", 3, scale=(1, 0.5, 0, 10)),
], [
    hdr("HeaderBias"),
    opt("DepthBias", 2.5, "fVSDepthBias", "Bias:fDepthBias", 0.0002, scale=(4, 0.0001, 0, 0.002)),
    opt("NormalOffset", 2.5, "fVSNormalOffset", "Bias:fNormalOffset", 2.5, scale=(2, 0.25, 0, 10)),
    opt("SlopeBias", 2.5, "fVSSlopeBias", "Bias:fSlopeBias", 3, scale=(1, 0.5, 0, 10)),
    opt("SlopeMin", 2.5, "fVSSlopeMin", "Bias:fSlopeMin", 1, scale=(2, 0.05, 0, 1)),
    opt("SlopeMode", 1, "iVSSlopeMode", "Bias:uSlopeMode", 1, strings=["SlopeOneMinusNdotL", "SlopeSin"]),
])

debug = page("PageDebug", [
    hdr("HeaderDebug"),
    opt("DebugMode", 1, "iVSDebugMode", "Debug:uDebugMode", 0,
        strings=["DbgOff", "DbgDepth", "DbgGrid", "DbgBlend", "DbgAtlas", "DbgRawMask", "DbgMask", "DbgCascades",
                 "DbgEngineInput", "DbgNdotL", "DbgCascadesOnly", "DbgTemporal"]),
], [
    hdr("HeaderLog"),
    opt("FrameStats", 5, "iVSFrameStats", "Debug:bFrameStats", 1),
])

doc = {
    "modName": "VegasShadows",
    "displayName": "$modDisplayName",
    "description": "$modDescription",
    "saveFile": "../NVSE/Plugins/VegasShadows.ini",
    "minMCMVersion": 1.00,
    "minModVersion": 1.00,
    "requirements": [{"type": "dll", "file": "Vegas Shadows", "version": VERSION}],
    "submenus": {"0": general, "1": casters, "2": advanced, "3": debug},
}
with open(out, "w", encoding="utf-8", newline="\r\n") as f:
    json.dump(doc, f, indent="\t", ensure_ascii=False)
    f.write("\n")
