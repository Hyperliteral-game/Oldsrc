# Testing

oldsrc is tested in two ways:

- **Console test programs** in `Tests/`. Each one compiles the engine's own source files
  (no `oldsrc.dll`, no window, no audio device) and checks one subsystem. They are
  deterministic: every random input comes from a fixed seed.
- **Scripted engine runs**: `Launcher.exe` started with `+command` arguments that load a map,
  wait, take a screenshot and quit.

The test inputs come from Python generators in `tools/`. They write GoldSrc-format files
whose every pixel, sample and value is made up, so they can be shared and committed to
tests freely. Never use Valve assets in tests.

See [building.md](building.md) for the solution itself, and [formats.md](formats.md) for the
file formats the parsers read.

## Quick start

From the repository root, after building `Debug|x64` (or `Release|x64`) of `oldsrc/oldsrc.sln`:

```bat
python tools/make_test_assets.py
python tools/make_test_bsp.py --second-map test_box2 --ai-map test_ai --people-map test_people
python tools/make_test_mdl.py

oldsrc\x64\Debug\Tests\ParserFuzz.exe test_assets
oldsrc\x64\Debug\Tests\SoundTest.exe test_assets
oldsrc\x64\Debug\Tests\EntityTest.exe tools\oldsrc_test.fgd
oldsrc\x64\Debug\Tests\MovementTest.exe tools\out\test_box.bsp
oldsrc\x64\Debug\BspParseTest.exe tools\out\test_box.bsp tools\out\test_box.manifest.txt
oldsrc\x64\Debug\MdlParseTest.exe tools\out
oldsrc\x64\Debug\Tests\CombatTest.exe tools\out
oldsrc\x64\Debug\Tests\WeaponTest.exe
oldsrc\x64\Debug\Tests\ConfigTest.exe config
oldsrc\x64\Debug\Tests\AiTest.exe tools\out\test_ai.bsp tools\out\test_box.bsp
```

Every program returns exit code 0 when all its checks pass and prints `FAIL...` lines for
the checks that did not.

## Test projects

All ten projects are in `oldsrc/oldsrc.sln` and build with the rest of the solution. They are
C++ console applications (toolset v143, `x64`).

| Project | Output | Engine sources compiled in | AddressSanitizer in Debug |
| --- | --- | --- | --- |
| `ParserFuzz` | `oldsrc/x64/<Config>/Tests/ParserFuzz.exe` | `WadGS.cpp`, `SprGS.cpp`, `Tga.cpp` | yes |
| `SoundTest` | `oldsrc/x64/<Config>/Tests/SoundTest.exe` | `WavGS.cpp`, `Miniaudio.cpp` (+ `SoundSpatial.h`) | yes |
| `EntityTest` | `oldsrc/x64/<Config>/Tests/EntityTest.exe` | `Entity.cpp`, `EntityClasses.cpp`, `EntityDefaults.cpp`, `EntityHelpers.cpp`, `EntityMonsters.cpp`, `EntityScripts.cpp`, `ScriptMachine.cpp`, `Fgd.cpp` | yes |
| `MovementTest` | `oldsrc/x64/<Config>/Tests/MovementTest.exe` | `BspGS.cpp`, `Collision.cpp`, `PlayerMove.cpp` | no |
| `BspParseTest` | `oldsrc/x64/<Config>/BspParseTest.exe` | `BspGS.cpp` | no |
| `MdlParseTest` | `oldsrc/x64/<Config>/MdlParseTest.exe` | `MdlGS.cpp` | no |
| `CombatTest` | `oldsrc/x64/<Config>/Tests/CombatTest.exe` | `Damage.cpp`, `Entity.cpp`, `EntityClasses.cpp`, `EntityDefaults.cpp`, `EntityMonsters.cpp`, `Fgd.cpp`, `MdlGS.cpp`, `StudioHitbox.cpp`, `SurfaceMaterial.cpp` | yes |
| `WeaponTest` | `oldsrc/x64/<Config>/Tests/WeaponTest.exe` | `Game/WeaponLogic.cpp` | yes |
| `ConfigTest` | `oldsrc/x64/<Config>/Tests/ConfigTest.exe` | `Game/Config.cpp`, `GameConfig.cpp`, `MonsterClasses.cpp`, `AiRelations.cpp`, `WeaponLogic.cpp` | yes |
| `AiTest` | `oldsrc/x64/<Config>/Tests/AiTest.exe` | `Game/Ai*.cpp` (all but `Ai.cpp`), `BspGS.cpp`, `Collision.cpp` | yes |

`<Config>` is `Debug` or `Release`. The eight projects that set
`<OutDir>$(SolutionDir)$(Platform)\$(Configuration)\Tests\</OutDir>` stay out of the folder the
engine runs from. `BspParseTest` and `MdlParseTest` do not set `OutDir`, so they land next to
`Launcher.exe`.

### Exit codes

