# Game API reference

This page describes `shared/api.h`, the only interface between the engine (`oldsrc.dll`) and
the game (`Game.dll`). The engine side is filled in `oldsrc/api.cpp`; the game host that loads,
checks and hot-reloads `Game.dll` is `oldsrc/GameModule.cpp`.

See also: [architecture.md](architecture.md), [entities.md](entities.md),
[movement.md](movement.md), [rendering.md](rendering.md), [sound.md](sound.md),
[console.md](console.md), [building.md](building.md).

## Design rules

- Only plain C types cross the DLL boundary: no STL containers, no D3D11 objects, no engine
  structs. This keeps the game independent of the renderer and of the CRT layout.
- Resources are opaque `u32` handles owned by the engine.
- `0` (`INVALID_HANDLE`) is never a valid handle.
- Handles of freed resources are rejected, not reused, so a stale handle draws or does nothing.
- Every call goes through the `EngineAPI` table of function pointers. Field names end in `_a`.

## Handle and value types

| Type | Meaning |
|------|---------|
| `TextureHandle` | A 2D texture (WAD3 texture or one built from 8-bit indices). |
| `SpriteHandle` | A loaded `.spr` sprite with all its frames. |
| `ModelHandle` | A loaded studio model (`.mdl`). |
| `ModelInstanceHandle` | One placed copy of a model in the 3D view. |
| `SoundHandle` | A precached sound file. |
| `SoundChannelHandle` | One playing instance of a sound. |
| `EntityHandle` | An entity: slot index plus a serial that changes when the slot is freed. |

All are `typedef u32`. `INVALID_HANDLE` is `0`.

Structs:

