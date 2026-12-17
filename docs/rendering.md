# Rendering

The engine draws with Direct3D 11. One renderer draws the map (world, sky, brush entities and
sprite entities), a second one draws studio models, and a third one draws the game's 2D layer.
ImGui draws the console and the overlays on top. The game DLL never sees the D3D11 device: it
only gets handles through the `EngineAPI`.

Main files:

| File | What it holds |
| --- | --- |
| `oldsrc/Init.cpp` | Window, D3D11 device, swap chain, resize and borderless fullscreen. |
| `oldsrc/main.cpp` | The main loop and the order things are drawn in each frame. |
| `oldsrc/MapRender.h`, `oldsrc/MapRender.cpp` | The 3D renderer: map textures, lightmap atlas, PVS and frustum culling, sky, brush entities, sprite entities, depth buffer, gamma, `r_speeds`. |
| `oldsrc/StudioModel.h`, `oldsrc/StudioModel.cpp` | Studio models: model cache, instances, animation, GPU skinning, studio lighting, `mdl_*` commands. |
| `oldsrc/MdlGS.h`, `oldsrc/MdlGS.cpp` | The MDL parser and `StudioSetupBonesGS`, which computes the bone matrices. |
| `oldsrc/Camera.h`, `oldsrc/Camera.cpp` | The camera state, `Camera_AngleVectors`, mouse look and the free (noclip) camera. |
| `oldsrc/Render2D.h`, `oldsrc/Render2D.cpp` | The 2D renderer behind the game's texture and sprite handles. |
| `oldsrc/Texture.h`, `oldsrc/Texture.cpp` | Upload helpers: palette images to RGBA8 textures, with or without mips. |
| `oldsrc/SprGSBlend.cpp` | Blend states of the 2D renderer, one per sprite texture format. |
| `oldsrc/Map.cpp` | Light style patterns and `Map_GetLightStyleValues`. |
| `oldsrc/WorldVS.hlsl`, `oldsrc/WorldPS.hlsl` | World, brush entity and world sprite shaders. |
| `oldsrc/SkyVS.hlsl`, `oldsrc/SkyPS.hlsl` | Sky cube shaders. |
| `oldsrc/StudioVS.hlsl`, `oldsrc/StudioPS.hlsl` | Studio model shaders (skinning and lighting). |
| `oldsrc/SpriteVS.hlsl`, `oldsrc/SpritePS.hlsl` | 2D layer shaders. |

See also [architecture.md](architecture.md) for the rest of the frame,
[formats.md](formats.md) for the BSP, WAD, SPR and MDL formats, [entities.md](entities.md) for
the entities that feed the renderer, [movement.md](movement.md) for the walking player that
carries the camera, [console.md](console.md) for cvars and binds, and
[game-api.md](game-api.md) for the model, texture and sprite functions of the `EngineAPI`.

## Device and swap chain

`InitApp` in `Init.cpp` sets everything up:

- GLFW opens the window with `GLFW_NO_API`. The default size is 1280x720 (`-width`/`-height`
  on the command line change it), clamped to the primary monitor's work area and to at least
  320x200.
- `D3D11CreateDeviceAndSwapChain` creates a hardware device with the default feature level
  list. Debug builds (`_DEBUG`) add `D3D11_CREATE_DEVICE_DEBUG`.
- The swap chain has 2 buffers, `DXGI_FORMAT_R8G8B8A8_UNORM`, `DXGI_SWAP_EFFECT_FLIP_DISCARD`,
  one sample (no MSAA), windowed.
- DXGI's own Alt+Enter is turned off (`DXGI_MWA_NO_ALT_ENTER`). Alt+Enter sets
  `vid_fullscreen` instead, which switches to a borderless window over the monitor that holds
  the centre of the window. There is no exclusive fullscreen.
- `ResizeSwapChain` unbinds the render target, calls `ResizeBuffers` and makes a new render
  target view and viewport. The main loop calls it whenever the framebuffer size changes. A
  minimised window (0x0) skips drawing; game ticks still run.

