# Building and running

This page covers how to build oldsrc, where the files end up, how the game folder is laid out,
the command line, the synthetic test assets and the default controls.

See also: [index.md](index.md), [architecture.md](architecture.md), [console.md](console.md),
[filesystem.md](filesystem.md), [testing.md](testing.md).

## Requirements

| What | Notes |
| --- | --- |
| Windows 10 or 11, x64 | The engine uses Direct3D 11 and Win32 calls. |
| Visual Studio 2022 | Workload "Desktop development with C++". Every project uses toolset `v143` and `WindowsTargetPlatformVersion` 10.0 (any installed Windows 10/11 SDK). |
| A GPU with Direct3D 11 | Shaders are compiled for shader model 5.0. |
| Python 3 | Only for the asset scripts in `tools/`. They use the standard library only. |

The third-party code (GLFW, Dear ImGui, miniaudio) is in `oldsrc/vendor/`. Nothing else has to be
downloaded.

## Solution layout

The solution is `oldsrc/oldsrc.sln`. It holds these projects:

| Project | File | Output | What it is |
| --- | --- | --- | --- |
| `oldsrc` | `oldsrc/oldsrc.vcxproj` | `oldsrc.dll` | The engine. Exports `Entry`. |
| `Launcher` | `Launcher/Launcher.vcxproj` | `Launcher.exe` | Loads `oldsrc.dll` and calls `Entry` with the command line. |
| `Game` | `Game/Game.vcxproj` | `Game.dll` | The game code (`main.cpp`, `triangle.cpp`, `entities.cpp`). |
| `ParserFuzz` | `Tests/ParserFuzz/ParserFuzz.vcxproj` | `Tests/ParserFuzz.exe` | WAD, SPR and TGA parser test. |
| `SoundTest` | `Tests/SoundTest/SoundTest.vcxproj` | `Tests/SoundTest.exe` | WAV parser and sound math test. |
| `EntityTest` | `Tests/EntityTest/EntityTest.vcxproj` | `Tests/EntityTest.exe` | FGD parser and entity system test. |
| `MovementTest` | `Tests/MovementTest/MovementTest.vcxproj` | `Tests/MovementTest.exe` | Collision traces and player movement test. |
| `BspParseTest` | `Tests/BspParseTest/BspParseTest.vcxproj` | `BspParseTest.exe` | BSP parser test. |
| `MdlParseTest` | `Tests/MdlParseTest/MdlParseTest.vcxproj` | `MdlParseTest.exe` | MDL parser test. |

Headers shared by the engine and `Game` are in `shared/` (`api.h`, `AppContext.h`, `defines.h`,
`utilities.h`); `SoundTest` and `EntityTest` also have it on their include path. The test
projects compile the engine source files they test directly (for
example `MovementTest` builds `oldsrc/BspGS.cpp`, `Collision.cpp` and `PlayerMove.cpp`); they do
not link `oldsrc.dll`. See [testing.md](testing.md) for how to run them.

The solution has no project dependencies. `Launcher.exe` loads `oldsrc.dll` with `LoadLibraryW`
and the engine loads `Game.dll` at run time, so no project links another one and the build order
does not matter.

## Building

1. Open `oldsrc/oldsrc.sln` in Visual Studio 2022.
2. Pick the `x64` platform and `Release` or `Debug`.
3. Build > Build Solution.
4. Right-click `Launcher` > Set as Startup Project, then press F5 or Ctrl+F5.

From a Developer Command Prompt the same build is:

```
msbuild oldsrc\oldsrc.sln /p:Configuration=Release /p:Platform=x64
```

Only `x64` is set up. The solution also lists `x86` entries, but the engine and `Game` have no
include folders or libraries for `Win32`, so the solution does not build there.

### Release and Debug

| | Release | Debug |
| --- | --- | --- |
| Optimisation | On, with whole program optimisation | Off, debug runtime libraries |
| Debug information | `.pdb` files are written | `.pdb` files are written |
| Language standard | `stdcpplatest` for the engine, `Game` and `Launcher` | same |
| AddressSanitizer | Off | On for `ParserFuzz`, `SoundTest` and `EntityTest` |

In Debug, `ParserFuzz`, `SoundTest` and `EntityTest` copy `clang_rt.asan_dynamic-x86_64.dll`
from the Visual Studio tools folder next to their `.exe` in a post-build step.

### What the build does besides compiling

