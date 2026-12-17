Hello, welcome to the oldsrc repo.

oldsrc is a small hobby engine in the spirit of GoldSrc, written in C++ for Windows with
Direct3D 11, GLFW, Dear ImGui and miniaudio. It reads GoldSrc file formats (WAD3 textures,
`.spr` sprites, `.wav` sounds, BSP v30 maps, which it draws with their lightmaps and visibility
data, and animated MDL v10 studio models), has a GoldSrc-style developer console, and runs the
game code from a separate `Game.dll` that can be rebuilt and reloaded while the engine is running.

![oldsrc running with the synthetic test assets: console open, an IndexAlpha sprite over the checkerboard and a '{' WAD texture with its mips](docs/screenshot.png)

## Documentation

The full documentation is in [docs/index.md](docs/index.md): building, architecture, console,
file system, file formats, rendering, sound, entities, movement, the game API and testing.

## Project layout

An MSVC v143 solution in `oldsrc/` compiles every project. Each folder is a project:

| Folder | What it is |
| --- | --- |
| `Launcher/` | `Launcher.exe`. Loads `oldsrc.dll` and calls its `Entry` export with the command line. |
| `oldsrc/` | The engine (`oldsrc.dll`): window, D3D11 2D renderer, sound, console, cvars, file system, WAD/SPR/WAV loaders, game DLL host. Also holds `oldsrc.sln` and the third-party code in `oldsrc/vendor/` (see below). |
| `Game/` | `Game.dll`, the game code. For now a sprite/texture demo in `triangle.cpp` and one entity class, `game_spinner`, in `entities.cpp`. |
| `shared/` | Headers used by all projects, most importantly `api.h` (the engine/game interface). |
| `tools/` | `make_test_assets.py`, `make_test_bsp.py` and `make_test_mdl.py`, which write synthetic test assets (see below), and `oldsrc_test.fgd`, the entity definitions of the test map. |
| `Tests/` | `ParserFuzz`, a robustness test for the WAD, SPR and TGA parsers, `SoundTest` for the WAV parser and the sound math, `EntityTest` for the FGD parser and the entity system, and `MovementTest` for the collision traces and the player's movement. |

### Third-party code

Everything is in `oldsrc/vendor/`, unmodified, each under its own licence:

- [GLFW](https://www.glfw.org/) (zlib licence): window and input.
- [Dear ImGui](https://github.com/ocornut/imgui) (MIT): console and overlays.
- [miniaudio](https://github.com/mackron/miniaudio) 0.11.26 (public domain or MIT-0, your
  choice; the licence text is at the end of `miniaudio/miniaudio.h`): sound output. It is a
  single header; its implementation is compiled once, in `oldsrc/Miniaudio.cpp`.

## Building

1. Install Visual Studio 2022 with the "Desktop development with C++" workload (toolset v143,
   a Windows 10/11 SDK).
2. Open `oldsrc/oldsrc.sln`.
3. Pick `Release` and `x64`, then Build > Build Solution. `Debug|x64` works too.
4. Right-click `Launcher` > Set as Startup Project, then run it (F5 or Ctrl+F5). The working
   directory is already set to the output folder.

Everything ends up in `oldsrc/x64/Release/` (or `Debug/`): `Launcher.exe`, `oldsrc.dll`,
`Game.dll` and `glfw3.dll`. The engine's shaders are compiled into the DLL at build time, so
nothing else needs to be copied. The log of the last run is `oldsrc.log` in the working
directory.

`Tests/ParserFuzz` builds to `oldsrc/x64/<Config>/Tests/ParserFuzz.exe`. Run it from a
command prompt; exit code 0 means every check passed. Pass the folder written by
`make_test_assets.py` to also compare its files with the ones the test builds in memory.
`Tests/SoundTest` (`SoundTest.exe`, same folder and arguments) does the same for the WAV
parser, checks the distance and panning math, and mixes a few sounds offline through miniaudio
to check the levels and loops it really produces. It never opens an audio device.
`Tests/EntityTest` (`EntityTest.exe`, same folder) parses FGD text, valid, cut at every length,
randomly damaged and hostile, and runs the entity system without a window: keys, handles and
slot reuse, the order targets fire in, delays, `killtarget`, triggers, a door's travel and FGD
defaults. Pass `tools/oldsrc_test.fgd` to also check that file.
`Tests/MovementTest` (`MovementTest.exe`, same folder) loads `valve/maps/test_box.bsp` next to
the build (or the `.bsp` given as its argument), traces through its clip hulls and runs the
player's movement over the course in it at a fixed 100 commands per second, without a window:
walking reaches `sv_maxspeed`, a jump peaks at 45 units, the stairs and the shallow ramp are
walked up, the steep ramp slides back, the ledge is jumped onto, crouching gets under the beam,
strafing in the air gains speed and fast falls and runs never pass through a wall.

## Assets and search paths

Files are loaded through a small virtual file system. A relative path such as
`fire.spr` or `config.cfg` is looked up in these folders, and the first one that has the
file wins:

1. `<exe folder>/<mod>`, only when started with `-game <mod>`
2. `<exe folder>/valve`, the base game folder (same name as in a Half-Life install)
3. `<exe folder>`, so files dropped next to `Launcher.exe` keep working

A mod therefore only ships the files it changes and inherits the rest. Absolute paths skip
the search. Files the engine writes (`config.cfg`, screenshots) go to the game folder:
`valve/`, or the mod's folder with `-game`. The `path` console command prints the search
paths and the write folder.

The demo game draws the sprite named by the `game_sprite` cvar (default `fire.spr`) in the
middle of the screen. If it cannot be loaded it falls back to a generated test texture, so
the engine also starts with no assets at all.

To use real GoldSrc assets, copy them from **your own, legally owned** Half-Life install into
`oldsrc/x64/Release/valve/` (for example `valve/fire.spr`, or a `.wad` you then mount with
`wad_add`).

> **Never commit Valve/Half-Life assets** (`.wad`, `.spr`, `.bsp`, `.mdl`, sounds, ...) to
> this repository. Keep them in your local output folder only. For anything that has to be
> shared, such as tests or screenshots, use the synthetic assets below.

### Synthetic test assets

`tools/make_test_assets.py` (Python 3, standard library only) generates GoldSrc-format files
whose every pixel and palette entry is made up, so they can be shared freely:

```
python tools/make_test_assets.py oldsrc/x64/Release/valve
```

It writes `test.wad` (textures `brick` and `{fence`) and one sprite per texture format:
`test_normal.spr`, `test_additive.spr`, `test_indexalpha.spr` and `test_alphatest.spr`. Into
`sound/` it writes sine tones in each WAV layout the engine plays: `test_tone.wav` (16-bit mono),
`test_tone8.wav` (8-bit), `test_stereo.wav`, and `test_loop.wav`, whose second half loops through
a GoldSrc cue point.
Without an argument it writes to `test_assets/`, which is git-ignored. Then for example:

```
Launcher.exe +game_sprite test_indexalpha.spr +game_background 1 +wad_add test.wad +game_wadtexture "{fence"
```

That is the command used for the screenshot above (plus `-console` and `+r_drawfps 1`).

## Maps

`map <name>` loads `maps/<name>.bsp` (GoldSrc BSP version 30) through the search paths,
`maps [filter]` lists the maps there and `disconnect` unloads the current one. The console
closes when a map starts and the camera is put at the map's `info_player_start`, at eye
height (28 units above it).

- **Textures**: textures embedded in the BSP are used first. The others come from the WADs
  in the worldspawn's `wad` key: only the file name is kept (the mapper's folders are
  dropped, as GoldSrc does) and looked up through the search paths, so copy the WADs into
  `valve/`. A texture that cannot be found is drawn as a magenta and black checker, with one
  warning in the log. `disconnect` unmounts the map's WADs again, but not the ones added with
  `wad_add`.
- **Sky**: the worldspawn's `skyname` (default `desert`) names six TGA images,
  `gfx/env/<skyname>rt.tga`, `bk`, `lf`, `ft`, `up` and `dn` (24 or 32 bits, plain or
  run-length encoded), loaded through the search paths. They are drawn as a cube around the
  camera before anything else, with the engine's side layout: `rt` faces +X, `lf` -X, `bk`
  +Y, `ft` -Y, the top of every wall image is up, and the top of `up` faces -X. Faces with the
  `sky` texture are not drawn themselves: they only write depth, so the sky shows through them
  and hides whatever lies behind them. Missing images are drawn in a flat colour, with one
  warning listing them.
- **Animated textures**: `+0name` ... `+9name` are the frames of an animation, shown at 5 frames
  per second (each frame for 0.2 s) on one clock, so every face of the animation shows the same
  frame whichever one it names. `+aname` ... `+jname` are a second frame set: a brush entity
  with a non-zero `frame` key shows the other set (for example a button that is switched on).
  `-0name` ... `-9name` are random tiling variants: each face keeps one variant, picked from a
  fixed table by its position in texture space, so large floors do not repeat. As in GoldSrc,
  only the frames in the map's own texture list count, and they must be numbered without gaps
  (frames after a gap are left out, with a warning).
- **Gamma**: `gamma` (default 2.5, 1.8 to 3), `brightness` (0 to 2, default 0), `texgamma`
  (2.0) and `lightgamma` (2.5) follow GoldSrc's gamma tables: textures are raised to
  `texgamma / gamma`, lightmaps are turned into linear light with `lightgamma`, lifted in the
  dark range by `brightness`, then put back with `1 / gamma`. They are applied in the pixel
  shaders, so a change shows on the next frame.
- **Lighting**: every face's lightmap goes into one atlas texture (one layer per light style
  slot), and up to four light styles per face are added together in the pixel shader with
  each style's current brightness. Styles 0 to 12 are the standard GoldSrc patterns (flicker,
  pulse, candle, strobe ...), animated at 10 letters per second; `light` and `light_spot`
  entities with a `style` of 32 or more set their style from their `pattern` key (or switch
  it off with spawnflag 1), and a use switches them. `lightstyle <n> [pattern]` shows or
  changes a style. As in
  GoldSrc, the light is doubled and clamped (overbright), so a lightmap value of 128 shows a
  texture at its full brightness.