The depth buffer belongs to `MapRender`: `EnsureDepthBuffer` creates a
`DXGI_FORMAT_D24_UNORM_S8_UINT` texture the size of the back buffer on first use and again
after a resize.

`Present` uses sync interval 1 (vsync) when `fps_max` is 0. With `fps_max` above 0 it uses
interval 0 and `FrameTiming_LimitFrameRate` caps the rate. A cap below 10 is raised to 10.

### Shaders

The `.hlsl` files are compiled at build time by MSBuild's `FxCompile` (shader model 5.0, entry
point `main`). Each one becomes a header `$(IntDir)<name>.h` with a byte array `g_<name>`, for
example `g_WorldVS`, which the `.cpp` files include. The engine's own shaders are not compiled
at run time and no shader file ships next to the DLL; only ImGui's D3D11 backend compiles its
two small shaders at run time with `D3DCompile` (`vs_4_0`, `ps_4_0`). Shader model 5.0 means
the GPU needs feature level 11_0; on older hardware creating the shaders fails and the engine
exits at start-up with a "Failed to initialize ..." error.

## Frame order

From the main loop in `main.cpp`:

1. `Render2D_BeginFrame`: binds the back buffer, sets the viewport and clears to
   (0.12, 0.12, 0.14).
2. `EntityWorld_SyncRender`: rebuilds `MapData::brushEntities` and `MapData::sprites` from the
   entities, and updates the studio instances of map entities. Entities with `EF_NODRAW` are
   left out.
3. `MapRender_Draw(Camera_Get(), now)`: the whole 3D view (see below). `now` is
   `glfwGetTime()`; it drives light styles, texture animation and model animation.
4. `GameHost_Render`: the game's 2D drawing.
5. ImGui: console, `r_drawfps` overlay, `r_speeds` overlay, sound overlay.
6. `Screenshot_CaptureIfRequested`, then `Present`.

Inside `MapRender_Draw`, with a map loaded:

| Step | What | Depth | Blend |
| --- | --- | --- | --- |
| 1 | Clear depth and stencil | | |
| 2 | Sky cube | off | opaque |
| 3 | World faces, one draw per texture | test and write | opaque (sky faces write no colour) |
| 4 | Opaque brush entities (`rendermode` 0 and 4) | test and write | opaque |
| 5 | Studio models, opaque pass | test and write | opaque |
| 6 | Translucent brush entities, furthest first | test only | alpha or additive |
| 7 | Studio models, additive pass | test only | additive or alpha |
| 8 | Sprite entities, furthest first | write only when not blended | per sprite |
| 9 | `ResetRenderState`: unbinds the depth buffer and resets the states for the 2D layer | | |

Without a map, `DrawModelsWithoutMap` clears depth and draws only the studio model passes (steps
5 and 7), if any instance is visible.

## Camera

`CameraState` (`Camera.h`) holds the eye position `origin[3]` and `angles[3]` (pitch, yaw,
roll, in degrees) in GoldSrc's coordinates: X forward, Y left, Z up. A positive pitch looks
down. `Camera_AngleVectors` returns forward, right and up exactly as GoldSrc's `AngleVectors`.

| Item | Value in code |
| --- | --- |
| Mouse look | `sensitivity * 0.022` degrees per mouse count (`sensitivity` default 3). |
| Pitch limit | -89 to 89 degrees. |
| Yaw | Wrapped to (-180, 180]. |
| Near plane | 4 units (`kNearPlane`). |
| Far plane | 16384 units (`kFarPlane`). |

The mouse turns the view only while the window has focus, the console is closed and there is a
3D view (a map, or a visible studio model). With `noclip`, or without a map, the movement
buttons fly the camera at `noclip_speed`; otherwise the player module moves it (see
[movement.md](movement.md)).

### Projection

`BuildViewProjection` in `MapRender.cpp` builds one row-vector matrix (`v * M`, `row_major` in
HLSL):

