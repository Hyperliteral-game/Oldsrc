# Architecture

This page describes how oldsrc is put together: the three binaries, the order in which the
engine starts and stops, the frame loop, the line between the engine and the game, and where
each subsystem lives in the source tree.

See also: [index.md](index.md), [building.md](building.md), [console.md](console.md),
[rendering.md](rendering.md), [game-api.md](game-api.md).

## Binaries and folders

The solution `oldsrc/oldsrc.sln` builds three binaries (for `x64`; `defines.h` stops a 32-bit
Windows build) plus the tests:

| Project | Output | Role |
| --- | --- | --- |
| `Launcher/` | `Launcher.exe` | Loads `oldsrc.dll` and calls its `Entry` export with the command line. Nothing else. |
| `oldsrc/` | `oldsrc.dll` | The engine: window, D3D11, input, console, cvars, file system, loaders, map and model rendering, sound, entities, player movement, game DLL host. |
| `Game/` | `Game.dll` | The game code. Loaded by the engine through a copy, so it can be rebuilt while the engine runs. |
| `shared/` | headers only | Code seen by every project. `api.h` is the engine/game interface. |
| `Tests/` | `Tests\*.exe` in the output folder | Console programs that test the parsers, sound math, entities and movement without a window. See [testing.md](testing.md). |