- **GLFW**: a pre-build step of the `oldsrc` project copies `oldsrc/vendor/glfw/lib/glfw3.dll`
  into the output folder. The engine links `glfw3dll.lib`, `d3d11.lib`, `dxgi.lib` and
  `d3dcompiler.lib`.
- **Shaders**: the `.hlsl` files in `oldsrc/` (`SpriteVS/PS`, `SkyVS/PS`, `StudioVS/PS`,
  `WorldVS/PS`) are compiled by the FxCompile step to shader model 5.0, entry point `main`, into
  headers `$(IntDir)<name>.h` with a byte array `g_<name>`. These headers are included by the
  engine, so the shaders live inside `oldsrc.dll` and no shader files need to be copied.

## Output folders

Everything goes to `oldsrc/x64/<Configuration>/`, for example `oldsrc/x64/Release/`:

| File | From |
| --- | --- |
| `Launcher.exe` | `Launcher` |
| `oldsrc.dll` | `oldsrc` |
| `Game.dll` | `Game` |
| `glfw3.dll` | copied by the `oldsrc` pre-build step |
| `BspParseTest.exe`, `MdlParseTest.exe` | test projects without their own output folder |
| `Tests/ParserFuzz.exe`, `Tests/SoundTest.exe`, `Tests/EntityTest.exe`, `Tests/MovementTest.exe` | test projects with `OutDir` set to `...\Tests\`, to keep them out of the folder the engine runs from |

The folder is git-ignored (`x64/` in `.gitignore`). So are `test_assets/` at the repository root
and `tools/out/`, the default output folders of the asset scripts.

Files that appear while the engine runs:

| File | Where | What |
| --- | --- | --- |
| `oldsrc.log` | the working directory | Log of the current run. Truncated on the first message of each run. |
| `Game_loaded_<n>.dll` and `.pdb` | next to `Launcher.exe` | Copies of `Game.dll`; the engine loads a copy so the original stays unlocked for hot reload. |
| `config.cfg` | the write folder (`valve/`, or the mod folder with `-game`) | Binds and archived cvars, written on quit. |
| `screenshots/*.bmp` | the write folder | Written by `screenshot [name]`. |

The `Launcher` project's `.vcxproj.user` sets the debugger working directory to `$(OutDir)`, so
when started from Visual Studio, `oldsrc.log` is written next to `Launcher.exe`. When started from
a command prompt it is written to the prompt's current folder.

The engine also opens a separate console window (`AllocConsole`) and writes every log line to it,
to `oldsrc.log` and to the debugger output.

## Game folder layout and `-game`

Files are loaded through search paths, relative to the folder of `Launcher.exe` (see
[filesystem.md](filesystem.md) for details). The first folder that has the file wins:

1. `<exe folder>/<mod>`, only when started with `-game <mod>`
2. `<exe folder>/valve`, the base game folder
3. `<exe folder>`

Files the engine writes go to `<exe folder>/valve`, or to `<exe folder>/<mod>` with `-game`.
`-game` takes a plain folder name: an empty name, `.`, `..` or a name containing any of
`/ \ : * ? " < > |` is refused with a warning, and `valve` is used. If the mod folder does not
exist yet, a warning says so and files come from `valve`. The `path` console command prints the
search paths and the write folder.

A typical layout with the test assets copied in:

```
oldsrc/x64/Release/
    Launcher.exe
    oldsrc.dll
    Game.dll
    glfw3.dll
    valve/
        autoexec.cfg          your own settings (optional, never overwritten)
        config.cfg            written by the engine on quit
        oldsrc_test.fgd       every .fgd at the top of a game folder is read at start-up
        oldsrc_test.wad
        test.wad
        test_*.spr
        gfx/env/              sky images: <skyname>rt.tga, bk, lf, ft, up, dn
        maps/test_box.bsp
        models/oldsrc_test.mdl, oldsrc_testT.mdl, oldsrc_test01.mdl
        sound/test_*.wav
        screenshots/
    mymod/                    only used with -game mymod
```

Real GoldSrc assets from your own Half-Life install can be copied into `valve/` the same way.
Never commit them to the repository; use the synthetic assets below for anything shared.

## Command line

```
Launcher.exe [-game <mod>] [-windowed | -fullscreen] [-width <w> -height <h>] [-console] [-nosound] [+command args ...]
```

Option names are not case sensitive.

| Option | Alias | Effect |
| --- | --- | --- |
| `-game <mod>` | | Adds `<exe folder>/<mod>` as the first search path and makes it the write folder. |
| `-width <n>` | `-w <n>` | Window width. Default 1280. |
| `-height <n>` | `-h <n>` | Window height. Default 720. |
| `-fullscreen` | `-full` | Start as a borderless window covering the monitor. |
| `-windowed` | `-window` | Start in a window (the default). The last of `-fullscreen` and `-windowed` wins. |
| `-console` | | Start with the console open. |
| `-nosound` | | Send sound to miniaudio's null device: sounds still play in real time but nothing is heard. Same as `nosound 1`. |

If `-width` or `-height` is missing or 0, the window is 1280x720. The size is clamped to at least
320x200 and at most the monitor's work area. `vid_fullscreen` is set from the start mode and is not
saved to `config.cfg`.

### `+commands`

Each `+name` starts a console command; the tokens after it, up to the next `+name` or `-name`
token, are its arguments. Some rules from `QueueCommandLine` in `oldsrc/main.cpp`:

- A token in double quotes is always an argument, so `+bind mouse1 "+attack"` keeps `+attack`.
- A token like `-1` or `-.5` is a negative number argument, not an option.
- The commands run after `config.cfg` and `autoexec.cfg`, so command line settings win. They
  are queued before the first frame.
- With `wait [frames]` a whole run can be scripted.

```
Launcher.exe +exec test.cfg +wait 60 +screenshot test +quit
Launcher.exe -console +r_drawfps 1 +map test_box
Launcher.exe -game mymod -width 1600 -height 900 +map test_box
```

`quit` ends the frame loop normally, so `config.cfg` is still written. See
[console.md](console.md) for the commands and cvars.

## Synthetic test assets

The scripts in `tools/` write GoldSrc-format files whose content is all generated, so they can be
shared and committed to tests. They need Python 3 and nothing else.

| Script | Default output | Writes |
| --- | --- | --- |
| `make_test_assets.py [folder]` | `test_assets/` at the repository root | `test.wad` (`brick`, `{fence`), `test_normal.spr`, `test_additive.spr`, `test_indexalpha.spr`, `test_alphatest.spr`, and `sound/test_tone.wav`, `test_tone8.wav`, `test_stereo.wav`, `test_loop.wav` |
| `make_test_bsp.py [folder] [options]` | `tools/out/` | `<name>.bsp` and `<name>.manifest.txt` (default name `test_box`), `oldsrc_test.wad`, `gfx/env/oldsrc_testsky<side>.tga`, the studio model in `models/` and a copy of `tools/oldsrc_test.fgd` |
| `make_test_mdl.py [folder]` | `tools/out/` | Parser fixtures `test.mdl`, `split.mdl`, `splitT.mdl`, `split01.mdl`, and in `models/` the rendering model `oldsrc_test.mdl`, `oldsrc_testT.mdl`, `oldsrc_test01.mdl` |

`make_test_bsp.py` imports `make_test_assets.py` and `make_test_mdl.py` from its own folder, so it
can be run from any working directory. It does not write sprites; the `env_sprite` entities of
the test map use the `.spr` files from `make_test_assets.py`.

Options of `make_test_bsp.py`, for map variants that test brush entity rendering:

| Option | Default | Effect |
| --- | --- | --- |
| `--wall-rendermode N` | 0 | `rendermode` of the first wall (`"rendermode" "0"` is written when the option is not given) |
| `--wall-renderamt N` | 255 | `renderamt`, only written with `--wall-rendermode` |
| `--wall-texture NAME` | `brick` | texture of the first wall, for example `{grate` or `+0lava` |
| `--wall-frame N` | 0 | `frame`; non-zero shows the alternate `+a`..`+j` frames |
| `--wall-class NAME` | `func_door` | classname of the first wall (only a `func_door` gets the door's keys) |
| `--wall-angles "P Y R"` | not written | `angles` of the first wall |
| `--name NAME` | `test_box` | file name of the map and manifest |
| `--second-map NAME2` | not written | also write `NAME2.bsp` and link the two maps with `info_landmark` + `trigger_changelevel` pairs (level changes, see [entities.md](entities.md#level-changes)) |

The map itself is described in [formats.md](formats.md) and [entities.md](entities.md).

### Putting the assets in place

From the repository root, for a Release build:

```
python tools/make_test_assets.py test_assets
python tools/make_test_bsp.py test_assets --second-map test_box2
mkdir oldsrc\x64\Release\valve\maps
copy test_assets\test_box.bsp oldsrc\x64\Release\valve\maps\
copy test_assets\test_box2.bsp oldsrc\x64\Release\valve\maps\
copy test_assets\oldsrc_test.wad oldsrc\x64\Release\valve\
copy test_assets\test.wad oldsrc\x64\Release\valve\
copy test_assets\oldsrc_test.fgd oldsrc\x64\Release\valve\
copy test_assets\*.spr oldsrc\x64\Release\valve\
xcopy /s /i test_assets\gfx oldsrc\x64\Release\valve\gfx
xcopy /s /i test_assets\models oldsrc\x64\Release\valve\models
xcopy /s /i test_assets\sound oldsrc\x64\Release\valve\sound
```

`make_test_assets.py` can also write straight into the game folder:

```
python tools/make_test_assets.py oldsrc/x64/Release/valve
```

`MovementTest` loads `..\valve\maps\test_box.bsp` relative to its own folder, that is
`oldsrc\x64\<Configuration>\valve\maps\test_box.bsp`, so the copy above is also what that test
needs (see [testing.md](testing.md)).

## Running a map

```
cd oldsrc\x64\Release
Launcher.exe +map test_box
```

`map <name>` loads `maps/<name>.bsp` through the search paths (`map test_box`,
`map test_box.bsp` and `map maps/test_box.bsp` name the same map). `maps [filter]` lists the
available maps and `disconnect` unloads the current one. When a map starts the console closes and
the player is placed at `info_player_start`. See [rendering.md](rendering.md) and
[movement.md](movement.md).

More examples:

```
Launcher.exe +map test_box +r_speeds 1
Launcher.exe +map test_box +mdl_spawn oldsrc_test.mdl 1
Launcher.exe +game_sprite test_indexalpha.spr +game_background 1 +wad_add test.wad +game_wadtexture "{fence"
Launcher.exe -nosound +volume 0 +snd_show 2 +play test_loop +game_sound "test_tone 0 300 0" +wait 120 +soundinfo +quit
```

The demo game draws the sprite named by `game_sprite` (default `fire.spr`) in the middle of the
screen, as a 2D layer on top of the map when one is loaded. If it cannot be loaded it draws a
generated test texture, so the engine starts with no assets at all.

While the engine runs, rebuilding the `Game` project reloads `Game.dll` (see
[game-api.md](game-api.md)).

## Controls

Default keys:

| Key | Action |
| --- | --- |
| `~` (the key below Esc) | Open and close the console |
| Esc | Close the console (Esc cannot be bound) |
| Tab | Complete a command or cvar name in the console |
| Up / Down | Walk through the console history |
| Alt+Enter | Toggle borderless fullscreen (`vid_fullscreen`) |
| W / S | `+forward` / `+back` |
| A / D | `+moveleft` / `+moveright` |
| Space | `+jump` (fly up in `noclip`) |
| Ctrl | `+duck` (fly down in `noclip`) |
| Shift | `+speed` (walk slowly, `cl_movespeedkey` 0.3) |
| Mouse | Look around |

The movement keys are bound by `Console::RunStartupConfigs` only when no key is bound to any of
these seven commands, which is the case on the first start. A key the player already uses for
something else is left alone. An old `config.cfg` with Space on `+moveup` and Ctrl on
`+movedown` gets `+jump` and `+duck` instead, and Shift gets `+speed` if it is free.

The mouse is captured while a map is loaded (or a studio model is visible), the window has focus
and the console is closed. Opening the console or switching to another window releases it. Mouse
look is scaled by `sensitivity` (default 3, saved) times 0.022 degrees per count.

Other useful commands:

| Command | Effect |
| --- | --- |
| `noclip` | Toggle the free camera; it flies at `noclip_speed` (default 400) units per second. |
| `getpos` | Print the view as a `setpos x y z;setang pitch yaw roll` line. |
| `bind <key> <command>` | Bind a key, for example `bind f5 screenshot`. |
| `screenshot [name]` | Save the next frame to `screenshots/<name>.bmp`. |
| `vid_size <w> <h>` | Resize the window (at least 320x200). |
| `quit` | Exit and write `config.cfg`. |

The full list is in [console.md](console.md).