- The view matrix maps the camera's right, up and forward vectors to D3D's x, y and z. This
  swaps handedness, which keeps the image from being mirrored.
- `fov` is the horizontal angle on a 4:3 screen, clamped to 10..170.
  `tanHalfY = tan(fov / 2) * 0.75` and `tanHalfX = tanHalfY * aspect`, so wider windows keep the
  vertical angle and see more to the sides.
- Depth runs 0 (near) to 1 (far), standard D3D, not reversed.

`ExtractFrustum` takes the six clip planes from that matrix for culling.

### Console

| Command | What it does |
| --- | --- |
| `setpos <x> <y> <z>` | Puts the eye there (counts as a teleport, which the walking player follows). |
| `setang <pitch> <yaw> [roll]` | Turns the view. |
| `getpos` | Prints the position and angles as a `setpos ...;setang ...` line, for repeatable screenshots. |

## Map data on the GPU

`MapRender_Load` runs once per map, after the WADs are mounted. It builds:

### Textures

`LoadTextures` makes one texture per miptex in the BSP, plus one extra slot at the end for the
checker.

- Pixels come from the BSP when the miptex is embedded, otherwise from the mounted WADs
  (`Wad_FindTexture`). The file's own mip levels are uploaded.
- Names starting with `{` are alpha tested: palette index 255 becomes transparent and black
  (black so it does not bleed into its neighbours under filtering).
- Names starting with `sky` (any case) are not loaded. Their faces only write depth.
- A texture that cannot be found gets a 64x64 magenta and black checker, with one warning per
  texture and a count at the end.

### Animated and random textures

`BuildTextureAnimations` looks only at the map's own texture list.

| Prefix | Meaning |
| --- | --- |
| `+0name` .. `+9name` | Animation frames. |
| `+aname` .. `+jname` | Alternate frame set. A brush entity whose `frame` is not 0 shows the other set than the one its faces name. |
| `-0name` .. `-9name` | Random tiling variants. |

- Frames must be numbered without gaps. Frames after a gap are dropped with a warning.
- Animation: `AnimatedTexture` counts 10 ticks per second and shows each frame for 2 ticks, so
  5 frames per second. All faces use one clock, so they show the same frame whichever frame
  they name.
- Random tiling: `RandomTileTexture` picks one variant per face at load time from a fixed 20x20
  table (filled from seed `0x5EED`), indexed by the face's texture-space position in whole
  texture sizes. The pick is stable between runs but is not the same variant GoldSrc would pick.

### Geometry and lightmaps

`BuildGeometry` writes one immutable vertex buffer for every face of the BSP (world and brush
models), as a fan of the face's vertices:

```cpp
struct WorldVertex
{
    float pos[3];
    float uv[2];          // texture-space s, t divided by the texture size
    float lightmapUv[2];  // position in the lightmap atlas
    uint8_t styles[4];    // the face's light styles, 255 = unused
};
```

The lightmap atlas:

- One block per face that has light data. Faces with the special texinfo flag (`flags & 1`:
  sky, water, triggers) or no light offset get no block.
- Blocks are shelf packed, tallest first, into a square atlas that starts at 256 and doubles up
  to 4096. Each block has a 1 luxel border copied from its edge, so bilinear filtering never
  reads a neighbour's light.
- The atlas is a `Texture2DArray` of `R8G8B8A8_UNORM` with one slice per light style slot: slice
  `i` holds every face's lightmap for its `i`-th style. The slice count is the most styles any
  face uses (at most 4).
- A 1x1 white block (style 0) lights special faces and every face of a map compiled without
  light, so those are drawn at full brightness. A face without light data in a lit map gets no
  styles and stays black.
- One luxel covers 16 texture units. Luxel `i` sits at `textureMins + 16 * i`, which is texel
  `i + 0.5` inside its block.
- If the lightmaps do not fit in 4096x4096 the map does not load.