| Program | 0 | 1 | 2 |
| --- | --- | --- | --- |
| `ParserFuzz`, `SoundTest`, `EntityTest` | all checks passed | at least one failed | - |
| `MovementTest` | all checks passed | a check failed, or the map could not be loaded | - |
| `BspParseTest` | all checks passed | a check failed, or the map did not parse | missing arguments, or a file could not be read |
| `MdlParseTest` | all checks passed | at least one failed | an input file is missing |
| `CombatTest`, `WeaponTest`, `AiTest` | all checks passed | at least one failed | - |

### ParserFuzz

Robustness test for the WAD3, SPR and TGA parsers (`oldsrc/WadGS.cpp`, `oldsrc/SprGS.cpp`,
`oldsrc/Tga.cpp`). WADs go through `Wad3_ReadDirectory` and `Wad3_ReadTexture`, the same code
the engine's WAD manager runs on files on disk.

```
ParserFuzz [folder written by make_test_assets.py]
```

What it does, in order:

1. Builds the same files as `make_test_assets.py` in memory (`test.wad`, `test_normal.spr`,
   `test_additive.spr`, `test_indexalpha.spr`, `test_alphatest.spr`) and checks that they parse
   to the expected images.
2. With a folder argument, compares each in-memory file byte for byte with the file of the
   same name in that folder. This keeps the C++ and Python builders in step.
3. Parses every truncation of every file.
4. Applies 4000 random changes of 1 to 8 bytes to each file (seed `20261216`).
5. Parses 3000 buffers of random garbage.
6. Parses hand-made hostile header values and WADs with duplicate lump names.
7. Runs the TGA tests: 4 layouts, truncations, byte changes and header extremes.
8. Parses the valid files again, to show the parsers keep no hidden state.

A parser may reject any broken input, but must never crash, throw, or return an image whose
sizes disagree with its pixel data. The test replaces the global `operator new`: any single
allocation above 64 MB (`kMaxAllocation`) throws `std::bad_alloc` and is reported as a
failure. Such a size can only come from a corrupt header that was trusted before it was
checked. The last line is `PASSED: <n> parser inputs, 0 failures` or `FAILED: ...`.

### SoundTest

Checks the sound code that does not need an audio device:

- the WAV parser (`oldsrc/WavGS.cpp`): the four WAVs of `make_test_assets.py`, built in memory,
  must parse with the right format, frame count and loop points. A cue point without a `mark`
  label loops to the end, a cue at the very end does not loop, and float, 24-bit, 6-channel
  and wrong block-align files are refused;
- robustness: every truncation, 3000 random changes of 1 to 8 bytes per file (seed `20261216`),
  chunk sizes near 4 GB, a null buffer and a WAV without chunks. A changed or cut file may still
  parse, but its sizes must agree with its data;
- the distance and panning math (`oldsrc/SoundSpatial.h`): the GoldSrc fade
  `1 - dist * attn / 1000` and the per-ear gains;
- an offline mix through miniaudio (`noDevice = MA_TRUE`, so nothing is ever heard): the gains
  miniaudio really applies, the cue loop (intro once, then only the loop, never the tail), and
  that a one-shot sound ends.

```
SoundTest [folder written by make_test_assets.py]
```

With a folder, each in-memory WAV is compared with `<folder>/sound/<name>.wav`. The last line is
`PASSED: 0 failures` or `FAILED: <n> failures`.

### EntityTest

Runs the FGD parser and the entity system without a window, renderer or file system. A small
host (`EntityHost`) supplies the bounds of three brush models shaped like the test map's. For
the class defaults tests it also answers `studioSequences` with made-up sequence lists (a
scientist with two `ACT_IDLE` sequences, one not looping) and `traceBox` with a floor and a
brush, so no model or map file is read.

```
EntityTest [path to tools/oldsrc_test.fgd]
```

Test functions, in the order `main` calls them:

| Function | Checks |
| --- | --- |
| `TestFgdParse`, `TestFgdInclude` | inheritance, helpers, defaults, choices, flags, `@include`, comments, error recovery |
| `TestFgdFuzz` | every truncation of a valid FGD, 3000 random mutations (seed `12345`), hostile inputs, 100000 nested `[` and a 100000-character string: errors are allowed, crashes and hangs are not |
| `TestFgdFile` | only with the argument: the file loads without errors and `monster_oldsrc_test` gets `models/oldsrc_test.mdl` and a size |
| `TestKeyValues`, `TestHandles` | keyvalues, entity handles, slot reuse and stale handles |
| `TestFiringOrder`, `TestDelayAndKill` | target firing order (`multi_manager`, `trigger_relay`), `delay`, `killtarget` |
| `TestTriggers`, `TestBrushTrigger` | triggers touched by a box, brush triggers only where the brush is |
| `TestChangeLevel` | `trigger_changelevel`: the player walking in asks the host (`EntityHost::changeLevel`, recorded by the test) once with `map`, `landmark`, `changetarget` and `changedelay`, and fires its own target; it does not ask again while the player stays inside, only after the player left and came back; a player standing in one from the start (where it arrived) does not set it off until it has left; spawnflag 2 ignores touches but a use changes the level; no `map`, no request; `info_landmark` is a named point; `fireanddie` fires its target `delay` after the first tick and goes away |
| `TestDoorAndToggle`, `TestBlockedDoor` | a door's travel on its own clock, `func_wall_toggle`, a door blocked by something it cannot push |
| `TestGameReload` | game classes spawned again after a reload, without doubling children |
| `TestFgdDefaults` | FGD defaults applied at spawn; a missing `spawnflags` stays 0 |
| `TestClassDefaults` | the built-in model and box of a monster, weapon and item without a `model` key; items, weapons and corpses not animated (`framerate` 0), monsters animated; `item_airtank` staying with its own box; the HEV corpse's body 1; the precedence map > FGD > `Game.dll` entry > built-in; a game entry adds a class and is forgotten when the game unloads; `weapon_tripmine`'s and `monster_tripmine`'s fixed body and sequence, `ammo_egonclip`, an animated Xen plant; `monster_generic`'s box by model; unknown classnames unchanged; after a game reload, the entities on the map take the new game's entries, and the built-in ones back when it has none |
| `TestIdleChoice` | the idle is picked among `ACT_IDLE` sequences by weight (4000 seeds), the same one for the same entity on every load, the fallbacks (a sequence named like idle, else 0), sequence durations, a non-looping idle picked again when it ends, a looping idle that may fidget at the end of a pass and goes on without a restart otherwise, a fidget always followed by the heaviest idle, a `body` of -1 picking a head, Luther's skin, a corpse's `pose`, the sitting scientist's five poses, a missing model keeping the entity |
| `TestDropToFloor` | a monster dropping onto a brush below and onto the floor, a swimming monster staying, an item dropping, entities with nothing below or stuck in a solid staying, a monster half a unit into the floor lifted onto it, an item not lifted |
| `TestScriptedSequence` | a use plays `m_iszPlay` (any case) for its length, then the monster idles again and the script fires its target and goes; a repeatable script found by classname within the radius, with `m_iszIdle` until used; a missing sequence ends at once; a script finding a monster that spawned later; a repeatable script whose monster was removed mid-action playing again |
| `TestScriptMachine` | the script state machine ([scripted-sequences.md](scripted-sequences.md)) on a made-up actor that only logs what it is asked: walk, run, instant, in place and turn up to the action, the walk failing, refused or timing out, repeat 3, repeat 0 until used again, damage with and without flag 32, the actor removed, dead, dead with flag 256, leave corpse, no actor yet, wait till seen, an idle held until the first use, start by itself, a missing action, a use from the begin target |
| `TestScriptEntities` | the script entities on class-defaults monsters: walking to a mark (the walk cycle, arrival on the place and angle, the action, the begin and end targets, the idles after), running faster, instant, turn, no script movement, `m_iszMoveTarget` an `info_node`, targeting by class with `*` and a radius (nearest living free monster, one a script holds skipped, a waiting script taking a freed one), two passes and a loop ended by a use, the monster removed or dead mid-walk (cancel target), continue on death, a wall in the way (given up), a walk with collision staying on the floor, leave corpse, start on spawn, `trigger_auto` through a relay |
| `TestScriptHelpers` | `trigger_auto` (once, use type, remove), `monstermaker` (total, limit of living children, child keys and name, target per monster, cyclic, toggled on and off, a spot inside a wall, flag 16), `scripted_sentence` (sample, volume, target after the duration, refire lock, waiting for a busy speaker, interrupt, fire once, no speaker) |

Entities run at a fixed tick of 1/60 s (`kTick`). The class `test_recorder` records the
order in which uses arrive. The last line is `EntityTest: all checks passed` or
`EntityTest: <n> check(s) failed`.

### MovementTest

Runs the player movement (`oldsrc/PlayerMove.cpp`) and the collision traces
(`oldsrc/Collision.cpp`) on the test map from `make_test_bsp.py`, at a fixed 100 commands per
second (`kTick = 0.01`), without a window.

```
MovementTest [test_box.bsp]
```

Without an argument it loads `..\valve\maps\test_box.bsp` relative to the folder of the
executable, which is `oldsrc\x64\<Config>\valve\maps\test_box.bsp`. If the map cannot be
loaded it prints how to write it and returns 1.