| Struct | Fields |
|--------|--------|
| `Color4f` | `f32 r, g, b, a` |
| `Vec3f` | `f32 x, y, z`, GoldSrc units and axes (x forward, y left, z up for an entity with no rotation) |
| `SpriteInfo` | `frameCount`, `maxWidth`, `maxHeight` (pixels, largest frame), `texFormat` (0 normal, 1 additive, 2 index alpha, 3 alpha test) |
| `ModelInfo` | `sequenceCount`, `skinCount` (skin families), `bodyCount` (product of the body parts' submodel counts), `boneCount` |
| `ModelSequenceInfo` | `char name[32]`, `frameCount`, `f32 fps`, `looping` (1 wraps at the last frame, 0 stops on it) |
| `TraceInfo` | See [Collision](#collision) |
| `GameInfo` | `apiVersion`, `engineApiSize` (see [Version handshake](#version-and-size-handshake)) |

## Game exports

Every `Game.dll` must export these functions as `extern "C"`. The engine looks them up by name
with `GetProcAddress`. If any is missing, the DLL is refused.

| Export | Typedef | When it is called |
|--------|---------|-------------------|
| `GetGameInfo(GameInfo*)` | `GetGameInfoFunc` | First, right after the DLL is loaded, before anything else. Fills the version and the size of `EngineAPI` the game was compiled with. |
| `bool Game_Init(EngineAPI*)` | `GameInitFunc` | Once after load and a passed version check. Returning `false` aborts: at startup the engine exits; after a hot reload the engine runs without a game until `Game.dll` changes again. |
| `void Game_Update(float dt)` | `GameUpdateFunc` | Game logic, 0 to N times per frame at a fixed `dt`. |
| `void Game_Render(float alpha)` | `GameRenderFunc` | Once per rendered frame. `alpha` is the fraction of a tick since the last update. |
| `void Game_Shutdown()` | `GameShutdownFunc` | Before the DLL is unloaded (engine exit or hot reload). |

One export is optional. The engine looks it up the same way and simply does not call it when it
is missing:

| Export | Typedef | When it is called |
|--------|---------|-------------------|
| `void Game_LevelChanged(const char* previousMap, const char* map, const char* landmark)` | `GameLevelChangedFunc` | After a level change (`trigger_changelevel`, `changelevel`, `ChangeLevel_a`) loaded the new map and placed the player, before the first tick on it. `landmark` is the landmark the player arrived by, `""` when it started at `info_player_start`. `map` is `""` when the new map failed after the old one was already unloaded (its renderer data could not be built): no map is loaded and every entity handle is stale. Never `nullptr`. Not called for the `map` command. |

### Frame order and timing

The values come from `oldsrc/FrameTiming.h` and the main loop in `oldsrc/main.cpp`:

| Constant | Value | Meaning |
|----------|-------|---------|
| `kGameTickRate` | `60.0` | Game ticks per second. |
| `kGameTickSeconds` | `1.0 / 60.0` | The `dt` passed to `Game_Update`. It never changes. |
| `kMaxGameTicksPerFrame` | `10` | Upper bound on updates per rendered frame. A larger backlog is dropped (the phase is kept), so the game runs slower than real time instead of freezing. |

Per frame, in this order:

1. The engine sets the sound listener from the camera when a map is loaded. A game that calls
   `SetListener_a` in its tick overrides it for that frame.
2. `GameHost_Poll` checks `Game.dll` for a new build (see [Hot reload](#hot-reload)).
3. For each whole tick: `EntityWorld_Tick(dt)` (map entities move and think), then
   `Game_Update(dt)`.
4. A level change asked for during the frame happens (`ChangeLevel_RunPending`, see
   [Level changes](#level-changes)): the new map loads, the player is placed and
   `Game_LevelChanged` runs.
5. Sounds are updated.
6. If the window is minimised, rendering is skipped, so `Game_Render` is not called. Ticks
   keep running.
7. The map is drawn, then `Game_Render(alpha)` with
   `alpha = tickAccumulator / kGameTickSeconds`, then the console on top.

Draw calls (`DrawTexture_a`, `DrawSprite_a`) are only valid inside `Game_Render`.

## Version and size handshake

```cpp
constexpr u32 ENGINE_API_VERSION = 15;

struct GameInfo
{
    u32 apiVersion;
    u32 engineApiSize;
};
static_assert(sizeof(GameInfo) == 8, "...");
```

`LoadModule` in `oldsrc/GameModule.cpp` does this before it resolves any other export:

1. Look up `GetGameInfo`. If it is missing, log "built for an older engine" and refuse the DLL.
2. Call it and compare `info.apiVersion` with `ENGINE_API_VERSION` and `info.engineApiSize`
   with `sizeof(EngineAPI)`.
3. If either differs, log both versions and sizes and refuse the DLL.
4. Resolve `Game_Init`, `Game_Update`, `Game_Render`, `Game_Shutdown`. If one is missing,
   refuse the DLL. Then look up the optional `Game_LevelChanged`.

The size check catches a layout change that forgot the version bump.

Rules for changing the API:

- Bump `ENGINE_API_VERSION` whenever `EngineAPI` or the game exports change shape.
- Two branches that each bump it must not merge on the same number. The branch merged second
  takes the next value. (History in the header: 7 added entities on one branch and traces on
  another, 8 has both, 9 added `TraceInfo::hitEntity`, 10 added `ChangeLevel_a` and the
  optional `Game_LevelChanged` export, 11 added `SetEntityClassDefaults_a` and
  `GetEntityClassDefaults_a`, 12 added the combat functions, 13 added `DrawDebugLine_a`, 14 added
  `SetScriptActorOps_a`, 15 added `ReadTextFile_a`, `GetFileTime_a`, `GetMapName_a`, `RegisterCommand_a`,
  `RegisterTunable_a`, `ClearTunables_a` and `SetDebugPanelOps_a`.)
- `GameInfo` must never change. The engine calls `GetGameInfo` before it knows the game's
  version, so a larger `GameInfo` in a newer DLL would write past an older engine's copy. New
  data goes into `EngineAPI` or into a new export behind the version check.
- Add new functions to `EngineAPI` and assign them in `InitializeEngineAPI()` in
  `oldsrc/api.cpp`. A field left unassigned is a null pointer in the game.

## EngineAPI functions

`EngineAPI` has 67 function pointers. They are listed below in struct order, grouped by area.

### Global and logging

| Field | Signature | Description |
|-------|-----------|-------------|
| `Print_a` | `int (const char* msg, SysErrCode code)` | Writes `msg` to the log. `SYS_WARNING` logs a warning; `SYS_ERROR` and `SYS_FATAL` log an error; anything else is info. Returns `code`. The message shows in the in-game console and in `oldsrc.log`. |
| `PrintInt_a` | `void (i32 value)` | Test helper. Logs `[TEST] The integer is: <value>` at info level. |
| `GetWindow_a` | `void* ()` | The engine's window, a `GLFWwindow*` (`AppContext::g_window`). |
| `GetScreenSize_a` | `void (i32* outWidth, i32* outHeight)` | Current viewport size in pixels. Either pointer may be null. Writes 0 before the renderer is up. |

`SysErrCode` values: `SYS_OK = 0`, `SYS_WARNING = 1`, `SYS_ERROR = 2`, `SYS_FATAL = 3`.

### Textures

Coordinates are pixels with the origin at the top-left of the window.

| Field | Signature | Description |
|-------|-----------|-------------|
| `LoadWad3TextureByName_a` | `TextureHandle (const char* wadPath, const char* textureName)` | Loads a texture from a WAD3 file. `wadPath` is relative to the game folders. Null or `""` searches the mounted WADs in order. Logs a warning and returns `INVALID_HANDLE` if not found. |
| `CreateTextureIndexed8_a` | `TextureHandle (u32 width, u32 height, const u8* indices, const u8* palette, bool transparentMask)` | Builds a texture from `width * height` palette indices and a 256-entry RGB palette. With `transparentMask`, index 255 is transparent, like `{` WAD textures. `INVALID_HANDLE` for a zero size or a null pointer. |
| `GetTextureSize_a` | `bool (TextureHandle, u32* outWidth, u32* outHeight)` | Size in pixels. `false` for a bad handle. |
| `DrawTexture_a` | `void (TextureHandle, f32 x, f32 y, f32 w, f32 h, Color4f tint)` | Draws the texture in the rectangle. A bad handle draws nothing. |
| `FreeTexture_a` | `void (TextureHandle)` | Frees the texture. The handle is then refused. |

### Sprites

All frames of a `.spr` stay in the engine; the game chooses the frame to draw.

Frame numbers here count images: frames inside a frame group are numbered one after another,
and `frameCount` includes them. GoldSrc counts a whole group as one frame and picks the image
by time, so GoldSrc frame numbers (for example from map entities) do not match these for
sprites with groups. The API has no group lookup yet.

| Field | Signature | Description |
|-------|-----------|-------------|
| `LoadSprite_a` | `SpriteHandle (const char* sprPath)` | Loads a `.spr` file. |
| `GetSpriteInfo_a` | `bool (SpriteHandle, SpriteInfo* outInfo)` | Frame count, largest frame size and texture format. |
| `GetSpriteFrameInterval_a` | `f32 (SpriteHandle, u32 frame)` | Display interval of a frame, in seconds (0.1 when the file gives none). 0 for a bad handle or frame. |
| `DrawSprite_a` | `void (SpriteHandle, u32 frame, f32 x, f32 y, f32 w, f32 h, Color4f tint)` | Draws one frame. A bad handle or `frame >= frameCount` draws nothing. |
| `FreeSprite_a` | `void (SpriteHandle)` | Frees the sprite. |

### Studio models

A model is loaded once, together with its `<name>T.mdl` and `<name>01.mdl`... files. It is
placed in the world as instances. The engine draws every visible instance each frame, lit by
the map, starting the frame after it is spawned. Each instance plays its own sequence at the
sequence's fps times its framerate. Origins are world units; angles are pitch, yaw, roll in
degrees. `origin3` and `angles3` point to three floats; null leaves zeros on spawn and the
current value on `SetModelInstanceTransform_a`. New instances are visible. Instances keep their
model alive after `FreeModel_a`. Only instances the game spawned can be changed or freed
through these calls; map and console (`mdl_spawn`) instances are refused.

| Field | Signature | Description |
|-------|-----------|-------------|
| `LoadModel_a` | `ModelHandle (const char* mdlPath)` | Loads a model. `INVALID_HANDLE` if it cannot be loaded or no handle is free. |
| `GetModelInfo_a` | `bool (ModelHandle, ModelInfo* outInfo)` | Sequence, skin family, body and bone counts. |
| `GetModelSequenceInfo_a` | `bool (ModelHandle, u32 sequence, ModelSequenceInfo* outInfo)` | Name, frame count, fps and looping flag of a sequence. |
| `FreeModel_a` | `void (ModelHandle)` | Releases the game's handle. Live instances keep the model. |
| `SpawnModelInstance_a` | `ModelInstanceHandle (ModelHandle, const f32* origin3, const f32* angles3)` | Places an instance in the world. |
| `SetModelInstanceTransform_a` | `void (ModelInstanceHandle, const f32* origin3, const f32* angles3, f32 scale)` | Moves, turns and scales an instance. A `scale` of 0 or less means 1. |
| `SetModelInstanceSequence_a` | `void (ModelInstanceHandle, i32 sequence, f32 frame, f32 framerate)` | Starts `sequence` at `frame`. `framerate` multiplies its speed; `0` holds the frame. A sequence the model does not have logs a warning and changes nothing. |
| `SetModelInstanceAppearance_a` | `void (ModelInstanceHandle, i32 skin, i32 body)` | Selects skin family and body value. |
| `SetModelInstanceVisible_a` | `void (ModelInstanceHandle, bool visible)` | Shows or hides the instance. |
| `GetModelInstanceFrame_a` | `f32 (ModelInstanceHandle)` | The frame the instance is at now, drawn or not. |
| `FreeModelInstance_a` | `void (ModelInstanceHandle)` | Removes the instance. |

### Console variables

Cvars are shared with the engine console: `name` prints the value, `name value` sets it.
Names are case-insensitive. Registering a name that already exists keeps its current value
(for example one loaded from `config.cfg`), its default, flags and description, and replaces
the game callback and `userData` with the new ones. The callback runs after every change of the
value, from the console or from code; not on registration, and not when the new value equals
the old one. See [console.md](console.md).

| Field | Signature | Description |
|-------|-----------|-------------|
| `RegisterCvar_a` | `bool (const char* name, const char* defaultValue, u32 flags, const char* description, CvarChangedFunc_a onChange, void* userData)` | Registers or re-attaches a cvar. `onChange` may be null. `false` for a null or empty name. |
| `SetCvar_a` | `bool (const char* name, const char* value)` | Sets a value from code. Code can set `CVAR_READONLY` and `CVAR_CHEAT` cvars. `false` if the cvar does not exist. |
| `GetCvarFloat_a` | `f32 (const char* name)` | Value as float, 0 if the cvar does not exist. |
| `GetCvarInt_a` | `i32 (const char* name)` | Value as integer (clamped to the `i32` range), 0 if the cvar does not exist. |
| `GetCvarBool_a` | `bool (const char* name)` | `true` when the float value is not 0. |
| `GetCvarString_a` | `u32 (const char* name, char* outBuffer, u32 bufferSize)` | Copies the value, always null-terminated and truncated to fit. Returns the full length of the value, 0 if the cvar does not exist. |

Callback type: `void (*CvarChangedFunc_a)(const char* name, const char* value, void* userData)`.

`CvarFlags`:

| Flag | Value | Meaning |
|------|-------|---------|
| `CVAR_NONE` | `0` | |
| `CVAR_ARCHIVE` | `1 << 0` | Saved to `config.cfg` on quit. Ignored with `CHEAT` or `READONLY`. |
| `CVAR_CHEAT` | `1 << 1` | The console can only change it while `sv_cheats` is 1. |
| `CVAR_READONLY` | `1 << 2` | The console cannot change it; code still can. |

Because `GetCvarString_a` returns the full length, a caller can detect truncation:

```cpp
char value[64];
const u32 length = api->GetCvarString_a("game_sprite", value, sizeof(value));
if (length >= sizeof(value))
{
    // value was truncated; allocate length + 1 bytes and call again
}
```

### Sound

Names are relative to the `sound/` folder of the game folders, for example
`"weapons/pistol.wav"`; the `.wav` extension may be left out. A name is loaded once and stays
cached for the engine's lifetime, so sound handles survive a `Game.dll` reload. See
[sound.md](sound.md).

| Field | Signature | Description |
|-------|-----------|-------------|
| `PrecacheSound_a` | `SoundHandle (const char* name)` | Loads or finds the sound. `INVALID_HANDLE` if it cannot be loaded. A name that failed is not tried again until `Game.dll` is unloaded. |
| `EmitSound_a` | `SoundChannelHandle (SoundHandle, Vec3f origin, f32 volume, f32 attenuation, u32 flags)` | Starts the sound at `origin`. `volume` is clamped to 0..1. Returns `INVALID_HANDLE` when nothing started (bad handle, or every channel busy with a louder sound or with a loop the game started; those loops are never stolen). |
| `StopSound_a` | `void (SoundChannelHandle)` | Stops one playing instance. |
| `SetListener_a` | `void (Vec3f origin, Vec3f forward, Vec3f right)` | Where sounds are heard from, normally the camera. `forward` and `right` are unit vectors; `right` decides panning. Lasts until set again. |

A channel handle goes stale on its own when a non-looping sound ends or another sound steals
the channel.

Distance falloff works as in GoldSrc:

```
gain = volume * (1 - distance * attenuation / SOUND_NOMINAL_CLIP_DIST)
```

Each ear then gets `gain * (1 - dot)` (left) or `gain * (1 + dot)` (right), where `dot` is how
far the sound lies to the listener's right (-1 to 1), each capped at 1. A sound straight ahead
plays at `gain` in both ears.

| Constant | Value | Notes |
|----------|-------|-------|
| `ATTN_NONE` | `0.0f` | Full volume everywhere, centred (no panning). |
| `ATTN_NORM` | `0.8f` | Silent at 1250 units. |
| `ATTN_IDLE` | `2.0f` | |
| `ATTN_STATIC` | `1.25f` | |
| `SOUND_NOMINAL_CLIP_DIST` | `1000.0f` | |

`SoundFlags`: `SOUND_NONE = 0`, `SOUND_LOOP = 1 << 0` (loop the whole sound). A sound with a
cue point in its file always loops from the cue, with or without `SOUND_LOOP`.

### Entities

Entities are everything placed in a map (the entities lump), plus what the engine or the game
spawns later. Entity 0 is `worldspawn`, entity 1 is the player. Full details are in
[entities.md](entities.md) and [movement.md](movement.md).

Handle rules:

- A handle is the entity index plus a serial number that changes when the slot is freed. A
  handle kept after removal is refused: functions return `false` or `0` instead of reaching
  the slot's next entity.
- Removal is deferred to the end of the tick, so a removed handle stays readable for the rest
  of that tick. From the moment of `RemoveEntity_a` the entity no longer thinks, touches or
  takes new callbacks, and `IsEntityValid_a` returns `false`. The world (entity 0) and the
  player (entity 1) cannot be removed; `RemoveEntity_a` ignores them.
- The `Find*` functions skip entities already marked for removal.
- A handle holds 13 bits of slot index (`ENTITY_MAX` is 8192 entities) and a 19-bit serial.

Key rules:

- Keys are the map's key/value pairs, kept in file order and matched case-insensitively.
- Keys the engine uses (`origin`, `angles`, `model`, `targetname`, `target`, `rendermode`,
  `spawnflags`, ...) read back the current value, and setting them changes the entity. So
  `origin` follows the entity as it moves.
- Engine-only fields are read and set the same way: `velocity`, `avelocity`, `solid`,
  `movetype`, `effects`, `flags`, `nextthink`, `ltime`, `mins`, `maxs`, `health`. `absmin` and
  `absmax` (the world bounds) can only be read. Setting `flags` never sets `FL_KILLME`; use
  `RemoveEntity_a`.
- Engine fields always read back (as 0 or empty when nothing set them). Whether the map gave a
  key shows only in the key list (`GetEntityKeyCount_a`, `GetEntityKeyByIndex_a`).

Class rules:

- A map entity whose classname the game registered is spawned by the game's function.
  Otherwise the engine's own class spawns it, if one exists. Unknown classnames stay as plain
  entities with all their keys.
- Game classes win over engine classes of the same name. Classnames are case-insensitive;
  targetnames compare exactly.
- Think, touch and use callbacks set by the game replace the engine class's own for that
  entity.

| Field | Signature | Description |
|-------|-----------|-------------|
| `RegisterEntityClass_a` | `bool (const char* classname, EntitySpawnFunc_a spawn)` | Registers a game class. `false` for an empty name or a null `spawn`. |
| `GetEntityCount_a` | `u32 ()` | Highest entity index in use + 1. |
| `GetEntityByIndex_a` | `EntityHandle (u32 index)` | `INVALID_HANDLE` for a free slot. |
| `FindEntityByClassname_a` | `EntityHandle (EntityHandle after, const char* classname)` | Next match in index order after `after`. `INVALID_HANDLE` as `after` starts at entity 0. Returns `INVALID_HANDLE` when there are no more. A stale `after` ends the search. |
| `FindEntityByTargetname_a` | `EntityHandle (EntityHandle after, const char* targetname)` | Same, by `targetname`. |
| `FindEntityInSphere_a` | `EntityHandle (EntityHandle after, Vec3f origin, f32 radius)` | Same, for entities whose bounds (`origin + mins` .. `origin + maxs`) come within `radius` of `origin`, so large brushes are found by their edge. |
| `IsEntityValid_a` | `bool (EntityHandle)` | `false` for stale, free or removed entities. |
| `GetEntityKeyValue_a` | `bool (EntityHandle, const char* key, char* outValue, u32 valueSize)` | Copies the value, always null-terminated. `false` if the entity does not exist or the key is neither stored nor an engine field. |
| `SetEntityKeyValue_a` | `bool (EntityHandle, const char* key, const char* value)` | Sets a key. Engine keys and fields change the entity. |
| `GetEntityKeyCount_a` | `u32 (EntityHandle)` | Number of stored keys. |
| `GetEntityKeyByIndex_a` | `bool (EntityHandle, u32 index, char* outKey, u32 keySize, char* outValue, u32 valueSize)` | Key and value at `index`, in file order. |
| `GetEntityOrigin_a` | `bool (EntityHandle, Vec3f* outValue)` | Current origin. Typedef `GetEntityVectorFunc_a`. |
| `SetEntityOrigin_a` | `void (EntityHandle, Vec3f value)` | Typedef `SetEntityVectorFunc_a`. |
| `GetEntityAngles_a` | `bool (EntityHandle, Vec3f* outValue)` | Pitch, yaw, roll in degrees. |
| `SetEntityAngles_a` | `void (EntityHandle, Vec3f value)` | |
| `SetEntityModel_a` | `bool (EntityHandle, const char* model)` | `".mdl"` (studio model), `".spr"` (sprite) or `"*N"` (brush model N of the map); `""` clears the model. Goes through the `model` key. For a brush model it also sets the bounds. `false` for a stale handle, another extension or a brush model the map does not have. |
| `SpawnEntity_a` | `EntityHandle (const char* classname, const char* const* keyValuePairs, u32 pairCount)` | Spawns as if from the map, with `keyValuePairs[0 .. 2*pairCount)` as `"key", "value"` pairs. `INVALID_HANDLE` when no map is loaded or the class removed the entity while spawning. |
| `RemoveEntity_a` | `void (EntityHandle)` | Deferred removal (see above). |
| `SetEntityThink_a` | `void (EntityHandle, EntityThinkFunc_a think, f64 nextThink)` | `nextThink` is in entity time (`GetEntityTime_a`), or on the entity's own `ltime` for `MOVETYPE_PUSH`. `0` stops thinking. |
| `SetEntityTouch_a` | `void (EntityHandle, EntityTouchFunc_a touch)` | |
| `SetEntityUse_a` | `void (EntityHandle, EntityUseFunc_a use)` | |
| `UseEntity_a` | `void (EntityHandle target, EntityHandle activator, EntityHandle caller, i32 useType, f32 value)` | Uses one entity directly. |
| `UseEntityTargets_a` | `void (EntityHandle self, EntityHandle activator, i32 useType, f32 value)` | GoldSrc's `SUB_UseTargets`: after `self`'s `delay`, removes the `killtarget` entities and uses every entity named by `self`'s `target`. |
| `FireTargets_a` | `void (const char* targetname, EntityHandle activator, EntityHandle caller, i32 useType, f32 value)` | Uses every entity with that `targetname`. |
| `GetEntityTime_a` | `f64 ()` | Seconds of entity time. Starts at 1 when a map starts (0 means "never" for `nextthink`) and advances with the fixed game ticks while a map is loaded. Inside a think callback it is the time the think was due. |

Callback types:

| Typedef | Signature | Called when |
|---------|-----------|-------------|
| `EntitySpawnFunc_a` | `void (EntityHandle self)` | An entity of a registered class spawns. |
| `EntityThinkFunc_a` | `void (EntityHandle self)` | `nextthink` came. Call `SetEntityThink_a` again to keep thinking. |
| `EntityTouchFunc_a` | `void (EntityHandle self, EntityHandle other)` | A `SOLID_TRIGGER` `self` is overlapped by `other`, or two solid entities meet. |
| `EntityUseFunc_a` | `void (EntityHandle self, EntityHandle activator, EntityHandle caller, i32 useType, f32 value)` | `self` is used (a target fired at it, or `ent_fire`). `activator` started the chain, `caller` fired it. |

Enums and constants (GoldSrc values, so map keys and game code use the same numbers):

| Enum | Values |
|------|--------|
| `RenderMode` | `kRenderNormal = 0`, `kRenderTransColor` (1), `kRenderTransTexture` (2), `kRenderGlow` (3), `kRenderTransAlpha` (4), `kRenderTransAdd` (5) |
| `EntityUseType` | `USE_OFF = 0`, `USE_ON = 1`, `USE_SET = 2`, `USE_TOGGLE = 3` |
| `EntitySolid` | `SOLID_NOT = 0`, `SOLID_TRIGGER = 1`, `SOLID_BBOX = 2`, `SOLID_SLIDEBOX = 3`, `SOLID_BSP = 4` |
| `EntityMoveType` | `MOVETYPE_NONE = 0`, `MOVETYPE_WALK = 3`, `MOVETYPE_STEP = 4`, `MOVETYPE_FLY = 5`, `MOVETYPE_TOSS = 6`, `MOVETYPE_PUSH = 7`, `MOVETYPE_NOCLIP = 8`, `MOVETYPE_FLYMISSILE = 9`, `MOVETYPE_BOUNCE = 10` |

| Constant | Value | Field |
|----------|-------|-------|
| `EF_NODRAW` | `128` | `effects` |
| `FL_CLIENT` | `1u << 3` | `flags` |
| `FL_MONSTER` | `1u << 5` | `flags` |
| `FL_WORLDBRUSH` | `1u << 25` | `flags` |
| `FL_KILLME` | `1u << 30` | `flags`: removed at the end of the tick |

### Collision

Traces run against the loaded map: the world and its solid brush entities, through the map's
clip hulls as in GoldSrc. A trace moves a point or a box from `start` to `end` and stops in
front of the first thing in the way. Without a map nothing is hit and the calls return `false`
(the `TraceInfo` then has `fraction` 1 and `endPos` at `end`), and `PointContents_a` returns
`CONTENTS_EMPTY`. Only the world and `SOLID_BSP` brush entities block traces; point entities,
monsters and the player do not.

| Hull | Box | Use |
|------|-----|-----|
| 0 | a point | |
| 1 | `(-16 -16 -36)..(16 16 36)` | standing player |
| 2 | `(-32 -32 -32)..(32 32 32)` | large monsters |
| 3 | `(-16 -16 -18)..(16 16 18)` | crouching player |

A hull's box is centred on the traced position.

| Field | Signature | Description |
|-------|-----------|-------------|
| `PointContents_a` | `i32 (Vec3f point)` | `TraceContents` value at a point. |
| `TraceLine_a` | `bool (Vec3f start, Vec3f end, TraceInfo* out)` | Traces a point (hull 0). |
| `TraceHull_a` | `bool (Vec3f start, Vec3f end, i32 hull, TraceInfo* out)` | Traces one of the hulls above. A hull outside 0..3 traces as hull 0. |
| `TraceBox_a` | `bool (Vec3f start, Vec3f end, Vec3f mins, Vec3f maxs, TraceInfo* out)` | Traces any box, `mins`/`maxs` relative to `start` and `end`. Like GoldSrc it uses the hull the size fits (up to 8 wide: a point; up to 36 wide: hull 1, or hull 3 when 36 tall or less; else hull 2), placed at the box's bottom corner. Other sizes collide as that hull does. |

`TraceContents`: `CONTENTS_EMPTY = -1`, `CONTENTS_SOLID = -2`, `CONTENTS_WATER = -3`,
`CONTENTS_SLIME = -4`, `CONTENTS_LAVA = -5`, `CONTENTS_SKY = -6`.

`TraceInfo`:

| Field | Type | Meaning |
|-------|------|---------|
| `allSolid` | `u32` | The whole move was inside solid. |
| `startSolid` | `u32` | It started inside solid (`fraction` is then 0). |
| `inOpen` | `u32` | It went through empty space. |
| `inWater` | `u32` | It went through water, slime or lava. |
| `fraction` | `f32` | Part of the move done; 1 means nothing was hit. |
| `endPos` | `Vec3f` | Where it stopped. |
| `planeNormal` | `Vec3f` | The surface hit, facing the start. |
| `planeDist` | `f32` | Plane distance of that surface. |
| `hitEntity` | `EntityHandle` | `worldspawn` for the world, `INVALID_HANDLE` for nothing. |
| `hitModel` | `i32` | Brush model hit (`"*N"` is N, the world 0), -1 for nothing. |

### Level changes

| Field | Signature | Description |
|-------|-----------|-------------|
| `ChangeLevel_a` | `bool (const char* map, const char* landmark)` | Goes to `maps/<map>.bsp` as `trigger_changelevel` does, keeping the player's offset from the `info_landmark` named `landmark` (in both maps), its view angles, velocity and crouch. `landmark` may be `nullptr` or `""`: the player starts at `info_player_start`. Returns `false` (and logs why) when no map is loaded, `map` is empty or not found, or another change is already waiting. |

The change is only queued. It happens at the end of the frame's ticks, so it is safe to call
from a think, touch or use callback; the rest of the current tick still runs on the old map.
Every entity of the old map is freed by it, so entity handles kept from before are stale
afterwards (refused, as any stale handle). `Game_LevelChanged` tells the game when the new map
is in place. Only the player moves to the new map; see [entities.md](entities.md#level-changes)
for the details and what GoldSrc does that this does not.

### Class defaults

The model, box and spawn behaviour the engine gives a classname a map leaves without a model
(Half-Life's monsters, items and weapons). See
[entities.md](entities.md#class-defaults-monsters-items-and-weapons) for the precedence, the
built-in table and how such entities spawn.

| Field | Signature | Description |
|-------|-----------|-------------|
| `SetEntityClassDefaults_a` | `bool (const char* classname, const EntityClassDefaults* defaults)` | Replaces the built-in entry of `classname` (case-insensitive) or adds a class. `nullptr` removes the game's entry, so the built-in one, if any, is used again. Entities spawned afterwards use it. `false` for an empty classname. The strings are cut at their array size. Every entry the game set is forgotten when `Game.dll` unloads. |
| `GetEntityClassDefaults_a` | `bool (const char* classname, EntityClassDefaults* outDefaults)` | Copies the entry in use: the game's, else the built-in one. `false` when there is none or `outDefaults` is `nullptr`. A built-in box that depends on the map's model (`monster_generic`) is given as the box for any model other than `models/player.mdl`. |

| `EntityClassDefaults` field | Type | Meaning |
| --- | --- | --- |
| `model` | `char[64]` | Model path given as the `model` key. `""` leaves it to the map (`monster_generic`). |
| `mins`, `maxs` | `Vec3f` | The box, relative to the origin, given as `mins`/`maxs` when `ENTITY_DEFAULTS_SIZE` is set. |
| `flags` | `u32` | `ENTITY_DEFAULTS_MONSTER` (1): a monster (`FL_MONSTER`, `SOLID_SLIDEBOX`, idle by activity); without it an item (`SOLID_TRIGGER`, playing sequence 0 or the one given). `ENTITY_DEFAULTS_SIZE` (2): `mins`/`maxs` are given. `ENTITY_DEFAULTS_NO_DROP` (4): flies, swims or hangs, so it does not drop to the floor. `ENTITY_DEFAULTS_FROZEN` (8): `framerate` 0, holding the first frame of its sequence (corpses, items, weapons). `ENTITY_DEFAULTS_SCIENTIST_SKIN` (16): skin 1 with body 2 (Luther's head), else skin 0. |
| `body` | `i32` | 0 or more replaces the map's `body`; -1 keeps it. |
| `randomBodies` | `i32` | More than 0: a map `body` of -1 picks one of 0 .. `randomBodies` - 1. |
| `sequence` | `i32` | 0 or more: always this sequence instead of an idle. -1 otherwise. |
| `sequenceNames` | `char[128]` | A fixed sequence by name instead of an idle. Several names separated by commas: the entity's `pose` key picks one. `name+N`: that sequence or one of the N after it, picked per entity. `""` picks an idle. |

Only an entity with no game or engine class is spawned by the class defaults. A game class for
the same name gets the entry's `model`, `mins` and `maxs` as keys and does the rest itself.
After a hot reload, entities that got keys from an entry or were spawned by the class
defaults are spawned again with the new game's entries.

### Combat

Damage, bullet traces against hit boxes, the view model, effects and input. How they work is in
[combat.md](combat.md); a user of them is [weapons.md](weapons.md).

| Field | Signature | Description |
|-------|-----------|-------------|
| `SetEntityDamageHandlers_a` | `void (EntityHandle, EntityDamagedFunc_a, EntityKilledFunc_a)` | Makes the entity damageable and sets its handlers (either may be null). Handlers are dropped when `Game.dll` unloads. Entity 1 is damageable without it. |
| `DamageEntity_a` | `f32 (EntityHandle, const DamageInfo*)` | Takes `amount` of health, pushes along `direction * knockback`, runs the handlers. Returns the damage taken, 0 for something that cannot be hurt, is dead or is given a bad amount. |
| `TraceBullet_a` | `bool (Vec3f start, Vec3f end, EntityHandle ignore, BulletTraceInfo*)` | A ray through the map and the entities' hit boxes (boxes for entities without them). Fills the hit entity, hit box, hit group and `SurfaceMaterial`. True when something was hit. |
| `GetView_a` | `bool (ViewInfo*)` | Eye, angles, forward/right/up, the player's velocity and ground state. False without a map. |
| `GetInputButtons_a` | `u32 ()` | `INPUT_ATTACK`, `INPUT_ATTACK2`, `INPUT_RELOAD`, `INPUT_USE` bits held now. |
| `TakeWeaponSelect_a` | `i32 ()` | The slot asked for with `slotN` (1 and up), -1 for `lastinv`, 0 for nothing. Each request is returned once. |
| `PollModelEvents_a` | `u32 (ModelInstanceHandle, ModelEvent*, u32 max)` | Events of the instance's sequence passed since the last call. |
| `SetModelInstanceViewModel_a` | `void (ModelInstanceHandle, bool enabled, f32 fov, const f32* offset3)` | Draws the instance as the player's view model, at the eye plus `offset3` (forward, right, up) with its own field of view, after the world with a cleared depth buffer. |
| `AddDecal_a` | `void (i32 kind, Vec3f position, Vec3f normal, f32 size)` | A bullet hole or melee mark on a surface; `normal` must be a unit vector. |
| `AddMuzzleFlash_a` | `void (ModelInstanceHandle, i32 attachment, f32 size, f32 seconds)` | A short additive flash at a model attachment. |
| `DrawText_a` | `void (f32 x, f32 y, const char* text, Color4f, f32 scale)` | Text in window pixels for one frame. Call it every frame from `Game_Render`. |
| `DrawDebugLine_a` | `void (Vec3f from, Vec3f to, Color4f color)` | A thin camera-facing line in the world, drawn without depth testing, additively. At most 256 lines are kept; a line queued during `Game_Render` is drawn on the next frame, and the queue is cleared after each draw. Used for the AI debug drawing ([monsters.md](monsters.md)). |

### Scripted sequences

The engine runs the script entities ([scripted-sequences.md](scripted-sequences.md)). A game with its own
monsters hands the engine a table of functions to drive them with.

| Function | Signature | Meaning |
| --- | --- | --- |
| `SetScriptActorOps_a` | `void (const ScriptActorOps*)` | Gives the engine the game's table (it must stay valid while the game is loaded; the engine forgets it when the game unloads). Call it in `Game_Init`. Without it, scripts cannot take the game's monsters. |

`ScriptActorOps` members, each taking the monster's `EntityHandle` first (`script` is the script entity's handle):

| Member | Meaning |
| --- | --- |
| `IsActor(actor)` | Whether the game runs this entity as a monster a script can take. |
| `Claim(actor, script, flags)` | Takes it over; false when dead, held by another existing script, or fighting without `SCRIPT_ACTOR_OVERRIDE_AI`. `SCRIPT_ACTOR_NO_INTERRUPTION` makes it ignore damage. Calling it again for the same script is true. |
| `Release(actor, script, leaveCorpse)` | Gives it back; with `leaveCorpse` it stays where it is, dead and not solid. |
| `IsAlive(actor)` | |
| `TakeHurt(actor)` | Whether it was hurt since the last call. |
| `MoveTo(actor, goal, run)`, `MoveState(actor)` | Starts a walk or run to the floor under `goal`; the state is `SCRIPT_ACTOR_MOVE_BUSY`, `_ARRIVED` or `_FAILED`. |
| `TurnTo(actor, yaw)` | Turns on the spot; true once it faces `yaw`. |
| `Place(actor, origin, yaw)` | Puts it there. |
| `Play(actor, sequence)` | Plays the named sequence (any case) from its first frame; the seconds one pass takes, negative when the model has none. |

## Other declarations in api.h

```cpp
extern EngineAPI* api;
extern "C" DLL_EXPORT void InitializeEngineAPI();
extern "C" DLL_EXPORT EngineAPI* GetEngineAPI();
inline EngineAPI* Engine() { return GetEngineAPI(); }
```

- `api` is declared for both sides. The game defines it (`Game/main.cpp`) and sets it from
  the pointer passed to `Game_Init`.
- `InitializeEngineAPI` and `GetEngineAPI` are exported by the engine (`oldsrc/api.cpp`). The
  engine calls `InitializeEngineAPI()` at startup to fill the table, then passes
  `GetEngineAPI()` to the game host. `Engine()` is a shortcut for `GetEngineAPI()`. The game
  uses the pointer it receives in `Game_Init` and does not call these.

## Hot reload

The game host is `oldsrc/GameModule.cpp`. See also the "Game.dll and hot reload" section of
`README.md`.

How it works:

- `Game.dll` is looked up next to the executable. The engine never loads it directly. It
  copies it to the next free `Game_loaded_<n>.dll` (n from 0 to 63, taken in turn after the
  last copy, skipping the one loaded now and any a running engine holds) in the same folder and
  loads the copy, so the original stays unlocked and can be rebuilt while the engine runs. The
  copy and its PDB are deleted when that game is unloaded.
- Each copy gets its own `Game_loaded_<n>.pdb`, and the copy's debug record is pointed at it.
  A debugger that holds the PDB open then does not block the next link of `Game.pdb`.
- Copies left by a run that did not exit cleanly are deleted at startup (locked ones stay).
- The write time of `Game.dll` is checked at most every 0.5 seconds. A reload starts only
  after the write time has stayed the same for a whole poll interval, so a half-written DLL is
  not picked up.
- The new copy is loaded and version-checked first. Only then is the old game shut down and
  the new one initialised. If the new DLL is refused (wrong version, missing exports), the old
  game keeps running and that build is not tried again; only a newer build is. If the copy
  fails (usually the linker still holds the file), it is retried on the next poll.
- If `Game_Init` fails after a reload, the engine runs without a game until `Game.dll`
  changes again.

What the engine does when a game is unloaded (after `Game_Shutdown`):

| Resource | What happens |
|----------|--------------|
| Cvar callbacks | All game callbacks and their `userData` are cleared. The cvars and their values stay. |
| Entity classes and callbacks | Game classes are unregistered. Every entity's think, touch and use callbacks from the game are cleared. Entities of game classes stop thinking. |
| Textures and sprites | Every one still alive is freed; a warning gives the count. |
| Models and model instances | Everything owned by the game is freed; a warning gives the count. |
| Playing sounds | Channels started through the API are stopped; a warning gives the count. Sound handles stay valid. Names that failed to load are forgotten, so the next game tries them again. |

After the new `Game_Init` succeeds, entities of game classes are spawned again from their keys
by the new code. Entities that the old spawn functions created as children of those entities
are removed first, since spawning again creates them again.

Rules for game code:

- Do not keep function pointers, `userData` pointers or other pointers into the old DLL in the
  engine across a reload. The engine drops the ones it knows about; re-register everything in
  `Game_Init`.
- Free textures, sprites, models and instances in `Game_Shutdown`. The engine frees leftovers,
  but logs a warning.
- Store entity state that must survive a reload in entity keys, not in DLL globals, and have
  the spawn function read it back: after a reload the entity is spawned again from its keys.
  The `game_spinner` class in `Game/entities.cpp` keeps its on/off state in its own `spinning`
  key, but its spawn function sets that key to `1`, so a reload starts it turning again.
- Entity handles stay valid across a reload (entities live in the engine), but not across a
  level change or a `map` command, which free every entity. Texture, sprite and
  model handles do not, because the engine frees them. Sound handles do.
- Re-registering a cvar keeps its current value, so console changes survive a reload.

## Minimal Game.dll

Build it as a 64-bit DLL with `shared/` on the include path (the `Game` project does this; see
[building.md](building.md)).

```cpp
#include "api.h"

EngineAPI* api = nullptr;

namespace
{
    SpriteHandle g_sprite = INVALID_HANDLE;
    u32 g_frame = 0;
}

extern "C" DLL_EXPORT void GetGameInfo(GameInfo* outInfo)
{
    outInfo->apiVersion = ENGINE_API_VERSION;
    outInfo->engineApiSize = sizeof(EngineAPI);
}

extern "C" DLL_EXPORT bool Game_Init(EngineAPI* engineApi)
{
    api = engineApi;
    if (!api)
    {
        return false;
    }
    api->RegisterCvar_a("mygame_scale", "2", CVAR_ARCHIVE, "Sprite scale", nullptr, nullptr);
    g_sprite = api->LoadSprite_a("sprites/fire.spr");
    if (g_sprite == INVALID_HANDLE)
    {
        api->Print_a("Could not load the sprite", SYS_WARNING);
    }
    return true;
}

// Fixed 60 Hz tick
extern "C" DLL_EXPORT void Game_Update(float dt)
{
    SpriteInfo info = {};
    if (api->GetSpriteInfo_a(g_sprite, &info) && info.frameCount > 0)
    {
        g_frame = (g_frame + 1) % info.frameCount;
    }
}

// Once per frame; the only place where drawing is allowed
extern "C" DLL_EXPORT void Game_Render(float alpha)
{
    SpriteInfo info = {};
    if (!api->GetSpriteInfo_a(g_sprite, &info))
    {
        return;
    }
    const f32 scale = api->GetCvarFloat_a("mygame_scale");
    const Color4f white = { 1.0f, 1.0f, 1.0f, 1.0f };
    api->DrawSprite_a(g_sprite, g_frame, 16.0f, 16.0f,
        info.maxWidth * scale, info.maxHeight * scale, white);
}

extern "C" DLL_EXPORT void Game_Shutdown()
{
    api->FreeSprite_a(g_sprite);
    g_sprite = INVALID_HANDLE;
}
```

The sprite path is an example; use any `.spr` in the game folders (see
[filesystem.md](filesystem.md)). For a registered entity class, see `Game/entities.cpp`
(`game_spinner`): it uses `RegisterEntityClass_a`, key access, `SetEntityThink_a`,
`SetEntityUse_a` and `TraceLine_a`.