The log shows the result as
`Lightmap atlas <size>x<size>, <n> style slices, <n> lightmaps; <n> vertices`.

`BuildModelGroupsAndIndexBuffer` groups each brush model's faces by texture and creates a
dynamic `R32_UINT` index buffer sized for the world plus every brush model twice. If a frame
needs more (many entities sharing a model), the buffer grows to 1.5 times the need.

## Visibility

Each frame:

1. `MarkLeaves` finds the leaf the eye is in and decompresses its PVS row. The result is cached
   until the view leaf, the second view leaf or `r_novis` changes.
   - Leaf 0 (outside the map), a map without vis data, or `r_novis 1` marks every leaf.
   - Second view leaf: if the eye's leaf is water, slime or lava, the leaf 16 units above is
     added; if it is empty, the leaf 16 units below. This is GoldSrc's `r_viewleaf2`, so things
     seen through a water surface do not pop.
   - Each marked leaf also marks its parent nodes, so whole hidden subtrees are skipped.
2. `WalkNode` walks the BSP tree and skips nodes and leaves that are not marked or whose box is
   outside the frustum.
3. `AddWorldFace` adds each face of a drawn leaf once per frame. Faces turned away from the eye
   (`dot(normal, eye) - dist <= 0.01`) are dropped on the CPU.
4. The visible faces are gathered per texture and their indices uploaded with
   `Map(WRITE_DISCARD)`. The world costs one `DrawIndexed` per visible texture.

Brush entities are tested against the frustum with their model bounds transformed by their
origin and angles. They are not tested against the PVS.

`r_speeds 1` shows these counters in the top-left corner and logs them, at most four times a
second and only when a number changed:

```
r_speeds: <n> wpoly, <n> epoly, leaves <n> drawn / <n> in PVS / <n> total, <n> entities, <n> draws
```

## Lighting and light styles

### World

The pixel shader adds up to four lightmap slices, each scaled by its style's current value,
then applies gamma (next section) and GoldSrc's overbright:

```hlsl
light += gLightmap.Sample(gLightmapSampler, float3(input.lightmapUv, i)).rgb * input.styleScales[i];
...
light = saturate(light * 2.0f); // a lightmap value of 128 shows the texture at full brightness
```

The vertex shader looks the four style values up once per vertex
(`nointerpolation`), so the pixel shader does not index the style table.

### Light style values

`Map_GetLightStyleValues(time, out[256])` fills the table the shaders use (`gStyleValues` in
`WorldVS.hlsl`, 64 `float4`s):

- A pattern is a string of letters `a`..`z`, played at 10 letters per second.
- A letter gives `(letter - 'a') * 22 / 256`: `a` = 0, `m` = 1.03, `z` = 2.15.
- Styles 0 to 12 start as GoldSrc's standard patterns (0 `m`, 1 flicker, 2 slow strong pulse,
  3 candle, 4 fast strobe, 5 gentle pulse, 6 flicker B, 7 candle B, 8 candle C, 9 slow strobe,
  10 fluorescent flicker, 11 slow pulse without black, 12 underwater). Style 63 is `a`.
- A style with no pattern is 1.0. Index 255 (unused slot) is 0.
- `light`, `light_spot` and `light_environment` entities with `style` 32 to 63 set their
  pattern (see [entities.md](entities.md)).
- Every map load resets the table to these defaults.

`lightstyle <0-63> [pattern]` prints or sets a pattern; only letters `a` to `z` are accepted
(upper case is turned into lower case).

## Gamma

`UpdateGammaConstants` fills `GammaConstants` (register `b2`) every frame from four cvars. The
world, sky and studio pixel shaders all use it, so a change shows on the next frame.

| Shader value | Formula |
| --- | --- |
| `gTextureExponent` | `texgamma / gamma` (0.8 with the defaults) |
| `gLightGamma` | `lightgamma` |
| `gInverseGamma` | `1 / gamma` |
| `gBrightness` | `brightness` |

The steps, following GoldSrc's gamma tables:

- Texture: `texel ^ (texgamma / gamma)`.
- Light: `(sum of styles) ^ lightgamma`, then the brightness curve, then `^ (1 / gamma)`.
- Brightness curve (`LinearLightToScreen`, the same code in `WorldPS.hlsl` and
  `StudioPS.hlsl`): `g3 = 0.125 - brightness^2 * 0.075`. Below `g3` the light is scaled up to
  0..0.125; above it is mapped to 0.125..1. When `brightness > 1` the light is first multiplied
  by `brightness` and `g3` is 0.05.

With the defaults and `brightness 0`, the lighting equals the lightmap value. The 2D layer and
ImGui do not use these settings.

## Sky

- The worldspawn's `skyname` (`desert` when the key is missing or empty) names six TGA files
  `gfx/env/<skyname><side>.tga`, read through the file system in the order `rt`, `bk`, `lf`,
  `ft`, `up`, `dn`.
- They go into one `Texture2DArray` with 6 slices, no mips. The size is the larger side of the
  first image found. Other images are resized to it (nearest texel). Missing images are filled
  with (107, 135, 168), with one warning listing them.
- `BuildSkyVertices` builds a 36-vertex cube from GoldSrc's side tables (`kSkySideImage`,
  `kSkySideAxes`): `rt` +X, `lf` -X, `bk` +Y, `ft` -Y, `up` +Z, `dn` -Z, the top of every wall
  image up, the top of `up` towards -X and the top of `dn` towards +X.
- `DrawSky` draws it first, with the camera's rotation but not its position, depth off, no
  culling and no depth clipping. `SkyVS.hlsl` sets `z = w * 0.5`.
- Sky faces of the world are then drawn with a blend state that writes no colour, only depth.
  The sky shows through them and hides whatever is behind them.
- `SkyPS.hlsl` applies the texture gamma (`gTextureExponent`) only.

## Brush entities

Each entry of `MapData::brushEntities` (model `*N` with N > 0) is drawn with its model's
texture groups. `EntityMatrix` places it: GoldSrc's rotation for `angles`, then `origin`. The
pitch is not negated, unlike studio models, so the drawn brush matches the brush the collision
traces use.

| `rendermode` | Drawn as |
| --- | --- |
| 0 normal, 4 solid | Opaque, with its lightmap, writes depth. |
| 1 color | Flat `rendercolor` (white texture), `renderamt / 255` opacity, alpha blend, no lightmap. |
| 2 texture | Texture at `renderamt / 255` opacity, alpha blend, no lightmap. |
| 3 glow | Same as 2 (alpha blend). |
| 5 additive | Texture times `renderamt / 255`, added (`SRC_ALPHA`, `ONE`), no lightmap. |

- Translucent entities (1, 2, 3, 5) test depth but do not write it. They are sorted by the
  distance from the eye to the centre of their world bounds, furthest first, and drawn after
  the opaque studio pass. Faces inside one entity are not sorted.
- `renderamt` 0 hides a translucent entity.
- The transparent texels of `{` textures are cut out in every mode except 1.
- A non-zero `frame` key switches animated textures to their other frame set (`+a`.. for faces
  that name `+0`.., and back).

## Sprite entities

Entities whose `model` is a `.spr` are drawn by `DrawSprites` after everything else.

- Sprites are loaded on first use, by path (case is ignored), and kept until the map unloads. A
  sprite that cannot be loaded is reported once and not drawn.
- Each frame is a texture without mips, sampled with linear filtering and clamping.
- Every sprite is sorted by distance from the eye, furthest first, and drawn as one quad
  written into a small dynamic vertex buffer. Both sides are drawn (no culling).
- The quad uses the frame's origin and size times `scale` (0 means 1). The frame index wraps
  around the frame count.
- Sprites use the world shaders with `gFullbright = 1`: no lightmap, but texture gamma applies.

