# oldsrc documentation

oldsrc is a small hobby engine in the spirit of GoldSrc, written in C++ for Windows with
Direct3D 11, GLFW, Dear ImGui and miniaudio. It reads GoldSrc file formats (WAD3, SPR, TGA, WAV,
BSP v30, MDL v10 and FGD), draws maps with their lightmaps and visibility data, plays positional
sound, spawns and runs map entities, lets the player walk the map with GoldSrc-style movement,
and runs the game code from a separate `Game.dll` that is hot reloaded when it is rebuilt.

These pages describe the code as it is. The [README](../README.md) is the short overview.

## Pages

| Page | What it covers |
| --- | --- |
| [building.md](building.md) | Requirements, solution layout, build output, game folder, command line, synthetic test assets, running a map, controls. |
| [architecture.md](architecture.md) | The three binaries, startup and shutdown order, frame loop, engine/game boundary, Game.dll host, logging, file map. |
| [console.md](console.md) | Console window, command syntax, binds, cvars, config files, launcher command line, every command and cvar. |
| [filesystem.md](filesystem.md) | Search paths, `-game` and the write folder, path rules, file system API, WAD manager. |
| [formats.md](formats.md) | What each parser (WAD3, SPR, TGA, WAV, BSP, MDL, FGD) supports and how it validates input. |
| [rendering.md](rendering.md) | D3D11 device, frame order, camera, world, sky, brush entities, sprites, studio models, 2D layer, render cvars. |
| [sound.md](sound.md) | miniaudio backend, sample cache, looping, channels, positional sound, listener, sound API. |
| [entities.md](entities.md) | The entity struct, keys, handles, spawning, class registry, think/touch/use, target firing, built-in classes, level changes, FGD files. |
| [movement.md](movement.md) | Player state, clip hulls, collision traces, movement steps, movement cvars, triggers, doors and movers. |
| [combat.md](combat.md) | Damage and death, hit box traces, surface materials, model events, the view model, decals and muzzle flashes, weapon input. |
| [weapons.md](weapons.md) | The game layer's weapon state machine, the crowbar and 9mm pistol, pickups, the settings table and its defaults. |
| [monsters.md](monsters.md) | The game layer's monster AI: senses, relationships, brain, walking graph, walking, monster services, cvars and cost. |
| [scripted-sequences.md](scripted-sequences.md) | `scripted_sequence`, `aiscripted_sequence`, `scripted_sentence`, `trigger_auto`, `monstermaker`: keys, flags, the state machine, how monsters are taken over. |
| [config.md](config.md) | The four `config/*.cfg` files: format, bad lines, `reload_config`, automatic reload, the code. |
| [debug-panel.md](debug-panel.md) | The ImGui debug panel: entity list, senses, value sliders, god, notarget, hit boxes. |
| [clean-room.md](clean-room.md) | The rules the combat, weapon and monster code was written under, the sources used, how the design differs. |
| [game-api.md](game-api.md) | `shared/api.h`: game exports, version handshake, every EngineAPI function, hot reload, a minimal Game.dll. |
| [testing.md](testing.md) | Console test programs, AddressSanitizer, asset generators in `tools/`, scripted engine runs. |

## Start here

**New contributor**

1. [building.md](building.md): build the solution and generate the
   [synthetic test assets](building.md#synthetic-test-assets).
2. [architecture.md](architecture.md): how the binaries connect, the
   [frame loop](architecture.md#frame-loop) and the
   [engine/game boundary](architecture.md#the-enginegame-boundary).
3. [testing.md](testing.md): run the [quick start](testing.md#quick-start) before and after a
   change.
4. The page of the subsystem you change. Recipes:
   [adding commands and cvars](console.md#adding-commands-and-cvars),
   [adding an entity class](entities.md#adding-a-class),
   [a minimal Game.dll](game-api.md#minimal-gamedll),
   [adding a test](testing.md#adding-a-test).

**Mapper**

1. [building.md](building.md#running-a-map): run a map and the
   [controls](building.md#controls).
2. [filesystem.md](filesystem.md#search-paths): where maps, WADs, models and sounds are found,
   and [the `wad` key in worldspawn](filesystem.md#the-wad-key-in-worldspawn).
3. [entities.md](entities.md#maps-from-newbspguy-hammer-and-jack): maps from editors, the
   [built-in classes](entities.md#built-in-classes) and [FGD files](entities.md#fgd-files).
4. [movement.md](movement.md#hull-sizes): player hulls, and the
   [differences from GoldSrc](movement.md#differences-from-goldsrc).
5. [formats.md](formats.md#bsp-version-30) and
   [rendering.md](rendering.md#known-limitations): what a BSP may contain and what is not drawn
   yet.