| Function | Checks |
| --- | --- |
| `TestTraces` | hull 1 and point traces onto a step, into the fence (brush entity 2), from inside solid, the ramp's plane, `Collision_HullForBox` |
| `TestWalk` | landing, top speed 320 (`sv_maxspeed`), friction stop, walking into the fence, `+speed` at 120 |
| `TestJump` | apex of 45 units, about 0.67 s in the air, holding jump does not jump again |
| `TestStairs` | climbing 16-unit steps to the landing at 48, the ramp to the plateau at 32, sliding off the steep ramp |
| `TestLedge` | the 40-unit ledge stops a walk, a running jump lands on it |
| `TestDuck` | crouching under the beam, staying crouched with no room to stand, crouching in the air |
| `TestAirStrafe` | air strafing gains speed, holding forward in the air does not |
| `TestTunnelling` | 200-unit moves do not pass the 4-unit fence, fast falls stop on the step, 300 fast moves in changing directions never end inside a wall or outside the room |
| `TestLevelChange` | only when the map has a `trigger_changelevel` whose `map` lies next to it (`make_test_bsp.py --second-map`): walking at it from 128 units away reaches it; moved by the landmark offset into the next map (as `ChangeLevel.cpp` does), the player fits there, is outside that map's `trigger_changelevel` and still walking; walking back reaches that one, and back on the first map the player fits and is outside the trigger it came through |

Each check prints an `ok:` or `FAIL:` line with the measured value, so a failing run shows how
far off it was. The last two lines are `<n> checks, <n> failures` and `PASS` or `FAIL`. The
course coordinates are those of `COURSE` in `tools/make_test_bsp.py`. See [movement.md](movement.md)
for the movement code.

### BspParseTest

Checks the BSP v30 parser (`oldsrc/BspGS.cpp`) against the map written by
`make_test_bsp.py`. The expected values come from the generator's manifest, so the parser's
own math is not used to check itself.

```
BspParseTest <test_box.bsp> <test_box.manifest.txt> [byte flip iterations]
```

The third argument sets the number of byte-flip iterations (default 5000).

Each manifest line is one check:

| Line | Format | Checked with |
| --- | --- | --- |
| `count` | `count <lump> <n>` | the size of each parsed lump |
| `texture` | `texture <i> <name> <w> <h> embedded <mip0..3 sums> <palette sum>`, `texture <i> <name> <w> <h> external`, or `texture <i> - 0 0 missing` | `BspFile::textures` |
| `face` | `face <i> <numEdges> <texMinS> <texMinT> <extentS> <extentT> <width> <height> <numStyles> <offsets...>` | `GetBspFaceLightmapInfo` |
| `facevertices` | `facevertices <i> <x y z>...` | `GetBspFaceVertices`, plus on-plane and winding checks |
| `pvs` | `pvs <leaf> <hex row>` | `DecompressBspPVS` |
| `leafat` | `leafat <model> <x> <y> <z> <leaf>` | `FindBspLeaf` |
| `contents` | `contents <hull> <model> <x> <y> <z> <contents>` | `GetBspHullPointContents` |

The manifest must cover every face and every visible leaf. After the manifest the test checks
the 20 entities (22 for a map written with `--second-map`: the `info_landmark` and the
`trigger_changelevel` follow) and entity-tokenizer edge cases (`ParseBspEntities`), cross references between
lumps, a wrong version and a null buffer. It then parses every truncated length of the file and
every shorter length of each lump in the header (all truncated files must be rejected), and
applies seeded byte flips (seed `20261216`, a quarter of them in the header). Every buffer that
still parses goes through all the query helpers (`Exercise`). The last lines are the check
count and `PASS` or `FAIL`.

### MdlParseTest

Checks the studio model parser (`oldsrc/MdlGS.cpp`) against the fixtures of
`make_test_mdl.py`.

```
MdlParseTest [directory]
```

The directory must hold `test.mdl`, `split.mdl`, `splitT.mdl` and `split01.mdl`. The default is
`tools/out`, relative to the working directory, so run it from the repository root or pass the
folder.

- **Fields**: bones, the bone controller, hitboxes, the attachment, sequence groups, sequences
  and events, the texture, skins, body parts, meshes and triangle commands, compared with the
  generator's model description.
- **Animation**: skinned vertex positions at many frames of `idle` and `spin` (clamped, negative
  and NaN frames included), checked with separate rotation-matrix math, not quaternions. The
  bone controller drives the arm yaw from -45 to +45 degrees.
- **Split model**: textures from `splitT.mdl` and the `spin` sequence from `split01.mdl`. Without
  those files the model still loads without them; a group file with the wrong magic is
  rejected.
- **Bad headers**: empty buffer, wrong magic, version 6.
- **Robustness**: every truncation of each of the four files (all must be rejected) and seeded
  byte flips (4000, 2000, 1000 and 1000 iterations). Every accepted buffer goes through bone
  setup, skinning and triangle conversion (`ParseAndExercise`).

The last line is `<n> checks, <n> failures`.

### CombatTest

Hit box traces, damage, model events and surface materials, from the engine's own sources
(`CombatTest <folder with models/>`, the output of `make_test_mdl.py`).

- Hit boxes of `oldsrc_target.mdl` posed standing: a ray along X at the height of each part meets the head,
  chest, stomach, both arms and both legs (groups 1 to 7) with the expected distance, from above and behind;
  misses (above, beside, short, going away, between the legs); a ray starting inside a box; NaN and infinite
  rays; the hit normal and point.