Orientation (`SpriteAxes`, after GoldSrc's `R_DrawSpriteModel`):

| Sprite type | Right and up axes |
| --- | --- |
| `VpParallel` (2) | The view's right and up. |
| `VpParallelUpright` (0) | Upright, turned about Z to face along the view direction. |
| `FacingUpright` (1) | Upright, turned about Z to face the eye. |
| `Oriented` (3) | From the entity's `angles`. |
| `VpParallelOriented` (4) | The view's axes turned by the entity's roll. |

Blending:

| Case | Result |
| --- | --- |
| `rendermode` 3 or 5, or an `Additive` sprite | Added (`SRC_ALPHA`, `ONE`). |
| Any other `rendermode` than 0, or an `IndexAlpha` sprite | Alpha blend. |
| `AlphaTest` sprite | Texels with alpha below 0.5 are cut out. |
| `rendermode` 0, `Normal` sprite | Opaque, writes depth. |

The opacity is 1 in `rendermode` 0 and `renderamt / 255` otherwise. A non-zero `rendercolor`
tints the sprite. Blended sprites test depth but do not write it. A blended sprite with
`renderamt` 0 is skipped.

## Studio models

### Cache and instances

`Studio_Spawn` loads a model once into a cache (`LoadModel`) and creates an instance that
refers to it. The cache holds:

- The parsed model, plus `<name>T.mdl` when the main file has no textures, and the sequence
  group files: `<name>01.mdl` .. `<name>99.mdl` next to the model first, then the file name the
  group stores. A name without a folder is also looked for in `models/`.
- One RGBA8 texture per studio texture.
- One immutable vertex buffer with every mesh of every submodel as a triangle list.

Models with 0 or more than 128 bones, or without sequences, are refused. A model is dropped
from the cache when no instance or game handle uses it.

Instances have an owner: `StudioOwner::Map` (entities), `Console` (`mdl_spawn`) or `Game`
(`EngineAPI`). Each owner frees only its own. A handle is `(generation << 16) | (slot + 1)`,
so a stale handle never reaches a reused slot.

Map instances follow their entity every frame (`Studio_UpdateMapInstance`, called by
`EntityWorld_SyncRender`): origin, angles, scale, skin, body, render mode and visibility. A new
`sequence`, or a new `sequenceStarts` count (the entity starting the same sequence again, such
as a monster picking the same idle twice), starts the sequence from its first frame. A new
`framerate` carries on from the frame shown.

### Bones and GPU skinning

Each frame, for each instance that has something to draw in the pass:

1. `EstimateFrame` works out the frame:
   `frame = start + (time - startTime) * fps * framerate`. Looping sequences wrap at the last
   frame (`numFrames - 1`), the others stop on it. With `frameIsCycle` (the map's `frame` key)
   the start is `frame * last / 256`.
2. `StudioSetupBonesGS` (`MdlGS.cpp`) builds model-space 3x4 bone matrices. Positions are
   interpolated linearly between the two frames around `frame`; rotations with a quaternion
   slerp. For sequences with linear motion, the motion bone's moving axes are zeroed. A
   sequence that cannot be played (group file missing) falls back to sequence 0, frame 0, with
   one warning.
3. `PlaceBones` applies the instance's angles (pitch negated, as GoldSrc's
   `StudioSetUpTransform`), scale and origin, and writes three `float4` rows per bone.
4. The bones go into the `StudioInstance` constant buffer (`gBones[128 * 3]`) with one
   `UpdateSubresource`, then each mesh is one `Draw`.

`StudioVS.hlsl` moves each vertex by its own bone and each normal by its normal bone:

```hlsl
const float3 worldPosition = BoneTransform(input.bones.x, input.position);
const float3 normal = normalize(BoneRotate(input.bones.y, input.normal));
```

Each vertex has exactly one bone (GoldSrc's rigid skinning).

### Skins, bodies and textures

- `skin` picks the skin family; an out-of-range value uses family 0.
- `body` picks the submodel of each body part: `(body / base) % submodelCount`.
- Texture flags:

| Flag | Effect |
| --- | --- |
| `StudioTex_Masked` | Palette index 255 is transparent; alpha test at 0.5. |
| `StudioTex_Additive` | Drawn in the additive pass, added to the screen, no depth write. |
| `StudioTex_Chrome` | Texture coordinates from the normal as seen from the eye (GoldSrc's `R_StudioSetupChrome`, 64 texels across). |
| `StudioTex_FlatShade` | `illum = ambient + 0.8 * shade`, no directional shading. |
| `StudioTex_FullBright` | Ignores the light. |
| `StudioTex_NoMips` | No mip chain. |

Without `NoMips`, the mip chain is built on the CPU with a 2x2 box filter that averages only
opaque texels' colours. A missing texture shows as a 64x64 magenta checker.

### Lighting

`ComputeLighting` follows GoldSrc's studio lighting, once per instance and pass:

- `LightPointRecursive` traces from the model's origin 2048 units straight down through the
  world's BSP nodes and takes the lightmap colour of the first surface it crosses, all styles
  summed at their current values.
- `ambientlight` = brightest channel, capped at 128. `shadelight` = brightest channel, capped so
  the two together are at most 255. The colour divided by its brightest channel tints the
  result.
- The light points straight down (0, 0, -1). Lambert wrap is 1.5:
  `illum = ambient + shade - shade * max(0, (cos + 0.5) / 1.5)`, clamped to 0..255.
- Without a map the light is a fixed 96. A map compiled without light gives 255. A trace that
  hits nothing gives 0 (black).
- `StudioPS.hlsl` sends `illum` through the same `lightgamma`, brightness and `1 / gamma` steps
  as the world, then multiplies by the light colour. Models are not overbright.

`r_lightmap 1` replaces model textures with white, lit as usual.

### Render modes and passes

| Pass | What is drawn | Depth |
| --- | --- | --- |
| `StudioPass::Opaque` | Meshes without `Additive` of instances with `rendermode` 0. | test and write |
| `StudioPass::Additive` | `Additive` meshes, and every mesh of an instance with another `rendermode`. | test only |

- `rendermode` 3 (glow) and 5 (additive) add the model (`SRC_ALPHA`, `ONE`).
- `rendermode` 1, 2 and 4 alpha blend it.
- The opacity is `renderamt / 255`; `renderamt` 0 hides the model.

### Console

| Command | What it does |
| --- | --- |
| `mdl_spawn <path> [sequence]` | Spawns a model 64 units in front of the camera and 64 units below the eye, facing the camera. Works without a map. |
| `mdl_list` | Lists every instance: model, owner, sequence, frame, skin, body, origin. |
| `mdl_clear` | Removes the instances made by `mdl_spawn`. |

## Shader interface

| Shader | Constant buffers | Resources |
| --- | --- | --- |
| `WorldVS` | `b0` `FrameConstants` (view-projection, 256 style values), `b1` `DrawConstants` (model matrix, tint, alpha test reference, fullbright) | |
| `WorldPS` | `b1` `DrawConstants`, `b2` `GammaConstants` | `t0` texture, `t1` lightmap array; `s0` texture sampler (trilinear, wrap), `s1` lightmap sampler (trilinear, clamp) |
| `SkyVS` | `b0` view-projection without translation | |
| `SkyPS` | `b2` `GammaConstants` | `t0` sky array, `s0` (linear, clamp) |
| `StudioVS` | `b0` `StudioFrame` (view-projection, eye, view right), `b1` `StudioInstance` (light, bones), `b3` `StudioMesh` | |
| `StudioPS` | `b1` `StudioInstance`, `b2` `GammaConstants`, `b3` `StudioMesh` | `t0` texture, `s0` (trilinear, wrap) |
| `SpriteVS` (2D) | `b0` pixel-to-clip transform | |
| `SpritePS` (2D) | `b1` tint and alpha test reference | `t0` texture, `s0` (point) |

`DrawConstants` and `GammaConstants` in C++ (`MapRender.cpp`) and HLSL must keep the same
layout. The same holds for `InstanceConstants` and `MeshConstants` in `StudioModel.cpp`.

The world, brush entities and studio models use back-face culling with D3D's default clockwise
front face (GoldSrc faces and studio triangles are wound clockwise seen from the front), and
`LESS_EQUAL` depth. The sky cube and sprite entities are drawn without culling, and the sky
without depth.

## The 2D layer

`Render2D` draws the game's textures and sprites in pixels (origin top-left, y down), after the
3D view. It uses point sampling and one blend state per sprite texture format:

| Format | Blend |
| --- | --- |
| `Normal` | Opaque. |
| `Additive` | `ONE`, `ONE`. |
| `IndexAlpha` | Alpha blend; the colour is palette entry 255 and the alpha is the palette index. |
| `AlphaTest` | Opaque; `SpritePS` discards texels with alpha below 0.5. |

See [game-api.md](game-api.md) for the functions.

## Cvars

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `fov` | 90 | yes | Horizontal field of view on a 4:3 screen, clamped to 10..170. |
| `r_novis` | 0 | no | 1 = ignore the PVS and draw every leaf in the view. |
| `r_speeds` | 0 | no | 1 = show and log faces, leaves and draw calls. |
| `r_lightmap` | 0 | no | 1 = white instead of textures, for world and models. |
| `gamma` | 2.5 | yes | Screen gamma, clamped to 1.8..3. Higher is brighter. |
| `brightness` | 0 | yes | Lifts the dark part of the lighting, clamped to 0..2. |
| `texgamma` | 2.0 | no | Gamma the textures were made for, clamped to 1..3. Lower is brighter. |
| `lightgamma` | 2.5 | no | Gamma of the lightmaps, clamped to 1..3. Higher is darker. |
| `r_drawfps` | 0 | yes | Frame rate in the top-right corner. |
| `fps_max` | 0 | yes | Frame rate cap (at least 10); 0 = no cap, waits for vsync. |
| `vid_fullscreen` | 0 | no | 1 = borderless fullscreen (Alt+Enter toggles it). |
| `sensitivity` | 3 | yes | Mouse look scale. |
| `noclip_speed` | 400 | yes | Free camera speed in units per second. |

"Saved" means `CVAR_ARCHIVE`: the cvar is written to `config.cfg`.

## Known limitations

These follow from the current code.

World:

- Water and other special faces are drawn as plain, opaque, full-bright textures: no warping,
  no scrolling, no transparency.
- No dynamic lights, decals, fog, detail textures, MSAA or anisotropic filtering.
- The visible index list is rebuilt on the CPU and uploaded every frame.
- The sky cube is drawn every frame, even when no sky face is in view.
- Maps whose lightmaps do not fit in a 4096x4096 atlas do not load.
- Brush entities are culled by the frustum only, not by the PVS.
- `rendermode` 3 (glow) on a brush entity alpha blends, while on studio models and sprites it
  adds.
- Translucent brush entities are sorted as whole entities, by the centre of their bounds.

Sprites:

- Sprite entities are drawn only when a map is loaded and its world draw succeeded.
- They are not culled by the PVS or the frustum; each one costs a vertex buffer `Map` and a
  draw.

Studio models:

- Instances are not culled by the PVS or the frustum.
- Blended instances are drawn in slot order, not sorted by distance.
- Only blend 0 of a sequence is used, and no bone controller values are passed, so
  controllers stay at their zero adjustment.
- Changing sequence starts the new one at once; there is no blending between sequences.
- The light always comes from straight above. `sv_skyvec` and dynamic lights are not used. The
  light trace only crosses the world, not brush entities.
- The `StudioTex_Alpha` flag is parsed but not used by the renderer.

General:

- The GPU must support feature level 11_0 (shader model 5.0).
- `gamma`, `brightness`, `texgamma` and `lightgamma` do not affect the 2D layer or ImGui.
