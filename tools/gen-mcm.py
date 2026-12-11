#!/usr/bin/env python3
# Gera VegasShadows/package/MCM/VegasShadows.json (formato do MCM Extender, modelo do VPAO).
# Uso: tools/gen-mcm.py VegasShadows/package/MCM/VegasShadows.json <versão inteira mínima da DLL>
# Toda chave "$X" usada aqui precisa existir em package/MCM/Translations/VegasShadows.ini (só inglês).
# Limite do MCM Extender: no máximo 36 opções por página (MenuReset.gek: SetMCMFloatMass 1 1 36).
import json, sys
VERSION = int(sys.argv[2])
out = sys.argv[1]

def hdr(t): return {"title": "$" + t, "type": 0, "enable": 1}
def text(t, indent=0, literal=False):
    # Linha de texto (tipo 0). Título sem "$" é mostrado literal pelo MCM Extender.
    o = {"title": t if literal else "$" + t, "type": 0, "enable": 1}
    if indent: o["indent"] = indent
    return o
def opt(t, typ, gs, ini, default, scale=None, strings=None, suffix=None):
    o = {"title": "$" + t, "type": typ, "enable": 1, "mouse": "$" + t + "Mouse",
         "vars": [{"gameSetting": gs, "configINI": ini, "default": default}]}
    if scale:
        dec, inc, lo, hi = scale
        o["scale"] = {"valueDecimal": dec, "valueIncrement": inc, "valueMin": lo, "valueMax": hi}
    if strings: o["strings"] = ["$" + s for s in strings]
    if suffix: o["suffix"] = suffix
    return o

def submenu(title, columns, opts, active):
    sm = {"listTitle": "$" + title, "pageTitle": "$" + title, "columns": columns, "enable": 1}
    if active: sm["active"] = 1
    sm["options"] = opts
    assert len(opts) <= 36, f"{title}: {len(opts)} opções (máximo 36)"
    return sm

def page(title, left, right, active=False):
    opts = {}
    for i, o in enumerate(left):  opts[str(2 * i + 1)] = o   # coluna da esquerda: chaves ímpares
    for i, o in enumerate(right): opts[str(2 * i + 2)] = o   # coluna da direita: chaves pares
    assert max(map(int, opts)) <= 36, f"{title}: chave {max(map(int, opts))} (máximo 36, 18 linhas por coluna)"
    return submenu(title, 2, opts, active)

def page1(title, rows, active=False):
    # Uma coluna: chaves 1..N em sequência.
    return submenu(title, 1, {str(i + 1): o for i, o in enumerate(rows)}, active)

# Guarda de largura: o MCM corta na lateral título, valor ou texto longo demais (visto no jogo em 0.3.7: About,
# Cascades e Objects). Limites tirados dos MCMs instalados que aparecem inteiros. Também falha se faltar tradução.
import os, re
TRANSLATIONS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "VegasShadows", "package", "MCM",
                            "Translations", "VegasShadows.ini")
# "line": título + maior valor de lista (dividem a mesma linha). Em 2 colunas, "Surfaces Facing Away" + "Shadow map"
# (30) aparece inteiro e "Far Cascades Center" + "Ahead of the Camera" (38) sai cortado.
LIMITS = {2: {"title": 20, "line": 30, "text": 32}, 1: {"title": 30, "line": 56, "text": 36}}
def check_widths(pages):
    tr = {}
    for line in open(TRANSLATIONS, encoding="utf-8"):
        m = re.match(r"(\$[^=]+)=(.*)", line.rstrip("\r\n"))
        if m: tr[m.group(1)] = m.group(2)
    def get(k):
        if not k.startswith("$"): return k
        assert k in tr, f"falta a tradução {k}"
        return tr[k]
    errors = []
    for p in pages:
        lim = LIMITS[p["columns"]]
        get(p["listTitle"])
        for o in p["options"].values():
            t = get(o["title"])
            if "mouse" in o: get(o["mouse"])
            kind = "text" if o["type"] == 0 else "title"
            if len(t) > lim[kind]: errors.append(f"{p['listTitle']}: {kind} '{t}' ({len(t)} > {lim[kind]})")
            v = max((get(s) for s in o.get("strings", [])), key=len, default="")
            if kind == "title" and len(t) + len(v) > lim["line"]:
                errors.append(f"{p['listTitle']}: '{t}' + '{v}' ({len(t) + len(v)} > {lim['line']})")
    assert not errors, "largura no MCM:\n  " + "\n  ".join(errors)

version_str = f"Version {VERSION // 10000}.{VERSION // 100 % 100}.{VERSION % 100}"