- The same model turned 180 and 90 degrees and moved, so the arms swap sides and the boxes follow the origin;
  posed in the `death` sequence, so the head is no longer at 66 units, the fallen figure is met along X, and
  halfway through the fall the head has left its place.
- `Hitbox_TraceBox` (the fallback box): hit, miss, start inside, from the other side, parallel outside a slab.
- `Damage_Apply`: partial damage, bad amounts (0, negative, NaN, infinite), death once, overkill, exact kill, an
  entity that cannot be hurt or is removed, handlers that remove the entity, handlers dropped on reload.
  Knockback: moves a walker, not a mover or an entity with `MOVETYPE_NONE`, goes to a hook when one is set, no
  push for 0 knockback, bad direction or a dead entity.
- `StudioEventsBetweenGS`: new sequence, frame 0, two events on one frame, both ends, a non-looping sequence going back,
  a loop wrapping; the real events and the `muzzle` attachment of `v_9mmhandgun.mdl`.
- `SurfaceMaterial_FromTextureName`: first letters, prefixes, case, water, sky, empty and null names.

### WeaponTest

The weapon state machine and settings, from `Game/WeaponLogic.cpp`: draw time blocks attacks, the held button fires
the moment the draw ends, primary and secondary intervals, the primary beating the secondary, empty click, the
reload that follows it, manual reload (full clip, partial, small reserve, reload beating attack), holster cancelling
a reload, ammo pickup limits, the crowbar never running dry, the settings table, and a 20000 step random session
that checks the clip and reserve limits and that rounds are neither created nor lost.

### ConfigTest

```
ConfigTest [config folder]
ConfigTest --write-defaults <folder>
```

The config parser and key tables ([config.md](config.md)), from the game's own sources: the line parser (comments,
quotes, CRLF, byte order mark, too long lines, control characters, the flood limit), typed fields and their ranges,
overriding values in each of the four files, bad keys and blocks with their messages, the reload rule (defaults first,
so a removed line restores the default), and a fuzz run of 6000 random or damaged texts from a fixed seed that checks no
field leaves its range. With a folder, it also checks that the shipped files load with no rejected line, equal the
compiled-in defaults and are exactly what `--write-defaults` writes, and uses them as fuzz seeds.

### AiTest

```
AiTest [test_ai.bsp [test_box.bsp]]
```

The monster AI of [monsters.md](monsters.md), from `Game/Ai*.cpp`, on worlds made of boxes (a test world
implements the `AiWorld` interface with box sweeps). Checks: the relationship table (precedence, wildcards, replacing,
full table, grudges, the default table, the text parser); the view cone, sight lines and a low barrier; noises, hearing
through walls, the ring of events and enemy memory; the brain (alert, combat with the reaction time, expiry timers,
flee, scripted and dead, the score of each intent and the bonus of the current one); picking animations by name and by
hit group; building the walking graph (floors, edges both ways, cell size growth, liquid), path queries (a wall with a
gap, a sealed room, steps, ledges, drops, a search budget too small) and 25 random rooms; the mover (turning, speed
limit, steps, gravity, a ledge it cannot climb, stuck detection, steering round another monster); the people of the second
step (animation patterns for reload and leap, follow and cover scoring, the class numbers, the relations of the guard, the
speech table and its cooldowns, the use toggle and the choice of person to use, the leap arc, the cover search and the guard's
pistol rules). With a map argument
it also builds the graph on `test_ai.bsp`'s real clip hulls (from `make_test_bsp.py --ai-map test_ai`), finds the way
round its wall and walks it; a second map argument (`test_box.bsp`) checks the course's stairs, ledge and beam.

A scripted run of the people (`make_test_bsp.py --people-map test_people`, models from `make_test_mdl.py`): `Launcher.exe
+map test_people +exec <script>.cfg` runs a script that creates a guard, a headcrab and a zombie with `ent_create`, uses the guard (`+use`), and shows
the guard shooting a headcrab, a headcrab leaping at the player and a zombie clawing, with `ai_debug_log 1`.

