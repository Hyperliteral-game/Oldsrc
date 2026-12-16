Hello, welcome to the oldsrc repo.

oldsrc is a small hobby engine in the spirit of GoldSrc, written in C++ for Windows with
Direct3D 11, GLFW, Dear ImGui and miniaudio. It reads GoldSrc file formats (WAD3 textures,
`.spr` sprites and `.wav` sounds so far), has a GoldSrc-style developer console, and runs the
game code from a separate `Game.dll` that can be rebuilt and reloaded while the engine is running.

![oldsrc running with the synthetic test assets: console open, an IndexAlpha sprite over the checkerboard and a '{' WAD texture with its mips](docs/screenshot.png)

## Project layout

An MSVC v143 solution in `oldsrc/` compiles every project. Each folder is a project:

| Folder | What it is |
| --- | --- |
| `Launcher/` | `Launcher.exe`. Loads `oldsrc.dll` and calls its `Entry` export with the command line. |
| `oldsrc/` | The engine (`oldsrc.dll`): window, D3D11 2D renderer, sound, console, cvars, file system, WAD/SPR/WAV loaders, game DLL host. Also holds `oldsrc.sln` and the third-party code in `oldsrc/vendor/` (see below). |
| `Game/` | `Game.dll`, the game code. For now a sprite/texture demo in `triangle.cpp`. |
| `shared/` | Headers used by all projects, most importantly `api.h` (the engine/game interface). |
| `tools/` | `make_test_assets.py`, which writes synthetic test assets (see below). |
| `Tests/` | `ParserFuzz`, a robustness test for the WAD and SPR parsers, and `SoundTest` for the WAV parser and the sound math. |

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
heard from one listener, which the camera sets every frame through `Sound_SetListener` (the game
can call `SetListener_a`); until there is a camera, `snd_listener <x> <y> <z> [yaw]` moves it.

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
callbacks are re-registered by the new DLL; textures and sprites it forgot to free are
released by the engine.

A game DLL exports `GetGameInfo`, `Game_Init`, `Game_Update`, `Game_Render` and
`Game_Shutdown` (see `shared/api.h`). `Game_Update(dt)` runs at a fixed 60 ticks per second,
however fast or slow the frames are; `Game_Render(alpha)` runs once per frame with the
fraction of a tick since the last update, for interpolation.

### EngineAPI version check

Everything the game calls in the engine goes through the `EngineAPI` table of function
pointers in `shared/api.h`. It only uses plain C types and opaque texture/sprite/sound handles,
so no STL containers, D3D11 or miniaudio objects cross the DLL boundary.

Before calling anything else the engine calls the game's `GetGameInfo`, which reports the
`ENGINE_API_VERSION` and `sizeof(EngineAPI)` the game was compiled with. If either differs
from the engine's, the DLL is refused with a message in the log ("rebuild Game") instead of
crashing later through a stale table. Bump `ENGINE_API_VERSION` whenever `EngineAPI` or the
game exports change.