about = page1("PageAbout", [
    text("AboutDesc1"),
    text("AboutDesc2"),
    text("AboutDesc3"),
    text(version_str, literal=True),
    hdr("HeaderRequirements"),
    text("AboutReqNVSE", indent=1),
    text("AboutReqDR", indent=1),
    text("AboutReqLodFix", indent=1),
    text("AboutReqShaderLoader", indent=1),
    hdr("HeaderCredits"),
    text("AboutCredits1", indent=1),
    text("AboutCredits2", indent=1),
    text("AboutCredits3", indent=1),
], active=True)

general = page("PageGeneral", [
    hdr("HeaderShadows"),
    opt("Enable", 5, "iVSEnabled", "General:bEnabled", 1),
    opt("Preset", 1, "iVSPreset", "General:uPreset", 3, strings=["Custom", "Low", "Medium", "High", "Ultra"]),
], [
    hdr("HeaderQuality"),
    opt("Distance", 2.5, "fVSDistance", "Shadows:fDistance", 30000, scale=(0, 500, 3000, 30000)),
    opt("StaticCache", 5, "iVSStaticCache", "Shadows:bStaticCache", 0),
])

# Onde as cascatas terminam (uma coluna: o valor "Ahead of the Camera" não cabe em meia tela).
cascades = page1("PageCascades", [
    hdr("HeaderCascadeRange"),
    opt("NearCascade", 2.5, "fVSNearCascade", "Shadows:fNearCascade", 1000, scale=(0, 100, 0, 3000)),
    opt("Cascade1End", 2.5, "fVSCascade1End", "Shadows:fCascade1End", 0, scale=(0, 250, 0, 30000)),
    opt("Cascade2End", 2.5, "fVSCascade2End", "Shadows:fCascade2End", 0, scale=(0, 250, 0, 30000)),
    opt("Lambda", 2.5, "fVSCascadeLambda", "Shadows:fCascadeLambda", 1, scale=(2, 0.05, 0, 1)),
    opt("CascadeCenter", 1, "iVSCascadeCenter", "Shadows:uCascadeCenter", 1, strings=["CenterAhead", "CenterCamera"]),
    opt("Handover", 2.5, "fVSHandoverBlend", "Shadows:fHandoverBlend", 70, scale=(0, 10, 0, 500)),
    hdr("HeaderCasterCulling"),
    opt("CasterCulling", 5, "iVSCasterCulling", "Shadows:bCasterCulling", 1),
    opt("CasterMargin", 2.5, "fVSCasterMargin", "Shadows:fCasterMargin", 10, scale=(0, 1, 0, 30)),
])

# Um valor por cascata (v0.3 passo 2, D55): resolução, intervalo, tamanho mínimo e escuridão.
min_radius = [(2, (1, 0.5, 0.5, 10)), (4, (1, 0.5, 1, 20)), (30, (0, 5, 5, 100)), (30, (0, 5, 5, 100))]
percascade = page("PagePerCascade", [
    hdr("HeaderResolution"),
] + [opt(f"Resolution{i}", 2, f"iVSCascadeRes{i}", f"Shadows:uCascadeResolution{i}", d, scale=(0, 1024, 1024, 4096))
     for i, d in enumerate((4096, 2048, 1024, 1024))] + [
    hdr("HeaderIntervals"),
] + [opt(f"Interval{i}", 2.5, f"iVSInterval{i}", f"Shadows:uInterval{i}", d, scale=(0, 1, 1, 4))
     for i, d in ((1, 2), (2, 4), (3, 4))], [
    hdr("HeaderMinSize"),
] + [opt(f"MinRadius{i}", 2.5, f"fVSMinRadius{i}", f"Shadows:fMinRadiusTexels{i}", d, scale=sc)
     for i, (d, sc) in enumerate(min_radius)] + [
    hdr("HeaderDarkness"),
] + [opt(f"CascadeDarkness{i}", 2.5, f"fVSCascadeDarkness{i}", f"Shadows:fCascadeDarkness{i}", 1, scale=(2, 0.05, 0, 1))
     for i in range(4)])

# Por tipo de objeto (v0.3 passo 3, D56, D57): cabeçalho do tipo, liga/desliga, última cascata (0-3, sempre a partir
# da 0) e multiplicador do tamanho mínimo (terreno e LOD de terreno sem ele). Títulos curtos: o tipo está no cabeçalho.
# Estáticos, dinâmicos e atores param na cascata 1 no High (D81).
LAST_CASCADE_1 = {"Static", "Dynamic", "Npc", "Player"}
def type_opts(t, scale_default=1, scale=True):
    last = 1 if t in LAST_CASCADE_1 else 3
    o = [hdr(f"Header{t}"),
         opt(f"{t}Shadows", 5, f"iVS{t}Shadows", f"Objects:b{t}Shadows", 1),
         opt(f"{t}LastCascade", 2, f"iVS{t}LastCascade", f"Objects:u{t}LastCascade", last, scale=(0, 1, 0, 3))]
    if scale:
        o.append(opt(f"{t}MinRadiusScale", 2.5, f"fVS{t}MinRadiusScale", f"Objects:f{t}MinRadiusScale", scale_default,
                     scale=(2, 0.05, 0, 5)))
    return o