A scripted run of a script (`make_test_bsp.py --people-map test_people`, `make_test_mdl.py` for the guard's `hop` sequence): `Launcher.exe
+map test_people +exec sc_play.cfg -nosound` creates a `monster_barney`, a `scripted_sequence` with `m_fMoveTo 1` and `m_iszPlay hop`
(its begin and end targets show a sprite each), a `trigger_relay` and then a `trigger_auto` that fires the relay: the
guard walks along its path (`ai_debug_paths 1`) to the mark, turns to its angle, hops, and the end sprite appears. The script is `tools/sc_play.cfg`; copy it to
the game folder (`valve/`) first.

A scripted run of the AI map: `Launcher.exe +map test_ai +exec ai_play.cfg` with a script that enables `ai_debug_log`,
fires the pistol (a noise), waits and takes screenshots shows the monster hearing the shot, walking round the wall
through the gap, seeing the player and attacking.

## AddressSanitizer

`ParserFuzz`, `SoundTest` and `EntityTest` set `<EnableASAN>true</EnableASAN>` in `Debug|x64`
only. Any out-of-bounds read or write in the code under test then stops the program with an
AddressSanitizer report. The tests pass exactly sized copies of every truncated buffer, so a
read one byte past the end is caught.

Details of the Debug configuration of these three projects:

- `BasicRuntimeChecks` is `Default` and `DebugInformationFormat` is `ProgramDatabase`, because
  `/RTC` and edit-and-continue debug information do not combine with AddressSanitizer.
- `LinkIncremental` is `false`.
- A post-build step copies `clang_rt.asan_dynamic-x86_64.dll` from
  `$(VCToolsInstallDir)bin\Hostx64\x64\` next to the executable. The three tests share one
  output folder and may build in parallel, so the copy succeeds if another test already put
  the file there.

`ParserFuzz` and `SoundTest` print `(Debug, AddressSanitizer)` on their first line when built
that way. The Release builds run the same checks without the sanitizer, faster.

To run them from outside Visual Studio, start the executable from its own folder or keep
`clang_rt.asan_dynamic-x86_64.dll` next to it.

## Generators in tools/

All three are Python 3 scripts that use only the standard library. Output folders are
git-ignored: `/test_assets/` in the root `.gitignore`, `out/` in `tools/.gitignore`.

### make_test_assets.py

```
python tools/make_test_assets.py [output_folder]
```

Default folder: `test_assets/` at the repository root.

| File | Content |
| --- | --- |
| `test.wad` | WAD3 with `brick` (opaque) and `{fence` (index 255 transparent) |
| `test_normal.spr` | sprite, texFormat 0 (Normal) |
| `test_additive.spr` | texFormat 1 (Additive), one group of 4 frames |
| `test_indexalpha.spr` | texFormat 2 (IndexAlpha) |
| `test_alphatest.spr` | texFormat 3 (AlphaTest), index 255 cut out |
| `sound/test_tone.wav` | 440 Hz, 16-bit mono 22050 Hz, 0.5 s |
| `sound/test_tone8.wav` | 660 Hz, 8-bit mono 11025 Hz, 0.5 s |
| `sound/test_stereo.wav` | 330 Hz left, 550 Hz right, 16-bit stereo 44100 Hz, 0.5 s |
| `sound/test_loop.wav` | 0.25 s intro, 0.25 s looped part (cue point and `mark` label), 0.1 s of silence that must never be heard |

All images are 64x64. `ParserFuzz` and `SoundTest` build the same bytes in memory; when you
change this script, change the C++ builders too, or the comparison fails. The module also
holds `write_tga`, `write_wad3` and `fence_texture`, which `make_test_bsp.py` imports.

### make_test_bsp.py

```
python tools/make_test_bsp.py [output_dir] [options]
```

Default folder: `tools/out`. It writes:

- `<name>.bsp` and `<name>.manifest.txt` (the manifest for `BspParseTest`);
- `oldsrc_test.wad`, the WAD the map names, with the textures it does not embed (`-0tile`,
  `-1tile`, `{fence`) and `{grate`;
- `gfx/env/oldsrc_testsky<side>.tga` for the six sky sides;
- `models/oldsrc_test.mdl`, `oldsrc_testT.mdl` and `oldsrc_test01.mdl` (through
  `make_test_mdl.write_show_model`), and `models/scientist.mdl` and `w_crowbar.mdl` (through
  `make_test_mdl.write_class_default_models`);
- a copy of `tools/oldsrc_test.fgd`.

| Option | Default | Effect |
| --- | --- | --- |
| `--wall-rendermode N` | not written | `rendermode` of the first wall (0 normal, 2 texture, 4 solid, 5 additive) |
| `--wall-renderamt N` | 255 | `renderamt`, written only with `--wall-rendermode` |
| `--wall-texture NAME` | `brick` | texture of the first wall, for example `{grate` or `+0lava` |
| `--wall-frame N` | 0 | `frame` key; non-zero shows the alternate `+a..+j` frames |
| `--wall-class NAME` | `func_door` | classname of the first wall; only a `func_door` gets the door's keys |
| `--wall-angles "P Y R"` | not written | `angles` of the first wall; it has no origin brush, so it turns about the map origin |
| `--name NAME` | `test_box` | file name of the map and manifest, without extension |
| `--people-map NAME4` | not written | also write `NAME4.bsp`: the same room without the wall, with the player, a pistol and lights only; the monsters are created by the console script. |
| `--ai-map NAME3` | not written | also write `NAME3.bsp`: the room with a full height wall (x 140 to 172, y -128 to 32) leaving a gap at the north end, every slab seeing every other, and only the player, a pistol, two lights and a `monster_aitest` at 380 -70 0 behind the wall. Used by `AiTest` and the AI play test. |
| `--second-map NAME2` | not written | also write `NAME2.bsp` (the same room with other entities) and link both maps with an `info_landmark` + `trigger_changelevel` pair each, to walk from one to the other and back (see `LANDMARK_NAME` in the script) |

The tests use the default map, `--second-map test_box2` for `MovementTest`'s level change
check. The options write variants for looking at brush entity
rendering in the engine (see [rendering.md](rendering.md)). The room, its entities and the
movement course are described in the docstring at the top of the script and in
[entities.md](entities.md).

### make_test_mdl.py

```
python tools/make_test_mdl.py [output_dir]
```

Default folder: `tools/out`. It writes the parser fixtures `test.mdl`, `split.mdl`,
`splitT.mdl` and `split01.mdl` (3 bones, 3 boxes, 1 texture, sequences `idle` and `spin`), and,
in `models/`, the rendering model `oldsrc_test.mdl` with `oldsrc_testT.mdl` and
`oldsrc_test01.mdl`. The model layout is in the script's docstring; `MdlParseTest` mirrors it
in `kBoxMin`, `kBoxMax`, `kRotScale` and the hand angles. Change both together.

Also in `models/`, the two models the test map's `monster_scientist` and `weapon_crowbar` get
from the class defaults, under the names Half-Life uses. They are made up, single files with
embedded textures:

- `scientist.mdl`: a 72-unit figure (5 bones, a body and a `heads` body part with 4 heads) with
  sequences `idle1` (`ACT_IDLE`, looping), `idle2` (`ACT_IDLE`, not looping, the torso turns
  and back), `walk` (`ACT_WALK`) and `wave` (no activity, not looping, the right arm waves; the
  test map's `scripted_sequence` plays it).
- `w_crowbar.mdl`: a red bar lying on the floor, one sequence.

The combat models (see [weapons.md](weapons.md#test-assets)) are written to `models/` too:

- `oldsrc_target.mdl`: a 72-unit figure of boxes with one hit box per hit group (head 1 to right leg 7),
  `idle` and a `death` sequence that tips it over.
- `v_crowbar.mdl`, `v_9mmhandgun.mdl`: first person models with `idle`, `draw`, `holster`, `attack`,
  `attack2` and `reload`. The pistol has a `muzzle` attachment and events: `5001` (flash) and `5004` (sound
  `weapons/pl_gun3.wav`) at frame 0 of the attacks, clip sounds in `reload`.
- `w_9mmhandgun.mdl`, `w_9mmclip.mdl`: the pickups' world models.
- `oldsrc_npc.mdl`: the AI test creature, the target's boxes and hit groups with sequences `idle`, `walk`, `run`, `attack`,
  `flinch`, `die_simple` and `die_headshot` (looping idle, walk and run), picked by name ([monsters.md](monsters.md)).

`make_test_assets.py` also writes made-up weapon, item and impact sounds under `sound/weapons`, `sound/items`
and `sound/impact` (one per surface material). `make_test_bsp.py` adds a `game_target`, a
`weapon_9mmhandgun` and an `ammo_9mmclip` to the end of the entity list of `test_box`.

### oldsrc_test.fgd

Entity definitions for the test map, in Valve FGD format. `EntityTest` loads it when its path
is passed, and `make_test_bsp.py` copies it next to the map. The engine reads every `.fgd` at
the top of a game folder at start-up.

## Scripted engine runs

The engine itself has no test mode, but its command line can script a whole run. Every
`+command args` token is queued as a console command after `config.cfg` and `autoexec.cfg`
have run, so command-line settings win. Commands run from the first frame. See
[console.md](console.md) for the full command list.

```bat
Launcher.exe -nosound +map test_box +wait 120 +screenshot test_box +quit
```

Useful pieces:

| Piece | Effect |
| --- | --- |
| `-nosound` | sound goes to miniaudio's null device: sounds play, loop and end, nothing is heard. The cvar `nosound` (default 0, not saved) does the same at runtime |
| `-width <w> -height <h>`, `-windowed` | fixed window size, so screenshots compare |
| `-game <mod>` | use a mod folder; screenshots then go to that folder |
| `-console` | start with the console open (it shows in screenshots) |
| `+exec <file.cfg>` | run a script from the search paths |
| `+wait [frames]` | pause the command buffer for that many frames (default 1) |
| `+screenshot [name]` | save the next drawn frame to `<game folder>/screenshots/<name>.bmp`, or `shotNNNN.bmp` without a name |
| `+setpos x y z +setang pitch yaw [roll]` | put the eye at a fixed place; `getpos` prints such a line from the current view |
| `+quit` | end the frame loop normally (writes `config.cfg`) |
| `+r_speeds 1`, `+r_drawfps 1`, `+snd_show 2`, `+developer 1` | overlays and extra log lines for the run |

Notes for unattended runs:

- `wait` counts frames, not seconds. Leave enough frames for the map to load and for the
  entities and animations you want to see.
- There is no option to hide the window. While the window is minimised the console and the
  game logic keep running but nothing is drawn, so a requested screenshot is never taken. On
  quit the engine then logs
  `screenshot <name> was not taken: no frame was drawn before quitting (window minimised?)`.
  Keep the window restored for runs that take screenshots.
- A typed console command ends a pending `wait` early, with a warning.
- The log of the run is `oldsrc.log` in the working directory. A written screenshot logs
  `Wrote <path> (<width>x<height>)`. Check the log for errors, not only that the file exists.
- Screenshots are BMP files of the back buffer, console and overlays included.

Examples from the README, with the assets copied into `oldsrc/x64/Release/valve/`:

```bat
rem Sprite and WAD texture demo (the README screenshot, plus -console and +r_drawfps 1)
Launcher.exe +game_sprite test_indexalpha.spr +game_background 1 +wad_add test.wad +game_wadtexture "{fence"

rem Silent check of the sound path
Launcher.exe -nosound +volume 0 +snd_show 2 +play test_loop +game_sound "test_tone 0 300 0" +wait 120 +soundinfo +quit

rem Test map with a studio model in front of the camera
Launcher.exe +map test_box +mdl_spawn oldsrc_test.mdl 1

rem Level change: walk east into test_box's trigger_changelevel; the log shows
rem "Arrived on test_box2 by landmark "box_link"" and getpos the landmark-relative position
Launcher.exe -nosound +map test_box +setpos 380 0 66 +setang 0 0 0 +wait 40 ++forward +wait 15 +-forward +getpos
```

To put the test map where the engine finds it:

```bat
python tools/make_test_bsp.py test_assets --second-map test_box2
copy test_assets\test_box.bsp oldsrc\x64\Release\valve\maps\
copy test_assets\test_box2.bsp oldsrc\x64\Release\valve\maps\
copy test_assets\oldsrc_test.wad oldsrc\x64\Release\valve\
xcopy /s /i test_assets\gfx oldsrc\x64\Release\valve\gfx
xcopy /s /i test_assets\models oldsrc\x64\Release\valve\models
copy test_assets\oldsrc_test.fgd oldsrc\x64\Release\valve\
copy test_assets\*.spr oldsrc\x64\Release\valve\
```

The last line needs `make_test_assets.py` to have written `test_assets/` first: the map's
`env_sprite`s use `test_indexalpha.spr` and `test_additive.spr`, which `make_test_bsp.py` does
not write.

For comparable screenshots before and after a change, keep the window size, the map, the
`setpos`/`setang` line and the `wait` count the same, and change one thing at a time.

## Adding a test

1. **Pick the closest project and copy it.** Copy `Tests/ParserFuzz/ParserFuzz.vcxproj` for a
   test that should run under AddressSanitizer, or `Tests/MovementTest/MovementTest.vcxproj`
   for one that should not. Give the copy a new `ProjectGuid` and `RootNamespace`.
2. **Compile the engine sources directly.** List the `.cpp` files under test as
   `<ClCompile Include="..\..\oldsrc\File.cpp" />` and add `..\..\oldsrc` (and `..\..\shared`
   if needed) to `AdditionalIncludeDirectories`. Do not link `oldsrc.dll`: a test must run
   without a window, a D3D11 device, an audio device or the file system. If the code needs
   the engine, give it a small host, as `EntityTest` does with `EntityHost`, or a callback, as
   `MovementTest` does with `PlayerMoveWorld::trace`.
3. **Keep the output folder.** Set
   `<OutDir>$(SolutionDir)$(Platform)\$(Configuration)\Tests\</OutDir>` so the test stays out
   of the folder the engine runs from. With ASan, keep the post-build step that copies
   `clang_rt.asan_dynamic-x86_64.dll`, including its `|| if exist ...` fallback.
4. **Add it to the solution.** Add the project to `oldsrc/oldsrc.sln` with `Debug|x64` and
   `Release|x64` configurations.
5. **Write `main.cpp` like the others.**
   - A header comment that says what is checked, the usage line and the exit codes.
   - A `Check(condition, message)` helper that counts failures and prints `FAIL: ...`.
     `ParserFuzz`, `SoundTest`, `EntityTest` and `BspParseTest` stop printing after 50
     failures, so one broken function does not flood the output.
   - Return 0 when everything passed and 1 otherwise. Return 2 for unusable arguments.
   - Use fixed seeds (`std::mt19937`) for random input, so a failure reproduces.
   - Hand parsers exactly sized buffers, so AddressSanitizer catches reads past the end.
   - For parsers, add a truncation pass and a byte-change pass, and run every query on
     whatever still parses.
6. **Take expected values from outside the code under test.** Write them by hand, compute them
   with independent math (as `MdlParseTest` does with rotation matrices), or have the Python
   generator write them into a manifest (as `make_test_bsp.py` does for `BspParseTest`).
7. **Need new input files?** Extend a generator in `tools/` or add one. Use only the Python
   standard library and made-up data, write to a git-ignored folder by default, and keep any
   C++ in-memory copy of the files byte-identical to the Python output.
8. **Document it.** Add the project to the tables on this page and to the `Tests/` row of the
   README's project layout.