- **Visibility**: the leaf the camera is in decides, through the map's PVS, which leaves are
  drawn; nodes and leaves outside the view are skipped as well, and faces turned away from
  the camera are not sent to the GPU. `r_novis 1` ignores the PVS. `r_speeds 1` shows the
  drawn faces, leaves and draw calls in the top-left corner and logs them when they change.
- **Brush entities** (`func_wall`, `func_door` ... any entity with `"model" "*N"`) are drawn at
  their `origin` and `angles` (see [Entities](#entities)). `rendermode` 0 (normal) and 4 (solid) are opaque, 2 (texture)
  blends with `renderamt` as the opacity and 5 (additive) adds the brush times `renderamt`.
  The transparent texels of `{` textures are cut out in every mode. Translucent brushes are drawn
  without their lightmap and after everything else, as in GoldSrc. `trigger_*` brushes are
  not drawn.
- `fov` (default 90) is the horizontal field of view on a 4:3 screen; wider windows keep its
  vertical angle and see more to the sides. `r_lightmap 1` draws the lighting without textures.

### Walking and the free camera

On a map the player walks: it appears at `info_player_start` (eye 28 units above its origin)
and moves as in GoldSrc's player movement, colliding with the world and the solid brush
entities through the map's clip hulls (standing (-16 -16 -36)..(16 16 36), crouching
(-16 -16 -18)..(16 16 18)). The mouse looks around (scaled by `sensitivity`) while the console
is closed and the window has focus. `+forward`, `+back`, `+moveleft` and `+moveright` walk,
`+jump` jumps, `+duck` crouches (to a 12-unit eye height, at a third of the speed) and `+speed`
walks slowly. Movement runs at a fixed 100 commands per second whatever the frame rate, and the
eye is interpolated between them. Steps up to `sv_stepsize` are walked up, slopes steeper than
about 45 degrees (a ground normal below 0.7) cannot be stood on, and running into walls slides
along them.

| Cvar | Default | |
|------|---------|-|
| `sv_maxspeed` | 320 | fastest walking speed |
| `sv_accelerate`, `sv_airaccelerate` | 10, 10 | acceleration on the ground and in the air (the air adds at most 30 units/s along the wish direction per command, which is what air strafing uses) |
| `sv_friction`, `edgefriction` | 4, 2 | ground friction, and its multiplier near a drop |
| `sv_stopspeed` | 100 | below this, friction stops the player as if it moved this fast |
| `sv_gravity` | 800 | a jump is `sqrt(2 * 800 * 45)` up, so it reaches 45 units |
| `sv_stepsize` | 18 | |
| `sv_maxvelocity` | 2000 | per axis |
| `cl_forwardspeed`, `cl_backspeed`, `cl_sidespeed` | 400 | speeds the buttons ask for (`sv_maxspeed` caps them); saved |
| `cl_upspeed`, `cl_movespeedkey` | 320, 0.3 | `+moveup`/`+movedown` speed (swimming, flying), and the `+speed` scale; saved |

Brush movers (`func_door` and the like) carry a player standing on them and push one they move
into by the same amount; a mover that cannot push the player out of its way (against a wall)
stops until it can, rather than reversing or hurting it. Turning movers do not carry the player
round. Water, ladders and fall damage are not handled yet.

`noclip` switches to the free camera and back: it flies through walls, `+forward`, `+back`,
`+moveleft`, `+moveright`, `+moveup` and `+movedown` (and `+jump` and `+duck`) moving it at
`noclip_speed` units per second. Switching back, the player walks on from where the camera is.

W, S, A, D, Space (`+jump`), Ctrl (`+duck`) and Shift (`+speed`) are bound by default while the
movement commands are unbound. A `config.cfg` saved before the player walked has Space and Ctrl
on `+moveup` and `+movedown`; those two are moved to `+jump` and `+duck` (Shift to `+speed` if
free), unless the player bound the keys to something else.

`getpos` prints the eye's position and angles as a `setpos x y z;setang pitch yaw roll` line,
which can be pasted back to return to the same view, for example for comparable screenshots.
`setpos` puts the player there, eye at that point, crouching if there is no room to stand.

### Entities

Every entity of the map's entity lump is spawned when the map loads: worldspawn is entity 0,
the player entity 1 (class `player`), then the map's entities in file order. Each keeps all its
keys in order, and the common ones (`origin`, `angles`/`angle`, `model`, `targetname`,
`target`, `rendermode`, `renderamt`, `rendercolor`, `scale`, `sequence`, `frame`,
`framerate`, `skin`, `body`, `spawnflags` ...) are also read into fields. A class name the
engine and the game do not know keeps a plain entity with its keys, which still draws its
model, so a map made for any game loads; the classes without code are listed once in the log
when the map loads. Models: `*N` is brush model N of the map, `.mdl` a studio model and
`.spr` a sprite, drawn in the world facing the camera (`rendermode`, `renderamt`,
`rendercolor` and `scale` apply).

Entities run on the engine's fixed 60 Hz tick: `think` at `nextthink`, `touch` when the
player's box enters a trigger or the player runs into a solid entity, and `use` from targets.
The player entity is where the walking player is (its origin the centre of the standing or
crouching box, its angles the view), moved after every movement command; in `noclip` it
follows the flying camera and still touches triggers.
Firing a target (`target`, with `delay` and `killtarget`) uses every entity of that
`targetname`, as GoldSrc's game DLL does. Movers (`func_door`) run on their own clock, which
only advances while they move. The engine's classes:

| Class | What it does |
| --- | --- |
| `worldspawn`, `info_player_start`, `info_player_deathmatch`, `info_target`, `info_null` | the world, spawn points (the first `info_player_start` places the camera), a target, nothing |
| `light`, `light_spot`, `light_environment` | switchable light styles (32 and up); `light_environment` sets `sv_skycolor_*` and `sv_skyvec_*` |
| `func_wall`, `func_illusionary`, `func_wall_toggle` | brush entities; a use switches a `func_wall`'s texture frame, hides or shows a `func_wall_toggle` |
| `func_door` | slides along `angle` at `speed` by its size less `lip`, waits `wait` seconds (-1 stays open), fires its targets when open, turns back when the player blocks it (unless `wait` is -1); touch opens it unless it has a name |
| `trigger_once`, `trigger_multiple` | invisible brush or `mins`/`maxs` box that fires its targets when the player enters it |
| `trigger_relay`, `multi_manager` | pass a use on (`triggerstate`); fire every key as a target after its value in seconds (`name#2` fires a name twice) |
| `env_sprite`, `cycler_sprite` | animated sprite at `framerate`; a named `env_sprite` starts off unless spawnflag 1, and a use switches it |
| `cycler`, `env_model` | studio model playing `sequence`; a use stops/starts a `cycler`, hides/shows an `env_model` |
| `scripted_sequence`, `aiscripted_sequence` | a use makes the monster named `m_iszEntity` play `m_iszPlay` once, then it idles again (no AI, no walking to the script) |

**Class defaults**: Half-Life maps leave out the model of monsters, items and weapons because
the game code sets it. The engine has a built-in table of those classes (model, box, whether
it is a monster and drops to the floor), so a `monster_scientist` or `weapon_crowbar` shows
its model from the game folder without an FGD. Monsters drop to the floor, face their angles
and loop an idle picked by activity with a fixed seed per entity; items drop to the floor. A
map's `model` key, then the FGD, then an entry `Game.dll` sets win over the table, and a
`Game.dll` class for the name replaces the behaviour. A model file that is missing is logged
once and its entities are kept. See [docs/entities.md](docs/entities.md).

Game classes are registered by `Game.dll` through the EngineAPI and win over the engine's of
the same name; after a hot reload their entities are spawned again from their keys (what
their spawn functions made the first time is removed, as spawning them makes it again). The demo
game registers `game_spinner`, a model that turns about its up axis at `speed` degrees per
second (a use stops and starts it). It first drops onto whatever is below it with
`TraceLine_a`, as an example of the game using the collision traces.

**FGD files**: every `.fgd` at the top of a game folder is read at start-up, and `fgd_load
<file>` reads more (Valve format: `@BaseClass`, `@PointClass`, `@SolidClass`, `base()`,
`size()`, `color()`, `studio()`, `sprite()`, `iconsprite()`, keys with defaults, choices and
flags, `@include`, `//` comments). They supply what an editor shows but a map may leave out:
a point entity without a `model` key gets the class's `studio("...")` model, its `size()`
becomes the bounds, and missing keys take their default values (except `spawnflags`: editors
leave it out when no flag is ticked, so a missing one stays 0). `fgd_classes [filter]` lists
the classes read.

Console: `ent_list [classname]` lists the entities (index, class, name, model, origin),
`ent_info <index>` prints one with all its fields and keys (those an FGD or the class defaults
filled in are marked), `ent_info <classname>` prints an FGD class and its class defaults, `ent_fire <targetname> [on|off|toggle|set]` uses
every entity of that name, `ent_create <classname> [key value ...]` spawns one 64 units in
front of the camera, facing it, and `ent_remove <index>` removes one. `developer 1` logs the
keys an FGD filled in and the entities `killtarget` removes.

### Test map

`tools/make_test_bsp.py` writes `test_box.bsp`, a closed room split into 40 leaves with a
`func_door`, generated lightmaps (colour gradients across every face, so their alignment is
easy to check) and a made-up visibility table where each leaf only sees the three leaves on
either side. The end walls are an animated lava texture (red `0`, yellow `1` and magenta `2`
frames, plus a green `A` alternate frame), the floor uses two random tiling variants (light
and dark tiles), a `func_wall_toggle` with the `{fence` texture stands across the room, the
ceiling is sky and light entities set styles 32 (flickering) and 33 (off). Every sky side has
its own colour and its name written on it, with a white bar along the image's top edge, so
the orientation of each side can be checked. Between the player start and the fence stand
two `cycler`s with the test studio model (see [Studio models](#studio-models)), the second
with skin 1, body 1 and half the frame rate, and a `monster_scientist` and a `weapon_crowbar`
without a `model` key, which get theirs from the class defaults (synthetic models written by
`make_test_mdl.py`): the scientist drops to the floor and idles, and walking back into the
`trigger_once` behind the player start makes it wave (a `scripted_sequence`). Walking up to the fence, which blocks the whole room, enters a
`trigger_once` that fires a `multi_manager`: the fence disappears and an `env_sprite` appears at once, and the
door slides open half a second later (`ent_fire relay` does the same). Behind the fence stand
a `monster_oldsrc_test` without a `model` key, which shows the model `oldsrc_test.fgd` gives
it, a `game_spinner` and an always animating additive sprite. West of the player start is
a movement course, used by `MovementTest`:

- stairs of 16-unit steps up to a 48-unit landing (north side, y 64..128);
- a ramp of about 27 degrees up to a 32-unit plateau (south side, y -128..-64), and next to
  the plateau a steep ramp of about 63 degrees, too steep to stand on;
- a 40-unit ledge, to be jumped onto (y 0..64);
- a beam whose underside is 40 units above the floor (y -64..0): too low to walk under
  standing, high enough to crouch under. It is 40 rather than 36 because a crouching player is
  36 units tall and the clip hulls keep it 1/32 unit off the floor, so a 36-unit gap would be
  exactly the player's height and not passable.

The map's clip hulls (1 to 3) are built the way a map compiler builds them: every brush is
grown by the hull's box (each plane pushed out by the box's extent along its normal, plus the
axis-aligned bevel planes of the grown box) and the hull is the union of the grown brushes,
written as a chain of clipnodes per brush (inside every plane of a brush is solid, outside any
of them goes on to the next brush). The room's walls are expanded the same way.

It also writes `oldsrc_test.wad`, the WAD the map names, the sky images, the cyclers' model
files in `models/`, a copy of `tools/oldsrc_test.fgd` and a manifest that `BspParseTest`
compares the parser with:

```
python tools/make_test_bsp.py test_assets
copy test_assets\test_box.bsp oldsrc\x64\Release\valve\maps\
copy test_assets\oldsrc_test.wad oldsrc\x64\Release\valve\
xcopy /s /i test_assets\gfx oldsrc\x64\Release\valve\gfx
xcopy /s /i test_assets\models oldsrc\x64\Release\valve\models
copy test_assets\oldsrc_test.fgd oldsrc\x64\Release\valve\
copy test_assets\*.spr oldsrc\x64\Release\valve\
Launcher.exe +map test_box +r_speeds 1
```

`--wall-rendermode`, `--wall-renderamt`, `--wall-texture` (for example `{grate`, which is in
the WAD, or `+0lava`), `--wall-frame` (1 shows the alternate frames) and `--name` write
variants of the map for testing the brush entity render modes (with `--wall-class func_wall`,
since only the door gets its keys). `--wall-class func_breakable --wall-angles "20 0 0"` turns
the first wall, to check brush entity angles: a `func_wall` has
its angles cleared, a `func_breakable` keeps pitch and roll, and without an origin brush it
turns about the map origin. A positive pitch lowers its +X end, unlike a studio model's.

## Studio models

GoldSrc studio models (`.mdl`, version 10) are drawn in the 3D view. A model is loaded once
through the search paths, together with the files GoldSrc keeps next to it: `<name>T.mdl` when
the model has no textures of its own, and `<name>01.mdl`, `<name>02.mdl` ... for its sequence
groups (or the file name the group stores). Each placed copy (an instance) has its own
sequence, frame, skin and body.

- **Map entities**: every entity whose `model` key ends in `.mdl` (`cycler`, `env_model`,
  monsters ...) is drawn at its `origin` and `angles`, with the keys `sequence`, `frame`
  (where the sequence starts: 0 is its first frame, 256 its last, as GoldSrc reads the key),
  `framerate` (1 = the sequence's own speed), `skin`, `body` and `scale` (0 = 1). A
  `rendermode` other than 0 draws the whole model blended at `renderamt` (0..255) opacity, after
  the translucent brush entities and without writing depth: 3 (glow) and 5 (additive) add it to
  the screen, 1, 2 and 4 mix it in, and `renderamt` 0 hides it. Entities
  without a model key draw nothing; the game code that would give monsters their models does
  not exist yet.
- **Animation**: a sequence advances at its frames per second times the instance's framerate.
  Looping sequences wrap at their last frame (which `studiomdl` writes as a copy of the
  first), the others stop on it. Bone positions and rotations are blended between the two
  frames around the current time, so slow sequences stay smooth.
- **Textures**: uploaded from their own palettes, with mipmaps unless flagged `nomips`.
  Masked textures cut out palette index 255, additive ones are added to what is behind them
  (drawn after everything opaque, without writing depth), chrome textures take their
  coordinates from the normals as seen from the camera (GoldSrc's spherical chrome mapping),
  flat-shaded ones skip the directional shading and fullbright ones ignore the light. A
  missing texture file shows as a magenta checker.
- **Skinning** runs on the GPU: each instance sends its bone matrices (up to 128, GoldSrc's
  limit) in a constant buffer and the vertex shader moves every vertex and normal with its
  bone, so a model costs one constant buffer update plus one draw per mesh.
- **Lighting** follows GoldSrc's studio lighting: the light comes from the lightmap of the
  first surface below the model's origin (all its light styles, animated), which gives an
  ambient part (at most 128) and a shading part (the two together at most 255) and the light's
  colour. The light falls straight down; faces turned away lose the shading part with
  GoldSrc's lambert wrap of 1.5, so they darken gradually. Lit this way the top of a model
  shows the same brightness as the floor it stands on, until the floor saturates. Approximations: the sky direction
  (`sv_skyvec`) and dynamic lights are not used yet. Without a map models get a fixed grey
  light.
- Models are drawn after the opaque brushes and before translucent brush entities. `r_lightmap
  1` shows them in white, lit as usual.

Console commands: `mdl_spawn <path> [sequence]` puts a model 64 units in front of the camera,
64 units below it (on the floor under a camera at standing height) and facing it (a name
without a folder is also looked for in `models/`), also without a map; `mdl_list` lists every instance with its owner, sequence and
frame; `mdl_clear` removes the ones `mdl_spawn` made. The game uses models through the
`EngineAPI` (see below).

`tools/make_test_mdl.py` writes the parser test models and, in `models/`, `oldsrc_test.mdl`
with `oldsrc_testT.mdl` and `oldsrc_test01.mdl`: a mast whose top bone turns a full circle in 4
seconds in sequence 1 (`rotate`, stored in the group file), a masked grid panel, a chrome cube,
an additive glow plate, a second skin and a second body.

```
Launcher.exe +map test_box +mdl_spawn oldsrc_test.mdl 1
```

## Console

- Press `~` (the key below Esc) to open and close the console, Esc also closes it. Tab
  completes command and cvar names, Up/Down walk through the history.
- `help`, `cmdlist` and `cvarlist` list what is available (both lists take a filter prefix).
- **cvars**: type the name to print the value, `name value` to set it. Cvars marked `A` in
  `cvarlist` are saved to `config.cfg`. Some useful ones: `fps_max` (0 = no cap, vsync),
  `r_drawfps 1` (frame rate overlay), `sensitivity`, `vid_fullscreen` (borderless; Alt+Enter
  toggles it), `con_maxlines`. The demo game adds `game_sprite`, `game_sprite_scale`,
  `game_background`, `game_wadtexture` and `game_model`, `game_model_origin` and
  `game_model_sequence` (a studio model the game places and turns, through the EngineAPI).
- `vid_size <width> <height>` resizes the window; the window can also be dragged to any size.
- **Commands**: several on one line are separated with `;`, arguments with spaces go in
  double quotes, and `//` starts a comment.
- **Binds**: `bind <key> <command>`, e.g. `bind f5 screenshot` or `bind k "echo a; echo b"`.
  A command starting with `+` also runs its `-` version when the key is released. `unbind`,
  `unbindall` and `bindlist` manage them.
- **Config files**: `exec <file>` runs a script. At start-up the engine runs `config.cfg`
  (binds and archived cvars, written automatically on quit or with `host_writeconfig`), then
  `autoexec.cfg`, which is yours and is never overwritten. Both are looked up through the
  search paths.
- **Screenshots**: `screenshot [name]` saves the next frame, console included, to
  `<game folder>/screenshots/<name>.bmp` (`shotNNNN.bmp` without a name).
- `wad_add <file.wad>` mounts a WAD for texture lookups, `wadlist` lists the mounted ones.
- `map`, `maps`, `disconnect`, `setpos`, `setang` and `getpos`: see [Maps](#maps).
- `mdl_spawn`, `mdl_list` and `mdl_clear`: see [Studio models](#studio-models).
- `ent_list`, `ent_info`, `ent_fire`, `ent_create`, `ent_remove`, `fgd_load` and
  `fgd_classes`: see [Entities](#entities).
- `wait [frames]` pauses the command buffer, `quit` exits (and saves `config.cfg`).
- Sound: `play <sound>` and `playvol <sound> <volume>` (see [Sound](#sound)), `stopsound`,
  `soundlist`, `soundinfo`.

### Command line

```
Launcher.exe [-game <mod>] [-windowed | -fullscreen] [-width <w> -height <h>] [-console] [-nosound] [+command args ...]
```

Every `+command` runs as a console command after `config.cfg` and `autoexec.cfg`, so command
line settings win. Together with `wait` this scripts a whole run, for example:

```
Launcher.exe +exec test.cfg +wait 60 +screenshot test +quit
```

## Sound

Sounds are `.wav` files under `sound/` in the game folders, loaded through the file system on
first use and then kept: 8 or 16-bit PCM, mono or stereo, any sample rate. Names are relative to
`sound/` and `.wav` may be left out, so `play test_tone` plays `valve/sound/test_tone.wav`. A
file with a cue point (as the GoldSrc tools write them) plays up to the cue once and then loops
from there, to the end or to the length of the cue's "mark" label; other sounds loop only when
the game asks for it.

Sounds play on `snd_maxchannels` channels (32 by default). When all are busy, a new sound takes
over the channel of the quietest one, or is dropped if every playing sound is louder; loops the
game started are never taken over, even when out of earshot. Volume
fades with distance the GoldSrc way: `1 - distance * attenuation / 1000`, so a normal sound
(`ATTN_NORM`, 0.8) is silent at 1250 units; it is panned towards the ear on its side. Sounds are
heard from one listener. While a map is loaded the camera sets it every frame (position and
forward/right/up vectors), before the game's tick, so a game calling `SetListener_a` in its tick
still decides; without a map, `snd_listener <x> <y> <z> [yaw]` or the game moves it.

- `volume` (saved) is the master volume. `snd_show 1` lists the playing channels in the
  top-left corner (level of each ear, playback position, time played); `snd_show 2` also logs every
  start, loop, steal and stop. `soundinfo` prints the output device and every channel.
- `-nosound`, or `nosound 1` in the console, sends the output to miniaudio's null device:
  sounds still play, loop and end in real time, but nothing is heard. Use it for automated runs.
  Switching it at runtime carries the playing sounds over to the new output where they were.
- The demo game's `game_sound "<sound> [x y z]"` loops a sound at that position, through the
  same EngineAPI calls (`PrecacheSound_a`, `EmitSound_a`, `StopSound_a`) entities will use.

A silent scripted check of the whole path, with the assets from `make_test_assets.py`:

```
Launcher.exe -nosound +volume 0 +snd_show 2 +play test_loop +game_sound "test_tone 0 300 0" +wait 120 +soundinfo +quit
```

## Game.dll and hot reload

The engine never loads `Game.dll` itself but a copy of it (`Game_loaded_<n>.dll` in the same
folder), so the original stays unlocked. Leave the engine running, rebuild the `Game` project,
and about a second after the new `Game.dll` is written the engine loads it, calls
`Game_Shutdown` on the old one and `Game_Init` on the new one. If the new DLL cannot be
loaded, the old game keeps running and the engine retries on the next change. Game cvars and
callbacks are re-registered by the new DLL; textures, sprites, models and model instances it
forgot to free are released by the engine.

A game DLL exports `GetGameInfo`, `Game_Init`, `Game_Update`, `Game_Render` and
`Game_Shutdown` (see `shared/api.h`). `Game_Update(dt)` runs at a fixed 60 ticks per second,
however fast or slow the frames are; `Game_Render(alpha)` runs once per frame with the
fraction of a tick since the last update, for interpolation.

### EngineAPI version check

Everything the game calls in the engine goes through the `EngineAPI` table of function
pointers in `shared/api.h`. It only uses plain C types and opaque texture, sprite, model and
sound handles, so no STL containers, D3D11 or miniaudio objects cross the DLL boundary.
Entities cross it as `EntityHandle`s (slot index and a serial that changes when the slot is
freed, so a stale handle is refused): `RegisterEntityClass_a`, `SpawnEntity_a`,
`FindEntityByClassname_a`/`ByTargetname_a`, the key, origin, angles, model and render
getters and setters, `SetEntityThink_a`/`Touch_a`/`Use_a`, `FireTargets_a` and
`GetEntityTime_a`, and the collision traces below (version 9).

Before calling anything else the engine calls the game's `GetGameInfo`, which reports the
`ENGINE_API_VERSION` and `sizeof(EngineAPI)` the game was compiled with. If either differs
from the engine's, the DLL is refused with a message in the log ("rebuild Game") instead of
crashing later through a stale table. Bump `ENGINE_API_VERSION` whenever `EngineAPI` or the
game exports change.

### Collision traces

`TraceLine_a`, `TraceHull_a`, `TraceBox_a` and `PointContents_a` trace through the loaded map
with the same clip hull code as the player: a point (hull 0), one of the four hulls, or any
box, which uses the hull its size fits, as GoldSrc's traces do. The `TraceInfo` result has the
fraction of the move done, where it stopped, the plane hit, whether it started or stayed in
solid, and which brush model and entity were hit (`hitEntity`: worldspawn for the world).

What blocks comes from the entity system: the world and every `SOLID_BSP` brush entity where
it is now, so a `func_door` blocks wherever it has moved to and a `func_wall_toggle` only while
it is on; `func_illusionary`, `func_water`, `func_ladder` and triggers never block
(`World_SetSolidsProvider` in `oldsrc/WorldCollision.h`).