objects = page("PageObjects",
    type_opts("Static") + type_opts("Dynamic") + type_opts("LodObject"),
    type_opts("Trunk") + type_opts("Leaf") + type_opts("Land", scale=False) + type_opts("LodLand", scale=False))

# Atores numa coluna: os valores de corpo e pose de 1ª pessoa são longos para meia tela.
actors = page1("PageActors", type_opts("Npc", 0.1) + type_opts("Player", 0.1) + [
    hdr("HeaderFirstPerson"),
    opt("FirstPersonBody", 1, "iVSFirstPersonBody", "Objects:uFirstPersonBody", 7,
        strings=["BodyNone", "BodyHead", "BodyArms", "BodyHeadArms", "BodyWeapon", "BodyHeadWeapon", "BodyArmsWeapon",
                 "BodyAll"]),
    opt("FirstPersonPose", 1, "iVSFirstPersonPose", "Objects:uFirstPersonPose", 1,
        strings=["PoseThird", "PoseCamera"]),
])

appearance = page("PageAppearance", [
    hdr("HeaderLook"),
    opt("Darkness", 2.5, "fVSDarkness", "Shadows:fDarkness", 0.6, scale=(2, 0.05, 0, 1)),
    opt("SkyTint", 2.5, "fVSSkyTint", "Shadows:fSkyTint", 0.5, scale=(2, 0.05, 0, 1)),
    opt("BackFace", 1, "iVSBackFace", "Shadows:uBackFace", 2, strings=["BackFaceMap", "BackFaceLit", "BackFaceShadow"]),
], [
    hdr("HeaderFiltering"),
    opt("BlurSharpness", 2.5, "fVSBlurSharpness", "Shadows:fBlurSharpness", 40, scale=(0, 5, 0, 200)),
    opt("SoftShadows", 5, "iVSSoftShadows", "Shadows:bSoftShadows", 1),
    opt("PenumbraAngle", 2.5, "fVSPenumbraAngle", "Shadows:fPenumbraAngle", 0.53, scale=(2, 0.05, 0, 5)),
    opt("PenumbraMaxPx", 2.5, "fVSPenumbraMaxPx", "Shadows:fPenumbraMaxPx", 48, scale=(0, 1, 4, 64)),
    opt("PenumbraMinPx", 2.5, "fVSPenumbraMinPx", "Shadows:fPenumbraMinPx", 1.5, scale=(1, 0.1, 0.5, 4)),
    opt("BlurDilTaps", 2.5, "iVSBlurDilTaps", "Shadows:uBlurDilTaps", 8, scale=(0, 1, 2, 16)),
    opt("BlurDilCurve", 2.5, "fVSBlurDilCurve", "Shadows:fBlurDilCurve", 1, scale=(1, 0.1, 1, 3)),
    opt("BlurGaussTaps", 2.5, "iVSBlurGaussTaps", "Shadows:uBlurGaussTaps", 6, scale=(0, 1, 2, 12)),
    opt("BlurDepthTol", 2.5, "fVSBlurDepthTol", "Shadows:fBlurDepthTol", 0.001, scale=(3, 0.001, 0, 0.05)),
    opt("Temporal", 2.5, "fVSTemporal", "Shadows:fTemporal", 0.9, scale=(2, 0.05, 0, 0.95)),
])

sunbias = page("PageSunBias", [
    hdr("HeaderSun"),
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
                 "DbgEngineInput", "DbgNdotL", "DbgCascadesOnly", "DbgTemporal", "DbgPenumbra"]),
], [
    hdr("HeaderLog"),
    opt("FrameStats", 5, "iVSFrameStats", "Debug:bFrameStats", 0),
])

pages = [about, general, cascades, percascade, objects, actors, appearance, sunbias, debug]
check_widths(pages)
doc = {
    "modName": "VegasShadows",
    "displayName": "$modDisplayName",
    "description": "$modDescription",
    "saveFile": "../NVSE/Plugins/VegasShadows.ini",
    "minMCMVersion": 1.00,
    "minModVersion": 1.00,
    "requirements": [{"type": "dll", "file": "Vegas Shadows", "version": VERSION}],
    "submenus": {str(i): p for i, p in enumerate(pages)},
}
with open(out, "w", encoding="utf-8", newline="\r\n") as f:
    json.dump(doc, f, indent="\t", ensure_ascii=False)
    f.write("\n")
