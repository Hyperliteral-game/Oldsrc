# Sound

The engine plays GoldSrc `.wav` files through [miniaudio](https://github.com/mackron/miniaudio)
on a fixed set of channels. Distance fade and panning follow GoldSrc's rules and are computed by
the engine, not by miniaudio's 3D spatialiser. Sounds are heard from a single listener, which is
normally the camera.

Main files:

| File | What it holds |
| --- | --- |
| `oldsrc/Sound.h`, `oldsrc/Sound.cpp` | The sound system: sample cache, channels, output, console commands and cvars, EngineAPI functions. |
| `oldsrc/SoundSpatial.h` | The GoldSrc distance and panning math, free of miniaudio and engine state so `SoundTest` can check it. |
| `oldsrc/WavGS.h`, `oldsrc/WavGS.cpp` | The WAV parser (`ParseWavGS`), including GoldSrc cue points. Works on bytes in memory. |
| `oldsrc/MiniaudioConfig.h` | The miniaudio build options. Every file that uses miniaudio includes it through here. |
| `oldsrc/Miniaudio.cpp` | The only file that compiles miniaudio's implementation. |
| `shared/api.h` | The game-facing sound API: handles, `ATTN_*` constants, `SoundFlags`, function types. |
| `Tests/SoundTest/main.cpp` | Tests for the WAV parser, the gain math and an offline miniaudio mix. See [testing.md](testing.md). |

See also [architecture.md](architecture.md) for where sound sits in the frame,
[filesystem.md](filesystem.md) for how files are found, [formats.md](formats.md) for the WAV
format and [game-api.md](game-api.md) for the full `EngineAPI`.

## Backend

### miniaudio build options

`MiniaudioConfig.h` defines these before including `vendor/miniaudio/miniaudio.h`:

| Define | Why |
| --- | --- |
| `MA_NO_DECODING`, `MA_NO_ENCODING` | WAV files are decoded by the engine's own loader (cue points, engine file system). |
| `MA_NO_GENERATION`, `MA_NO_RESOURCE_MANAGER` | Not used. |
| `MA_ENABLE_ONLY_SPECIFIC_BACKENDS` with `MA_ENABLE_WASAPI`, `MA_ENABLE_DSOUND`, `MA_ENABLE_WINMM`, `MA_ENABLE_NULL` | Only the Windows backends, plus the null backend used by `-nosound`. |

These options change the size of miniaudio's structs, so any new file that uses miniaudio must
include `MiniaudioConfig.h`, never `miniaudio.h` directly.

### Opening the output

`Sound_Init(commandLine)` is called from `oldsrc/main.cpp` after the file system and entity
world are set up. It registers the cvars, then opens the output:

1. A miniaudio context with the default backend order (WASAPI first), or only
   `ma_backend_null` when `-nosound` is on the command line.
2. A `ma_engine` with `channels = 2`. The mix is always stereo, because panning works on
   exactly two ears, whatever speakers the device has.

If no audio device can be opened, the engine falls back to the null backend and logs a warning.
If even that fails, it logs an error and sounds are disabled: every start returns
`INVALID_HANDLE`. A missing device is never fatal.

On success the log shows a line like:

```
Sound: <backend> output "<device name>", <rate> Hz, 2 channels
```

### -nosound and the null output

`-nosound` on the command line, or `nosound 1` in the console, sends the output to miniaudio's
null device. Sounds still start, loop, end and advance in real time; nothing reaches the
speakers. This is meant for automated runs.

The `nosound` cvar is not archived on purpose. A saved `1` would silently mute every later run.

Changing `nosound` at runtime closes the output and opens the new one. Every channel that was
still playing is started again on the new output at the same playback position, under the same
channel handle. The game keeps the handles of its loops and never starts them again, so dropping
them would silence them for good. The log reports `Sound: N of M playing sounds carried over to
the new output`.

### Threads

The sound system is main thread only. miniaudio mixes on its own thread and reads each channel's
`ma_sound`, data source and the sample's PCM directly. That is why channels live in a fixed
array (`kMaxChannels = 64`) and samples are held through `std::unique_ptr`: those addresses must
not move while a sound plays.

`Sound_Shutdown()` must run before `oldsrc.dll` is unloaded, because the mixer thread runs code
in that DLL. `main.cpp` calls it on every exit path after `Sound_Init`, including the failure
paths.

## Sound files and the cache

Sounds are `.wav` files under `sound/` in the game folders, read through the engine file system
(`FS_ReadFile`). Accepted files (checked by `ParseWavGS`):

- uncompressed PCM (format tag 1),
- 8-bit (unsigned) or 16-bit (signed),
- mono or stereo,
- any sample rate above 0 and up to 384000 Hz,
- a `fmt ` chunk and a `data` chunk holding at least one whole frame.

Anything else (float, 24-bit, more channels, a wrong block align, no `fmt ` or `data` chunk) is
rejected with a warning: `Sound sound/<name> is not an 8 or 16-bit PCM mono/stereo WAV`. A file
that is not found logs `Sound sound/<name> not found`. A chunk that claims more bytes than the
file holds is cut to what is there, so a file truncated inside its `data` chunk still plays the
frames it has.

### Names

A name is normalised before lookup, so these all name the same file:

| Input | Cached as |
| --- | --- |
| `weapons\Pistol` | `weapons/pistol.wav` |
| `weapons/pistol.wav` | `weapons/pistol.wav` |
| `sound/weapons/pistol` | `weapons/pistol.wav` |

The rules, from `NormaliseName`: backslashes become `/`, the name is lower-cased, a leading
`sound/` is removed, and `.wav` is added when the last path part has no extension.

### Caching

A sound is loaded on first use and kept for the engine's lifetime. Nothing is ever unloaded.
`soundlist` shows every cached sound and the total PCM size.

A name that failed to load (missing or rejected) is remembered, so a game asking for a missing
sound every frame does not read the disk and log a warning each time. The failed name is tried
again:

- by the console's `play` and `playvol` (someone may just have added the file),
- by anything, after `Game.dll` is unloaded (`Sound_StopGameChannels` clears the list, since a
  hot-reloaded game may come with the missing files).

## Looping and cue points

A channel loops when either of these is true:

- the file has a cue point (`WavSound::loopStart >= 0`), or
- it was started with the `SOUND_LOOP` flag.

### Files with a cue point

This is the GoldSrc behaviour. The part before the first cue point plays once, as an intro. Then
the sound loops from the cue to the loop end forever. The loop end is:

- the end of the file, or
- cue + the length of a `"mark"` labelled region (`LIST` / `adtl` / `ltxt` chunk) for that cue
  point, as the GoldSrc tools write it. The length is used only when it ends before the file
  does.

A cue point at or past the end of the data has nothing to loop; the sound then plays once.

A file with a cue point always loops, with or without `SOUND_LOOP`. This includes sounds started
with `play`, which then loop until `stopsound`.

### SOUND_LOOP without a cue point

The whole file loops, from frame 0 to the end.

### How it is played

For a file with a cue point, the engine sets the loop range on the channel's data source with
`ma_data_source_set_loop_point_in_pcm_frames`; a `SOUND_LOOP` sound without a cue keeps the
default range, the whole file. Looping is then turned on with `ma_sound_set_looping`.
Every frame, `TrackProgress` reads the playback cursor and counts frames played and loops. The
total comes from the frames the sound has mixed, converted from the engine rate to the WAV's
rate, because the cursor alone cannot tell how often a short loop wrapped between two frames.

## Channels and stealing

Sounds play on `snd_maxchannels` channels (default `32`, clamped to `1`-`64`). Each start goes
through `PickChannel`:

1. A free channel is used if there is one.
2. Otherwise a victim is chosen among the playing channels:
   - loops the game started (`EmitSound_a` with a looping result) are never taken,
   - the quietest channel is taken first; loudness is the louder ear's gain,
   - between equally quiet channels, the one with the fewest frames left goes first; a loop
     counts as never ending.
3. The victim is stopped and reused only if it is not louder than the new sound. If every
   candidate is louder, or every channel holds a game loop, the new sound is dropped and the
   start returns `INVALID_HANDLE`.

Game loops are protected because the game keeps their handle and does not start them again.
A stolen ambient would stay silent for good. Out of earshot such a loop keeps playing at gain 0.

Lowering `snd_maxchannels` at runtime stops every channel at an index past the new limit right
away, game loops included.

### Channel handles

A `SoundChannelHandle` holds the channel index + 1 in the low 8 bits and a generation in the
24 bits above. `0` (`INVALID_HANDLE`) is never a valid handle. The generation moves on each time
a channel is freed, so a handle goes stale when its sound ends, is stopped or is stolen. Passing a
stale handle to `StopSound_a` does nothing. A stale handle matches a later sound only after about
16 million reuses of the same channel.

## Positional sound

`Sound_ComputeGains` in `SoundSpatial.h` gives each ear a gain.

Distance fade, linear like GoldSrc:

```
fade = 1 - distance * attenuation / SOUND_NOMINAL_CLIP_DIST     // SOUND_NOMINAL_CLIP_DIST = 1000
```

Panning, from `dot` = the direction to the sound projected on the listener's right vector
(`1` = fully right, `-1` = fully left):

```
left  = clamp(volume * fade * (1 - dot), 0, 1)
right = clamp(volume * fade * (1 + dot), 0, 1)
```

So a sound straight ahead is heard at full volume in both ears, and each ear is capped at 1.
A sound at the listener's own position (closer than 0.001 units) has no direction and is
centred. `attenuation <= 0` (`ATTN_NONE`) is not positional: full volume in both ears.

Attenuation constants from `shared/api.h`:

| Constant | Value | Silent at |
| --- | --- | --- |
| `ATTN_NONE` | `0.0` | never (not positional) |
| `ATTN_NORM` | `0.8` | 1250 units |
| `ATTN_STATIC` | `1.25` | 800 units |
| `ATTN_IDLE` | `2.0` | 500 units |

miniaudio takes one volume and one pan per sound, not two ear gains.
`Sound_GainsToVolumePan` converts them for `ma_pan_mode_balance`: the louder ear's gain becomes
the volume, and the pan scales the quieter ear down to its ratio. Sounds are created with
`MA_SOUND_FLAG_NO_SPATIALIZATION`, so miniaudio adds no 3D processing of its own.

The `volume` passed to a start is clamped to `0`-`1` (a non-finite value becomes `0`). A
negative or non-finite attenuation becomes `0` / `ATTN_NONE`. The `volume` cvar is applied on top
as the engine's master volume.

## The listener

The listener has an origin and forward, right and up unit vectors. Only `right` affects the
sound (panning), as in GoldSrc; the others are kept for display. The default listener is at the
origin, facing +x, with right = (0, -1, 0).

Who sets it, in frame order (`oldsrc/main.cpp`):

1. While a map is loaded, the engine sets it from the camera (`Sound_SetListener`) every frame,
   after the camera and player update.
2. The game's ticks run (as many fixed ticks as real time allows, possibly none this frame).
   A game that calls `SetListener_a` there has the last word for this frame.
3. `Sound_Update()` runs after the ticks. It frees channels whose non-looping sound ended, updates
   progress and applies the gains for the current listener to every channel. Sounds started or
   moved this frame are therefore spatialised before the frame ends.

Without a map, the listener stays where it was last put: by `snd_listener` in the console or by
the game's `SetListener_a`.

On a map, a game that wants its own listener has to set it in every tick: on a frame where no
tick runs, the camera's listener from step 1 is the one used. A listener set from the game's
render callback is overwritten by the camera on the next frame before any tick reads it.

`SetListener_a` has no up vector; the engine computes it as `right x forward`.

## Game API

The game reaches the sound system through four `EngineAPI` members (declared in
`shared/api.h`, wired in `oldsrc/api.cpp`):

| Member | Signature | Engine function | Notes |
| --- | --- | --- | --- |
| `PrecacheSound_a` | `SoundHandle (const char* name)` | `Sound_PrecacheForGame` | Loads and caches the sound. `INVALID_HANDLE` if it cannot be loaded. Handles stay valid for the engine's lifetime, across `Game.dll` reloads. |
| `EmitSound_a` | `SoundChannelHandle (SoundHandle, Vec3f origin, f32 volume, f32 attenuation, u32 flags)` | `Sound_EmitForGame` | Starts the sound at `origin`. `INVALID_HANDLE` when nothing was started (bad handle, no output, or every channel busy with a louder sound or a game loop). |
| `StopSound_a` | `void (SoundChannelHandle)` | `Sound_StopForGame` | Stops that channel. A stale handle is ignored. |
| `SetListener_a` | `void (Vec3f origin, Vec3f forward, Vec3f right)` | `Sound_SetListenerForGame` | Moves the listener until it is set again. |

Flags (`SoundFlags`):

| Flag | Value | Meaning |
| --- | --- | --- |
| `SOUND_NONE` | `0` | Play once (unless the file has a cue point). |
| `SOUND_LOOP` | `1 << 0` | Loop the whole sound. |

Every channel started through `EmitSound_a` is marked as owned by the game. Before `Game.dll` is
unloaded (including a hot reload), `Sound_StopGameChannels` stops all of them, because a looping
sound would otherwise play forever with nobody left to stop it. `GameModule.cpp` logs
`Game left N sounds playing; stopped them` when this happens. Sounds started from the console are
not game-owned and keep playing.

### Example

A looping ambient sound, as the demo game does it (`Game/triangle.cpp`, `PlayGameSound`):

```cpp
SoundChannelHandle g_ambient = INVALID_HANDLE;

void StartAmbient(Vec3f origin)
{
    const SoundHandle sound = api->PrecacheSound_a("ambience/wind1");
    if (sound == INVALID_HANDLE)
    {
        return; // missing or not a supported WAV; already logged once by the engine
    }
    g_ambient = api->EmitSound_a(sound, origin, 1.0f, ATTN_NORM, SOUND_LOOP);
}

void StopAmbient()
{
    if (g_ambient != INVALID_HANDLE)
    {
        api->StopSound_a(g_ambient);
        g_ambient = INVALID_HANDLE;
    }
}
```

The demo game exposes this through its `game_sound` cvar: `game_sound "<sound> [x y z]"` loops
that sound at that position with `ATTN_NORM` (position `0 0 0` when left out). An empty value
stops it. The game reads the cvar again when it starts, so after a hot reload the sound plays
again from a new handle.

## Console commands

Registered by `Sound_RegisterCommands`. See [console.md](console.md) for the console itself.

| Command | Usage | What it does |
| --- | --- | --- |
| `play` | `play <sound> [sound ...]` | Plays each sound at full volume, not positional (`ATTN_NONE`). Retries names that failed before. |
| `playvol` | `playvol <sound> <volume> [<sound> <volume> ...]` | Same, with a volume (0 to 1) per sound. |
| `stopsound` | `stopsound` | Stops every playing sound, game sounds included. |
| `soundlist` | `soundlist` | Lists the cached sounds: rate, bits, mono/stereo, frames, length, loop range, and the total size. |
| `soundinfo` | `soundinfo` | Prints the backend, device, rate, channel count, master volume and frames mixed, the listener, and every playing channel. |
| `snd_listener` | `snd_listener <x> <y> <z> [yaw]` | Moves the listener (yaw in degrees, `0` = facing +x, no pitch or roll). With fewer than three numbers, prints the listener position. On a map the camera overrides it on the next frame. |

## Cvars

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `volume` | `0.7` | yes (`CVAR_ARCHIVE`) | Master volume, 0 to 1. Applied to the miniaudio engine on change. |
| `snd_maxchannels` | `32` | yes (`CVAR_ARCHIVE`) | Sounds that can play at once, clamped to 1-64. Lowering it stops the channels above the new limit. |
| `snd_show` | `0` | no | `1` draws the backend and frames mixed, then the playing channels, in the top-left corner (gain per ear, cursor / length, time played, loop). `2` also logs every start, loop, steal, drop, end and stop. |
| `nosound` | `0` (`1` with `-nosound`) | no | `1` sends the output to the null device, `0` to the audio device. Switches at runtime and carries playing sounds over. |

The `snd_show` overlay is drawn on ImGui's background draw list, so the console covers it when
open.

## Checking it without hearing it

With the assets written by `tools/make_test_assets.py` (`sound/test_tone.wav`,
`test_tone8.wav`, `test_stereo.wav`, `test_loop.wav`, written to `test_assets/` by default and
copied next to `Launcher.exe`), this runs the whole path silently and logs every channel event:

```
Launcher.exe -nosound +volume 0 +snd_show 2 +play test_loop +game_sound "test_tone 0 300 0" +wait 120 +soundinfo +quit
```

Without a map the listener stays at the origin facing +x, so `test_tone` at `0 300 0` is on the
listener's left: the log shows it at `L 1.000 R 0.000`.

`Tests/SoundTest` checks the WAV parser (valid files, truncated and damaged input, rejected
formats, cue and mark handling), the gain and pan math, and mixes sounds offline through
miniaudio to check the real levels and loop order. It never opens an audio device. See
[testing.md](testing.md).

## Limitations

- One listener only. Only its right vector matters; there is no front/back or up/down cue.
- No occlusion, no room effects or DSP, no Doppler, no pitch control.
- No per-entity channels (GoldSrc's `CHAN_*` slots): a new sound never replaces an entity's
  previous one by itself. The game has to stop it through its handle.
- A playing sound cannot be moved or have its volume changed. To move it, stop it and emit it
  again.
- Only 8 and 16-bit PCM WAV, mono or stereo. No compressed formats, no streaming, no sentences
  (`!` names) or sound groups.
- The sample cache never shrinks; every sound loaded stays in memory until shutdown.
- At most 64 channels (`kMaxChannels`). When every channel holds a game loop, new sounds are
  dropped.
- Lowering `snd_maxchannels` stops game loops above the limit too, and the game is not told: its
  handles just go stale.
- A failed name is not retried by `PrecacheSound_a` until `Game.dll` is unloaded. Adding the file
  while the same game runs needs a reload (or `play` from the console, which retries and caches
  it on success).
