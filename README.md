Hello, welcome to the oldsrc repo.

oldsrc is a small hobby engine in the spirit of GoldSrc, written in C++ for Windows with
Direct3D 11, GLFW and Dear ImGui. It reads GoldSrc file formats (WAD3 textures and `.spr`
sprites so far), has a GoldSrc-style developer console, and runs the game code from a
separate `Game.dll` that can be rebuilt and reloaded while the engine is running.

![oldsrc running with the synthetic test assets: console open, an IndexAlpha sprite over the checkerboard and a '{' WAD texture with its mips](docs/screenshot.png)

## Project layout

An MSVC v143 solution in `oldsrc/` compiles every project. Each folder is a project:

| Folder | What it is |
| --- | --- |
| `Launcher/` | `Launcher.exe`. Loads `oldsrc.dll` and calls its `Entry` export with the command line. |
| `oldsrc/` | The engine (`oldsrc.dll`): window, D3D11 2D renderer, console, cvars, file system, WAD/SPR loaders, game DLL host. Also holds `oldsrc.sln` and the vendored GLFW and ImGui in `oldsrc/vendor/`. |
| `Game/` | `Game.dll`, the game code. For now a sprite/texture demo in `triangle.cpp`. |
| `shared/` | Headers used by all projects, most importantly `api.h` (the engine/game interface). |
| `tools/` | `make_test_assets.py`, which writes synthetic test assets (see below). |
| `Tests/` | `ParserFuzz`, a robustness test for the WAD and SPR parsers. |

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
`test_normal.spr`, `test_additive.spr`, `test_indexalpha.spr` and `test_alphatest.spr`.
Without an argument it writes to `test_assets/`, which is git-ignored. Then for example:

```
Launcher.exe +game_sprite test_indexalpha.spr +game_background 1 +wad_add test.wad +game_wadtexture "{fence"
```

That is the command used for the screenshot above (plus `-console` and `+r_drawfps 1`).

## Console

- Press `~` (the key below Esc) to open and close the console, Esc also closes it. Tab
  completes command and cvar names, Up/Down walk through the history.
- `help`, `cmdlist` and `cvarlist` list what is available (both lists take a filter prefix).
- **cvars**: type the name to print the value, `name value` to set it. Cvars marked `A` in
  `cvarlist` are saved to `config.cfg`. Some useful ones: `fps_max` (0 = no cap, vsync),
  `r_drawfps 1` (frame rate overlay), `sensitivity`, `vid_fullscreen` (borderless; Alt+Enter
  toggles it), `con_maxlines`. The demo game adds `game_sprite`, `game_sprite_scale`,
  `game_background` and `game_wadtexture`.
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
- `wait [frames]` pauses the command buffer, `quit` exits (and saves `config.cfg`).

### Command line

```
Launcher.exe [-game <mod>] [-windowed | -fullscreen] [-width <w> -height <h>] [-console] [+command args ...]
```

Every `+command` runs as a console command after `config.cfg` and `autoexec.cfg`, so command
line settings win. Together with `wait` this scripts a whole run, for example:

```
Launcher.exe +exec test.cfg +wait 60 +screenshot test +quit
```

## Game.dll and hot reload

The engine never loads `Game.dll` itself but a copy of it (`Game_loaded_<n>.dll` in the same
folder), so the original stays unlocked. Leave the engine running, rebuild the `Game` project,
and about a second after the new `Game.dll` is written the engine loads it, calls
`Game_Shutdown` on the old one and `Game_Init` on the new one. If the new DLL cannot be
loaded, the old game keeps running and the engine retries on the next change. Game cvars and
callbacks are re-registered by the new DLL; textures and sprites it forgot to free are
released by the engine.

A game DLL exports `GetGameInfo`, `Game_Init`, `Game_Update`, `Game_Render` and
`Game_Shutdown` (see `shared/api.h`). `Game_Update(dt)` runs at a fixed 60 ticks per second,
however fast or slow the frames are; `Game_Render(alpha)` runs once per frame with the
fraction of a tick since the last update, for interpolation.

### EngineAPI version check

Everything the game calls in the engine goes through the `EngineAPI` table of function
pointers in `shared/api.h`. It only uses plain C types and opaque texture/sprite handles, so
no STL containers or D3D11 objects cross the DLL boundary.

Before calling anything else the engine calls the game's `GetGameInfo`, which reports the
`ENGINE_API_VERSION` and `sizeof(EngineAPI)` the game was compiled with. If either differs
from the engine's, the DLL is refused with a message in the log ("rebuild Game") instead of
crashing later through a stale table. Bump `ENGINE_API_VERSION` whenever `EngineAPI` or the
game exports change.