Built through the solution, everything lands in one output folder, `oldsrc/x64/<Configuration>/`
(the tests in its `Tests\` subfolder). The `oldsrc` post-build step copies `glfw3.dll` from
`oldsrc/vendor/glfw/lib` there, because the engine links GLFW as a DLL.

`shared/` holds:

| File | Content |
| --- | --- |
| `api.h` | `EngineAPI` (the function table the game calls), handle types, `GameInfo`, the game export typedefs and `ENGINE_API_VERSION` (currently 15). |
| `defines.h` | Fixed-size integer typedefs (`u8` ... `f64`), `DLL_EXPORT`, `STATIC_ASSERT`. A 32-bit Windows build stops with `#error`. |
| `AppContext.h` | `AppContext` (window, D3D11 device, context, swap chain, render target view, viewport, `Input`, `Console`, the windowed position and size to return to from fullscreen) and `GetAppContext` (defined in `oldsrc/api.cpp`), `InitApp`, `ShutdownApp`, `ResizeSwapChain`, `SetFullscreen`. Engine side only; the game never sees it. |
| `utilities.h` | Declares `Engine_GetWindow_Impl`. |

### How the binaries connect

```mermaid
flowchart LR
    L[Launcher.exe<br/>WinMain] -- "LoadLibraryW(oldsrc.dll)<br/>GetProcAddress(Entry)" --> E[oldsrc.dll<br/>Entry]
    E -- "copy Game.dll to Game_loaded_N.dll<br/>LoadLibraryW + GetProcAddress" --> G[Game_loaded_N.dll]
    G -- "GetGameInfo, Game_Init,<br/>Game_Update, Game_Render,<br/>Game_Shutdown" --> E
    E -- "EngineAPI* (function table)" --> G
```

The launcher passes the `HMODULE` of `oldsrc.dll` as `hInstance` and returns `Entry`'s exit
code. If `oldsrc.dll` cannot be loaded it shows an error box and returns 1; if the DLL has no
`Entry` export it shows an error box and returns 0. It calls `FreeLibrary` on the engine after
`Entry` returns, so nothing in the engine may still run code (threads, callbacks) at that point.
That is why every early-exit path in `Entry` after `Sound_Init` calls `Sound_Shutdown()`:
miniaudio's mixer thread runs code inside `oldsrc.dll`.

## Startup order

Everything below happens in `Entry` (`oldsrc/main.cpp`), in this order:

| Step | Call | Notes |
| --- | --- | --- |
| 1 | `AllocConsole()` | Opens a text console window; `stdout` and `stderr` are reopened on `CONOUT$`. |
| 2 | `InitializeEngineAPI()`, `GetEngineAPI()` | Fills the `EngineAPI` table (`oldsrc/api.cpp`). |
| 3 | `FS_Init(lpCmdLine)` | Before any file is read: `-game <mod>` decides the search paths. See [filesystem.md](filesystem.md). |
| 4 | `ParseVideoOptions(...)` | Reads `-width`/`-w`, `-height`/`-h`, `-fullscreen`/`-full`, `-windowed`/`-window` into `AppContext`. |
| 5 | `InitApp(app)` (`oldsrc/Init.cpp`) | GLFW, window, D3D11 device and swap chain, render target, `Input`, `Console`, `Log_AttachConsole`, ImGui, GLFW callbacks, then fullscreen if asked. |
| 6 | `RegisterEngineCvars`, `RegisterEngineCommands` | `fps_max`, `sensitivity`, `r_drawfps`, `vid_fullscreen`; `quit`, `screenshot`, `vid_size`. |
| 7 | `FS_`, `Wad_`, `Camera_`, `Player_`, `Map_`, `Studio_`, `EntityWorld_RegisterCommands` | Each subsystem registers its console commands and cvars. |
| 8 | `EntityWorld_Init()` | Reads every `.fgd` at the top of the game folders, before the game registers classes and before a map can spawn entities. |
| 9 | `Sound_Init(lpCmdLine)`, `Sound_RegisterCommands` | `-nosound` selects miniaudio's null backend. |
| 10 | `Render2D_Init`, `MapRender_Init`, `Studio_Init` | GPU objects of the 2D layer, the map renderer and the model renderer. |
| 11 | `GameHost_Start(engineApi)` | Loads and initialises `Game.dll`. A failure here ends the engine with an error box. |
| 12 | `Console::RunStartupConfigs()` | Runs `config.cfg`, then `autoexec.cfg`, if they exist. After the game, so the game's archived cvars exist when `config.cfg` sets them. If then no key is bound to a movement command, binds the defaults (`w`, `s`, `a`, `d`, `space`, `ctrl`, `shift`). |
| 13 | `QueueCommandLine(...)` | Queues every `+command args` from the command line after the configs, so the command line wins. `-console` opens the console. The queued commands run from the first frame. |

If step 2, 5, 10 or 11 fails, `Entry` logs the error, shows a message box and returns 1. A
failed `InitApp` cleans up after itself; a failure in step 10 or 11 first shuts down what step 10
already started, sound and the app (`ShutdownApp`). The file system, WADs, entity world and log
are not shut down on these paths.

`InitApp` details worth knowing:

- The window starts at 1280x720 (`kDefaultWindowWidth`, `kDefaultWindowHeight`) unless
  `-width`/`-height` say otherwise, clamped to between 320x200 and the primary monitor's work
  area, and centred in that work area.
- The swap chain has 2 buffers, `DXGI_FORMAT_R8G8B8A8_UNORM` and `DXGI_SWAP_EFFECT_FLIP_DISCARD`.
  Debug builds create the device with `D3D11_CREATE_DEVICE_DEBUG`.
- DXGI's own Alt+Enter is disabled (`DXGI_MWA_NO_ALT_ENTER`). The key callback handles
  Alt+Enter instead by setting the `vid_fullscreen` cvar, which switches to a borderless window
  that covers the monitor holding the window's centre (`SetFullscreen`). Alt+Enter is not passed
  on to `Input`.
- The key, mouse button, cursor and scroll callbacks forward each event to ImGui first, then to
  `Input`; typed characters go to ImGui only. From the console key's (`GLFW_KEY_GRAVE_ACCENT`)
  key-down until its key-up, or until another key is pressed, typed characters are dropped so
  they do not end up in the console's text field.

## Frame loop

One iteration of the `while (!glfwWindowShouldClose(...))` loop in `Entry`:

```
now = glfwGetTime(); deltaTime = now - lastTime (clamped to 0.25 s)
Input::BeginFrame, glfwPollEvents
follow the framebuffer size (ResizeSwapChain); a 0x0 framebuffer = minimised
Input::SetInputBlocked                  while ImGui wants the keyboard or the mouse
Console::Update(deltaTime)              runs the command buffer, toggles the console
Camera_Update, Player_Update            player movement at its own 100 commands/s
Sound_SetListener(camera)               only while a map is loaded
GameHost_Poll(now)                      hot reload check
while accumulator >= 1/60 and ticks < 10:
    EntityWorld_Tick(1/60)
    GameHost_Update(1/60)               Game_Update
ChangeLevel_RunPending()                a level change asked for this frame: new map, player placed
lastTime = glfwGetTime()                if a map was loaded this frame, so its load time is not game time
Player_UpdateEye()                      if any tick ran (movers may have pushed the player)
Sound_Update()
if minimised: Log_FlushToConsole, Sleep(10), next iteration
Render2D_BeginFrame()                   bind and clear the back buffer
EntityWorld_SyncRender()
MapRender_Draw(camera, now)             world, brush entities, studio models
GameHost_Render(alpha)                  Game_Render (2D layer on top of the map)
ImGui frame: Log_FlushToConsole, console, r_drawfps, r_speeds (map only) and snd_show overlays
Screenshot_CaptureIfRequested()         after all drawing, before Present
swapChain->Present(FrameTiming_GetSyncInterval(), 0)
FrameTiming_LimitFrameRate()
```

### Fixed timestep and render alpha

The constants are in `oldsrc/FrameTiming.h`:

| Constant | Value | Meaning |
| --- | --- | --- |
| `kGameTickRate` | `60.0` | Game and entity ticks per second. |
| `kGameTickSeconds` | `1.0 / kGameTickRate` | The `dt` every `Game_Update` and `EntityWorld_Tick` receives. |
| `kMaxGameTicksPerFrame` | `10` | Most ticks run in one frame. Full speed holds down to 6 rendered frames per second. |

The loop adds `deltaTime` to an accumulator and runs whole ticks out of it. If the accumulator
still holds a whole tick after 10 ticks, the backlog is dropped with
`fmod(tickAccumulator, kGameTickSeconds)`, which keeps the phase. The game then runs slower
than real time instead of falling further behind each frame.

`Game_Render` receives `alpha = tickAccumulator / kGameTickSeconds`, the fraction of a tick that
has passed since the last `Game_Update`. A game can use it to interpolate between its previous
and current state:

```cpp
// In the game: position stored at the last two ticks
extern "C" DLL_EXPORT void Game_Render(float alpha)
{
    const float x = previousX + (currentX - previousX) * alpha;
    // draw at x ...
}
```

Player movement does not use this tick. `Player_Update` runs its own commands at 100 per
second (`kCommandSeconds = 0.01` in `oldsrc/Player.cpp`, at most 25 per frame) and
interpolates the eye between them. See [movement.md](movement.md).

### Frame rate cap (`fps_max`)

`fps_max` is registered in `main.cpp` with default `0` and `CVAR_ARCHIVE`. Its change callback
calls `FrameTiming_SetFpsMax`.

| `fps_max` | Present sync interval | Frame pacing |
| --- | --- | --- |
| `0` | 1 (waits for vsync) | None. |
| above 0 | 0 (no vsync) | `FrameTiming_LimitFrameRate` waits until the next frame is due. Values below 10 are raised to 10 (`kMinFpsMax`), because events are only polled once per frame. |

The wait uses a high resolution waitable timer (`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`, with a
normal waitable timer as fallback) until about 1 ms before the deadline, then spins on
`QueryPerformanceCounter`. Deadlines are scheduled from the previous deadline, so the average
rate matches `fps_max`; after a frame that ran late by more than one frame the schedule
restarts from now.

### Minimised window and resizing

A minimised window reports a 0x0 framebuffer. The loop then still runs the console, the
game ticks, the entities and sound, but does not draw: it moves log messages into the console
and sleeps 10 ms. When the framebuffer size differs from `app.width`/`app.height`, or there is
no render target view, the loop calls `ResizeSwapChain`. A size that failed once is not retried every frame; the next different
size, or a restore after minimising, tries again.

## Shutdown order

When the loop ends (window closed or `quit`), `Entry` runs:

1. `Console::WriteConfig()`: writes binds and archived cvars to `config.cfg` in the write folder.
2. `Screenshot_Shutdown()`: logs an error if a screenshot was requested but never captured.
3. `GameHost_Stop()`: shuts the game down and unloads it (see below).
4. `Map_Unload()`
5. `EntityWorld_Shutdown()`
6. `Studio_Shutdown()`
7. `MapRender_Shutdown()`
8. `Sound_Shutdown()`
9. `Render2D_Shutdown()`
10. `FrameTiming_Shutdown()`
11. `Wad_Shutdown()`
12. `FS_Shutdown()`
13. `ShutdownApp(app)`: ImGui, `Log_DetachConsole`, console, input, D3D11 objects, window, `glfwTerminate`.
14. `Log_Write(... "Shutdown complete")`, then `Log_Shutdown()`.

The game is stopped first, so its cleanup can still use every engine subsystem.

## The engine/game boundary

Everything the game calls in the engine goes through `EngineAPI` in `shared/api.h`, a struct of
function pointers. `InitializeEngineAPI` in `oldsrc/api.cpp` fills it, and the engine passes a
pointer to it to `Game_Init`. The game keeps it in its global `api` (defined in
`Game/main.cpp`).

Rules for the boundary, from the header comment of `api.h`:

- Only plain C types cross it: no STL containers, no D3D11 objects, no engine structs.
- Resources are opaque `u32` handles owned by the engine (`TextureHandle`, `SpriteHandle`,
  `ModelHandle`, `ModelInstanceHandle`, `SoundHandle`, `SoundChannelHandle`, `EntityHandle`).
  `INVALID_HANDLE` (0) is never valid.

A game DLL exports five functions, looked up by name:

| Export | Signature | Called |
| --- | --- | --- |
| `GetGameInfo` | `void(GameInfo*)` | First, before anything else, to check the version. |
| `Game_Init` | `bool(EngineAPI*)` | Once after load. Returning false refuses the DLL. |
| `Game_Update` | `void(float)` | 0 to 10 times per frame, always with `dt = 1/60`. |
| `Game_Render` | `void(float)` | Once per drawn frame, with the render alpha. |
| `Game_Shutdown` | `void()` | Before the DLL is unloaded. |

`GameInfo` holds `apiVersion` and `engineApiSize`. The engine refuses a DLL whose values differ
from its own `ENGINE_API_VERSION` and `sizeof(EngineAPI)`, and logs a message that ends with
"rebuild Game". `GameInfo` itself must never change layout (a `static_assert` keeps it at 8
bytes), because the engine reads it before it knows which version the game was built for.
Bump `ENGINE_API_VERSION` whenever `EngineAPI` or the game exports change. The full table is
documented in [game-api.md](game-api.md).

## Game DLL host and hot reload

`oldsrc/GameModule.cpp` implements `GameHost_Start`, `GameHost_Poll`, `GameHost_Update`,
`GameHost_Render` and `GameHost_Stop`.

### Loading

- `Game.dll` is looked up in the folder of the running executable (`GetModuleFileNameW(nullptr)`),
  that is, next to `Launcher.exe`.
- The engine never loads `Game.dll` itself. It copies it to `Game_loaded_<n>.dll` in the same
  folder (`n` from 0 to 63, `kMaxCopySlots = 64`) and loads the copy. The original stays unlocked,
  so the linker can overwrite it.
- Each copy also gets its own copy of the PDB (`Game_loaded_<n>.pdb`), and the CodeView record
  inside the copied DLL is rewritten to name that file. A debugger then holds the copy's PDB,
  not `Game.pdb`, and the next link of `Game` does not fail with LNK1201.
- A slot whose file is locked (for example by another running engine) is skipped.
- `GameHost_Start` first deletes `Game_loaded_*.dll` and `Game_loaded_*.pdb` left by a run that
  did not shut down cleanly. Locked ones stay.
- `LoadModule` checks `GetGameInfo` before resolving `Game_Init`, `Game_Update`, `Game_Render`
  and `Game_Shutdown`. A missing export or a version mismatch unloads the DLL again.

### Reloading

`GameHost_Poll(now)` runs every frame but looks at `Game.dll` at most every 0.5 s
(`kPollInterval`). A reload starts only when the file's write time has changed and then stayed
the same for one whole poll, so a DLL the linker is still writing is not picked up.

```mermaid
sequenceDiagram
    participant Loop as Frame loop
    participant Host as GameModule.cpp
    participant Old as Old game copy
    participant New as New game copy
    Loop->>Host: GameHost_Poll(now)
    Host->>Host: write time changed and stable for one poll?
    Host->>New: copy Game.dll, LoadLibraryW, GetGameInfo, resolve exports
    alt copy failed (linker still holds the file)
        Host-->>Loop: keep old game, retry next poll
    else refused (version, exports, load error)
        Host-->>Loop: keep old game until Game.dll changes again
    else loaded
        Host->>Old: Game_Shutdown
        Host->>Host: clear game cvar callbacks, entity classes and callbacks,<br/>free leaked textures, sprites, models, game sounds
        Host->>Old: FreeLibrary, delete copy and its PDB
        Host->>New: Game_Init(EngineAPI*)
        Host->>Host: Entity_GameLoaded (respawn entities of game classes)
    end
```

What `ShutdownGame` cleans up after `Game_Shutdown`, in this order:

| Call | What it removes |
| --- | --- |
| `Cvar_ClearGameCallbacks()` | Change callbacks registered through `RegisterCvar_a`, so none points into the freed module. |
| `Entity_GameUnloading()` | The game's entity classes and every think, touch and use callback into the game. |
| `Render2D_FreeAll()` | Every texture and sprite still allocated. Logs a warning with the count. |
| `Studio_FreeOwner(StudioOwner::Game)` | The game's models and model instances. Logs a warning with the count. |
| `Sound_StopGameChannels()` | Sounds the game started and left playing. Logs a warning with the count. |
| `UnloadModule` | `FreeLibrary`, then deletes the copy and its PDB. |

If `Game_Init` of the new DLL returns false, the engine logs an error and runs without a game
until `Game.dll` changes again. At startup the same failure ends the engine.

Hot reload works because the game holds no engine pointers other than the `EngineAPI` table and
handles. Any state the game keeps in its own globals is lost on reload; state that must survive
belongs in the engine (cvars, entity keys).

## Logging

`oldsrc/Log.h` and `oldsrc/Log.cpp`.

| Function | Use |
| --- | --- |
| `Log_Write(LogLevel, const char*)` | Writes one line. Trailing `\n`/`\r` are removed; the logger adds its own. |
| `Log_Printf(LogLevel, fmt, ...)` | `printf`-style, formatted into a 2048-byte buffer. |
| `Log_AttachConsole(Console*)` | Called by `InitApp`. Replays messages logged before the console existed. |
| `Log_DetachConsole()` | Called by `ShutdownApp`. |
| `Log_FlushToConsole()` | Main thread, once per frame: hands queued messages to the console. |
| `Log_Shutdown()` | Closes the file. Later messages do not reopen it. |

`LogLevel` is `Info`, `Warning` or `Error`. Each line goes to:

1. `oldsrc.log` in the working directory, opened (and truncated) on the first message of the
   run and flushed after every line, so it is complete after a crash.
2. The debugger (`OutputDebugStringA`).
3. `stdout`, which is the console window opened by `AllocConsole`.
4. A queue for the in-game console.

Lines are tagged `[INFO] `, `[WARN] ` or `[ERROR] `. Logging is safe from any thread: the
file and the queue are behind one mutex, and only the main thread hands the queue to the
`Console`, which is not thread-safe.

The game logs through `EngineAPI::Print_a`, which is `Engine_Print` in
`oldsrc/exports_log.cpp`. It maps `SysErrCode` to a level: `SYS_WARNING` is `Warning`,
`SYS_ERROR` and `SYS_FATAL` are `Error`, everything else is `Info`.

```cpp
api->Print_a("Could not register the game's entity classes", SYS_ERROR);
```

## 2D layer: Render2D, Texture, Screenshot

### Render2D

`oldsrc/Render2D.cpp` owns every D3D11 object the game draws with: shaders built from
`SpriteVS.hlsl` and `SpritePS.hlsl`, a dynamic 4-vertex buffer, a frame constant buffer (pixel
to clip space), a material constant buffer (alpha test reference), a point-sampling wrap sampler
and one blend state per `SprTexFormat` (normal, additive, index alpha, alpha test).

- `Render2D_BeginFrame()` binds the back buffer, sets the viewport and clears it to
  `(0.12, 0.12, 0.14, 1)`. It rebuilds the pixel projection only when the viewport size changes.
  Pixel coordinates have their origin at the top left, y down.
- Every `DrawTexture_a` / `DrawSprite_a` call draws one quad (triangle strip) in its own draw
  call. The tint goes into the vertex colour. All pipeline state is bound again per draw,
  because the map renderer and ImGui change state in between.
- Textures with a transparent mask (`{` textures) use the alpha test format with a reference of
  0.5 (`kAlphaTestRef`); other textures are drawn opaque. Sprites use their file's format.
- Handles are `(generation << 16) | (slot index + 1)`. The 16-bit generation changes when a slot
  is freed, so a stale handle no longer matches and draws nothing. There are at most 65535 slots
  per kind.
- `Render2D_FreeAll()` frees every texture and sprite and returns the count. The game host calls
  it when the game unloads.

The functions behind the `EngineAPI` texture and sprite entries are:

| `EngineAPI` entry | Engine function |
| --- | --- |
| `GetScreenSize_a` | `Render2D_GetScreenSize` |
| `LoadWad3TextureByName_a` | `Render2D_LoadWad3TextureByName` (null or empty WAD path: searches the mounted WADs) |
| `CreateTextureIndexed8_a` | `Render2D_CreateTextureIndexed8` |
| `GetTextureSize_a` | `Render2D_GetTextureSize` |
| `DrawTexture_a` | `Render2D_DrawTexture` |
| `FreeTexture_a` | `Render2D_FreeTexture` |
| `LoadSprite_a` | `Render2D_LoadSprite` |
| `GetSpriteInfo_a` | `Render2D_GetSpriteInfo` |
| `GetSpriteFrameInterval_a` | `Render2D_GetSpriteFrameInterval` |
| `DrawSprite_a` | `Render2D_DrawSprite` |
| `FreeSprite_a` | `Render2D_FreeSprite` |

### Texture

`oldsrc/Texture.cpp` turns decoded images into D3D11 textures and shader resource views:

| Function | Input |
| --- | --- |
| `CreateTexture2DFromRGBA8` | One RGBA8 image. |
| `CreateTexture2DFromIndexed8` | One `IndexedTexture8` (8-bit indices plus a 256-colour palette). |
| `CreateTexture2DWithMipsFromRGBA8` | RGBA8 mip chain. |
| `CreateTexture2DWithMipsFromIndexed8` | `IndexedTexture8` with its mips; falls back to one level when no mips are present. |

When indices are expanded to RGBA, index-alpha sprites take their colour from palette entry 255
and their alpha from the index, and fully transparent texels are written black so their palette
colour does not bleed into neighbours. `IndexedTexture8` is declared in `oldsrc/IndexedTexture.h`,
apart from `Texture.h`, so the parsers and the tests build without D3D11.

### Screenshot

`screenshot [name]` calls `Screenshot_Request`. The capture happens in
`Screenshot_CaptureIfRequested`, after ImGui has drawn and before `Present`, so the image holds
everything on screen, console and overlays included. The back buffer is copied to a staging
texture, mapped and written as a 24-bit uncompressed BMP to `screenshots/<name>.bmp` in the
write folder (`FS_GetWritePath`). Characters that are not valid in a file name become `_`.
Without a name, the first free `shotNNNN.bmp` (0000 to 9999) is used. A request made while the
window is minimised is captured on the next drawn frame; if none comes before quitting,
`Screenshot_Shutdown` logs an error.

## File map

Engine (`oldsrc/`):

| Area | Files | See |
| --- | --- | --- |
| Entry point, frame loop, engine cvars and commands | `main.cpp` | this page |
| Window, D3D11 device and swap chain, GLFW callbacks, fullscreen | `Init.cpp`, `../shared/AppContext.h` | this page |
| `EngineAPI` table, `GetAppContext`, `Engine_GetWindow_Impl`, `Engine_Print` | `api.cpp`, `Utils.cpp`, `exports_log.cpp`/`.h` | [game-api.md](game-api.md) |
| Game DLL host and hot reload | `GameModule.cpp`/`.h` | this page |
| Fixed tick constants, `fps_max` | `FrameTiming.cpp`/`.h` | this page |
| Logging | `Log.cpp`/`.h` | this page |
| Input and key names | `Input.cpp`/`.h`, `KeyNames.cpp`/`.h` | [console.md](console.md) |
| Console, command buffer, binds, configs | `Console.cpp`/`.h` | [console.md](console.md) |
| Cvars | `Cvar.cpp`/`.h` | [console.md](console.md) |
| Virtual file system | `FileSystem.cpp`/`.h` | [filesystem.md](filesystem.md) |
| WAD3 parser and mounted WADs | `WadGS.cpp`/`.h`, `WadManager.cpp`/`.h` | [formats.md](formats.md) |
| Sprite parser and blend states | `SprGS.cpp`/`.h`, `SprGSBlend.cpp` | [formats.md](formats.md) |
| TGA decoder (sky images) | `Tga.cpp`/`.h` | [formats.md](formats.md) |
| BSP v30 parser | `BspGS.cpp`/`.h` | [formats.md](formats.md) |
| MDL v10 parser and animation | `MdlGS.cpp`/`.h` | [formats.md](formats.md) |
| 2D renderer, textures, screenshots | `Render2D.cpp`/`.h`, `Texture.cpp`/`.h`, `IndexedTexture.h`, `Screenshot.cpp`/`.h`, `SpriteVS.hlsl`, `SpritePS.hlsl` | this page, [rendering.md](rendering.md) |
| Map loading, light styles | `Map.cpp`/`.h` | [rendering.md](rendering.md) |
| Level changes (`changelevel`, `trigger_changelevel`) | `ChangeLevel.cpp`/`.h` | [entities.md](entities.md#level-changes) |
| Map renderer (world, sky, brush entities) | `MapRender.cpp`/`.h`, `WorldVS.hlsl`, `WorldPS.hlsl`, `SkyVS.hlsl`, `SkyPS.hlsl` | [rendering.md](rendering.md) |
| Studio model renderer | `StudioModel.cpp`/`.h`, `StudioVS.hlsl`, `StudioPS.hlsl` | [rendering.md](rendering.md) |
| Free camera | `Camera.cpp`/`.h` | [movement.md](movement.md) |
| Player and movement | `Player.cpp`/`.h`, `PlayerMove.cpp`/`.h` | [movement.md](movement.md) |
| Clip hull traces | `Collision.cpp`/`.h`, `WorldCollision.cpp`/`.h` | [movement.md](movement.md) |
| Entity system | `Entity.cpp`/`.h`, `EntityClasses.cpp`, `EntityDefaults.cpp`/`.h`, `EntityMonsters.cpp`, `EntityWorld.cpp`/`.h`, `Fgd.cpp`/`.h` | [entities.md](entities.md) |
| Combat (damage, bullet traces, hit boxes, effects, weapon input, HUD text) | `Combat.cpp`/`.h`, `Damage.cpp`/`.h`, `StudioHitbox.cpp`/`.h`, `SurfaceMaterial.cpp`/`.h`, `Effects.cpp`/`.h`, `GameInput.cpp`/`.h`, `HudText.cpp`/`.h` | [combat.md](combat.md) |
| Monster AI (game layer) | `Game/Ai*.cpp`, `Game/Monster.cpp` | [monsters.md](monsters.md) |
| Config files (game layer) | `Game/Config*.cpp`, `Game/GameConfig.cpp`, `Game/ConfigFiles.cpp`, `config/*.cfg` | [config.md](config.md) |
| Debug panel | `DebugPanel.cpp`/`.h` | [debug-panel.md](debug-panel.md) |
| Player death and restart (game layer) | `Game/Gameplay.cpp` | [combat.md](combat.md#player-death) |
| Sound | `Sound.cpp`/`.h`, `SoundSpatial.h`, `WavGS.cpp`/`.h`, `Miniaudio.cpp`, `MiniaudioConfig.h` | [sound.md](sound.md) |
| Third-party code | `vendor/glfw`, `vendor/imgui`, `vendor/miniaudio` | [building.md](building.md) |

The `.hlsl` files are compiled at build time by the `FxCompile` step into headers in the
intermediate folder (`$(IntDir)<name>.h`, byte array `g_<name>`), which the renderers include.
No shader files are needed at run time.

Game (`Game/`):

| File | Content |
| --- | --- |
| `main.cpp` | The five required exports and the optional `Game_LevelChanged`; defines the global `EngineAPI* api`. |
| `triangle.cpp` | The current demo content (sprite, WAD texture, model, sound). |
| `entities.cpp` | The game's entity class `game_spinner`, registered through `RegisterEntityClass_a`. |
| `Config.cpp`, `GameConfig.cpp`, `ConfigFiles.cpp` | Config parser, key tables and loader, see [config.md](config.md). |
| `Gameplay.cpp` | `god` and `notarget`, death detection, restart, health kit helper. |

Launcher (`Launcher/main.cpp`): `WinMain`, as described above.
