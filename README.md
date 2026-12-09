# Vegas Shadows

Real-time sun and moon shadows for Fallout: New Vegas, as a small xNVSE plugin built on top of
[Depth Resolve](https://github.com/pr0bability/fnv-depth-resolve).

- Shadows from statics, terrain, distant LOD, trees (trunks and leaves), alpha-tested foliage and fences,
  NPCs, creatures and the player.
- Objects whose shadow cannot reach the screen are skipped, which saves most with a low sun.
- Contact-hardening soft shadows: sharp where the shadow touches the object that casts it and softer farther away,
  with the width set by the angular size of the sun.
- Four cascades up to a configurable distance, with temporal smoothing of the shadow mask so that shadows follow the sun without shimmering.
- Applied in screen space right after the scene depth is resolved, so shadows never fall on water,
  glass or particles, and they run before Vanilla Plus AO.
- No game shader is replaced. The plugin only adds its own shaders, loaded through the Fallout Shader Loader.
- Exteriors only for now.

## Requirements

- [xNVSE](https://github.com/xNVSE/NVSE)
- [Depth Resolve](https://github.com/pr0bability/fnv-depth-resolve) 1.3 or newer, and the LOD Flicker Fix it requires.
  Depth Resolve also needs a GPU with RESZ support (AMD, Intel or DXVK) or an Nvidia GPU with NVAPI; it checks
  this itself and tells you if something is missing.
- Fallout Shader Loader 1.31 or newer
- Optional: The Mod Configuration Menu, to change the options in game

## Installation

Install the archive with your mod manager (Mod Organizer 2, Vortex, Amethyst...). It contains:

```
NVSE/Plugins/VegasShadows.dll
NVSE/Plugins/VegasShadows.ini        options, with comments
Shaders/Loose/VegasShadows/*.vso|pso  the plugin's own shaders
MCM/VegasShadows.json                 MCM menu
MCM/Translations/VegasShadows.ini
```

To uninstall, remove the mod. Nothing is written to your save.

## Configuration

Every option can be changed while playing, in three ways:

- **MCM:** *Vegas Shadows*. The first page describes the mod; the options are on the pages General, Cascades,
  Per Cascade, Objects, Actors, Appearance, Sun and Bias, and Debug.
- **INI:** `Data\NVSE\Plugins\VegasShadows.ini`, read at startup. Each key is commented.
- **Console:** `SetGS <name> <value>`, for example `SetGS fVSDistance 12000`. The game setting name of each option
  is written next to it in the INI.

Upgrading from 0.2: version 0.3 renamed or split several options (per-cascade resolution, minimum size and interval;
per-object-type shadows instead of the actor, tree, terrain and LOD options). If you keep your old INI, the plugin
converts the old keys the first time it loads; the new INI from the archive starts from the High preset.
Upgrading from 0.3: version 0.4 only adds options (`iVSFirstPersonBody`, `iVSFirstPersonPose`), so the old INI
keeps working as it is.
Upgrading from 0.4: version 0.5 only adds options (`iVSCasterCulling`, `fVSCasterMargin`), so the old INI
keeps working as it is.
Upgrading from 0.5: version 0.6 removes the torso-aimed choice (2) of Arm Pose (`iVSFirstPersonPose`). An old INI
with 2 is switched to 1 (camera aim) the first time the plugin loads. In first person, the arms of the shadow now
keep the body's shoulder width while the hands and the weapon follow the first-person animation.
Upgrading from 0.6: version 0.7 only adds options (`iVSSoftShadows`, `fVSPenumbraAngle`, `fVSPenumbraMinPx`,
`fVSPenumbraMaxPx`, `iVSBlurDilTaps`, `fVSBlurDilCurve`, `iVSBlurGaussTaps`, `fVSBlurDepthTol`), so the old INI
keeps working as it is.
Version 0.7.1 rebuilds the presets (table below): an INI saved with a preset gets the new values of that preset the
first time it loads; a Custom INI is left as it is. Log statistics (`iVSFrameStats`) are now off by default.

Presets set several options at once (`Preset` in the MCM, `iVSPreset` in the console). High is the default.

| Preset | Resolution, cascades 0 / 1 / 2 / 3 | Distance | Objects and actors up to cascade | Minimum size, cascades 0 / 1 / 2 / 3 (texels) | LOD objects | Tree leaves | Soft shadows (dilation samples) |
|---|---|---|---|---|---|---|---|
| Low | 2048 / 1024 / 1024 / 1024 | 12000 | 1 | 4 / 8 / 60 / 60 | off | off | off |
| Medium | 2048 / 2048 / 1024 / 1024 | 20000 | 1 | 3 / 6 / 45 / 45 | on | on | on (6) |
| High | 4096 / 2048 / 1024 / 1024 | 30000 | 1 | 2 / 4 / 30 / 30 | on | on | on (8) |
| Ultra | 4096 / 4096 / 2048 / 2048 | 30000 | 2 | 1.5 / 3 / 20 / 20 | on | on | on (8) |

Every preset uses cascade spacing 1 (`fVSCascadeLambda`), redraw intervals 2 / 4 / 4 for cascades 1 / 2 / 3, LOD
terrain and tree trunks on, and an actor parts minimum size of 0.1. "Objects and actors up to cascade" is the last
cascade of static objects, moving objects, NPCs and the player: the far cascades then hold only terrain, LOD and
trees, which is what keeps a long distance cheap. Tree trunks are on in every preset. A preset that turns LOD objects, LOD terrain, trunks or leaves on also sets
their last cascade to 3 (all four). The actor parts minimum size multiplies the minimum size of each cascade, for
NPCs and for the player.

Changing one of these options afterwards switches the preset back to Custom. Most of the cost is the number of
objects drawn into the shadow map, so taking objects and actors to the far cascades costs the most, in CPU and GPU
time; with them stopping at cascade 1 a long distance stays cheap. The screen-space passes (mask, soft shadow blur,
apply) cost about the same in every preset and grow with the screen resolution.
Only the nearest cascade is redrawn every frame: the second one every other frame and the two far ones every few
frames, taking turns (the Interval options on the Per Cascade page).

The Per Cascade page has one value per cascade (0 = nearest, 3 = farthest) for the resolution, the minimum caster
size, the redraw interval and the shadow strength; the Cascades page sets where cascades 1 and 2 end (0 = automatic). The
resolutions can differ: the atlas keeps the 2x2 grid (cascades 0 and 1 on top, 2 and 3 below), each row as tall
and each column as wide as its largest cascade. Lowering one cascade saves GPU time; it saves VRAM only when the
whole row or column gets smaller (for example cascades 2 and 3 together).

The Objects and Actors pages have the same options for each type of object: static objects, moving objects (doors,
items, animated parts), tree trunks, tree leaves, terrain, LOD terrain and LOD objects on the Objects page; NPCs and
creatures and the player on the Actors page.

- **On/off:** whether that type casts shadows.
- **Up to Cascade:** the last cascade with its shadows, always starting from the nearest: 0 = only the nearest
  cascade, 3 = all four. Lower is faster, since the far cascades cover the most objects.
- **Minimum size:** multiplies the minimum size of each cascade for that type (1 = the same, 0 = no size test).
  Terrain and LOD terrain have no size test.

Under First Person, the Actors page also has **Body Parts** (`iVSFirstPersonBody`): in first person with Enhanced
Camera, the head (with hair and hat), the arms and the third-person weapon that the camera hides still cast the
player's shadow. This only changes the shadow, never the body you see. **Arm Pose** (`iVSFirstPersonPose`) picks the
animation of those arms and the weapon: the third-person one, or the first-person one you see (reload, grip), aimed with the camera, with the shoulders kept
on the body (default).

The cascade ends and the shadow strength per cascade stay outside the presets, and so do these options:

- **Far Cascades Center** (`iVSCascadeCenter`, Cascades page): the three far cascades are centered on the camera
  by default, so turning the camera does not force them to redraw. Centering them ahead of the camera is slightly
  sharper and a little cheaper while standing still, but every camera turn redraws them.
- **Skip Off-Screen Casters** (`iVSCasterCulling`, Cascades page, on by default): objects whose shadow cannot fall
  inside the view (behind or beside you) are not drawn into the shadow map. **Culling Margin** (`fVSCasterMargin`,
  degrees) widens the view for that test; a far cascade kept from an earlier frame is redrawn sooner when the
  camera turns past it.
- **Static Cache** (`iVSStaticCache`, General page, experimental, off by default): keeps the shadows of buildings,
  rocks, terrain and LOD from the second cascade on and redraws them only when the sun or the camera moves enough. It saves
  about 1 ms, but those shadows then move in small steps every few seconds.
- **Soft Shadows** (`iVSSoftShadows`, Appearance page, on by default): the shadow is sharp at the contact and gets
  softer with the distance to the object casting it. Off gives the plain blur of version 0.6.
  - **Sun Angular Size** (`fVSPenumbraAngle`, degrees): how fast the shadow softens with distance. 0.53 (default) is
    the real sun; higher is softer.
  - **Max Penumbra Width** (`fVSPenumbraMaxPx`, pixels, default 48): caps the soft edge on screen. Higher reaches
    the wide penumbra of tall or distant objects and costs a little more GPU time. **Min Penumbra Width**
    (`fVSPenumbraMinPx`) is the softness of even the sharpest edge.
  - Fine tuning, best left at the defaults: **Penumbra Samples** and **Penumbra Spacing** (`iVSBlurDilTaps`,
    `fVSBlurDilCurve`) control how far each pixel looks for a wider penumbra nearby; **Soft Blur Samples**
    (`iVSBlurGaussTaps`) smooths wide penumbras; **Blur Depth Tolerance** (`fVSBlurDepthTol`) hides noise on distant
    ground, but too high lets shadows bleed across depth edges.

## Compatibility

- **Not compatible** with Vegas Shaders or New Vegas Reloaded, which draw their own shadows. If one of them is
  loaded, Vegas Shadows turns itself off and says so in `logs\VegasShadows.log`.
- **Not compatible** with ENB.
- **Vanilla actor shadows:** turn them off to avoid double shadows under actors. In `FalloutPrefs.ini`, section
  `[Display]`: `bDrawShadows=0`, `iActorShadowCountExt=0`, `iActorShadowCountInt=0`.
- **Canopy shadows** (`bDoCanopyShadowPass` in `[Display]`) can darken the ground under trees a second time.
  Cloud Shadows relies on them, so keep them on if you use it.
- Developed in a load order with Real Time Menus (the shadows stay visible behind the Pip-Boy and menus),
  Real Time Reflections, Vanilla Plus AO, MoonlightNVSE and Climate Control, with MSAA 8x and DXVK on Linux.

## Known limitations

- Exteriors only: interiors have no shadows from this mod.
- The first-person weapon is not part of the depth buffer, so it is never shadowed.
- Like every screen-space shadow, it also darkens the ambient light in shadowed areas.
- The player's shadow in first person needs a first-person body, for example from Enhanced Camera. Keep
  `bEnableHeadFirstPerson=0` in Enhanced Camera: `=1` is not supported (the camera clips into the clothes when looking
  down), and Body Parts already gives the head its shadow.
- The shadows disappear while looking through a B42 Optics scope.
- Tree branches cast their shadow without wind animation.
- Soft shadows: a near shadow that falls inside the shadow of a much more distant object can get a little too soft
  beyond the nearest cascade, and the widest penumbras are capped by Max Penumbra Width.

## Building from source

The plugin is built on Linux with clang-cl, lld-link and xwin (CMake + Ninja); shaders are compiled with `fxc`
running in Wine.

```bash
tools/fetch-deps.sh   # pinned dependencies in third_party/
tools/build.sh        # DLL and shaders in build/vs
tools/package.sh      # release archive in build/package/
```

## Credits

- pr0bability, for [Depth Resolve](https://github.com/pr0bability/fnv-depth-resolve) and
  [Vanilla Plus AO](https://github.com/pr0bability/fnv-vanilla-plus-ao). This plugin uses their code and follows
  the way Vanilla Plus AO registers its screen effect.
- The TESReloaded, New Vegas Reloaded and [Vegas Shaders](https://github.com/adeesababa/VegasShaders) authors.
  Their sun shadow implementation was the reference for the cascades, caster selection and filtering.

## License

GPLv3, see [LICENSE](LICENSE). Source code: <https://github.com/korsarts/vegas-shadows>.
