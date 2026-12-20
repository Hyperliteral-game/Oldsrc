# Console and configuration

This page covers the developer console: how to open it, how command lines are parsed, binds,
`config.cfg`, the launcher command line, and a full reference of every console command and
cvar the code registers.

Main source files:

| File | Contents |
| --- | --- |
| `oldsrc/Console.h`, `oldsrc/Console.cpp` | Console window, command buffer, tokenizer, `exec`, `wait`, binds, `config.cfg` writer |
| `oldsrc/Cvar.h`, `oldsrc/Cvar.cpp` | Cvar registry, flags, set rules, archived cvar writer, EngineAPI cvar functions |
| `oldsrc/KeyNames.h`, `oldsrc/KeyNames.cpp` | Key names used by `bind` |
| `oldsrc/main.cpp` | Engine cvars and commands, launcher command line (`+commands`, `-console`, video options) |
| `oldsrc/Init.cpp` | Console key character filter, Alt+Enter |
| `shared/api.h` | `CvarFlags` and the cvar functions of the `EngineAPI` |

See also [index.md](index.md), [architecture.md](architecture.md) and
[filesystem.md](filesystem.md) (where cfg files are found and written).

## Console window

The console is a Dear ImGui window that slides down from the top of the screen. It covers
42% of the window height (at least 180 pixels).

| Key | Action |
| --- | --- |
| `` ` `` / `~` (the key below Esc) | Open or close the console. Checked as `GLFW_KEY_GRAVE_ACCENT`, so it is the same physical key on every layout. |
| Esc | Close the console. |
| Enter | Run the typed line. |
| Tab | Complete a command or cvar name. |
| Up / Down | Walk through the history. |
| Alt+Enter | Toggle `vid_fullscreen` (handled in `Init.cpp`, works with the console open or closed). |

Details from the code:

- The character the console key types (`` ` ``, `'`, `²`, `§` ... depending on the layout) is
  dropped before ImGui sees it, so it never appears in the input line.
- While the console is open, gameplay input is blocked and the mouse cursor is released. It
  is captured again on close if it was captured before.
- Typed lines are echoed as `> line`. A line is added to the history unless it equals the
  previous entry.
- Output lines are coloured: warnings are prefixed `[WARN] ` (yellow), errors `[ERR]  ` (red).
  All of them also go to `oldsrc.log` through the engine logger.
- The output keeps at most `con_maxlines` lines (never fewer than 16). Older lines are dropped.
- Typing any line while a `wait` is pending ends the wait, with a warning that gives the
  frames that were left. This is the way out of a mistyped `wait 100000`.

### Tab completion

Completion only works on the first word of a command (the start of the line or the word
after a `;`). It matches command and cvar names that start with the text before the cursor.

- One match: the word is replaced by the full name and a space.
- Several matches: the candidates are printed and the word is completed as far as they all
  agree.

## Command syntax

### Lines and separators

Text sent to the console goes into a command buffer (`Console::AddText`) and is run by
`Console::ExecuteBuffer`. The buffer is split into commands at:

- a newline;
- a `;` outside double quotes;
- `//` outside double quotes. The rest of that line is a comment.

```
echo one; echo two          // two commands, then a comment
echo "a;b"                  // one argument: a;b
```

### Arguments

`Console::Tokenize` splits a command on whitespace. Text in double quotes is one argument,
without the quotes. An unterminated quote runs to the end of the line. A `"` inside an
unquoted word ends that word. There are no escape characters.

The first word is the command name. Names of commands and cvars are case-insensitive (they are
stored in lower case).

### How a command is resolved

1. If a command with that name exists, it runs with all tokens (`args[0]` is the name).
2. Otherwise, if a cvar with that name exists:
   - `name` prints `"name" is "value" (default "default")` and the description.
   - `name value ...` sets it. Extra tokens are joined with single spaces, so
     `game_model_origin 0 300 0` works without quotes.
3. Otherwise `Unknown command: '<name>' (type 'help' for commands)` is logged as an error.

Commands win over cvars of the same name.

### `+` and `-` commands

A command whose name starts with `+` is a "button": it is held while its key is down. Each
button has a matching `-` command that releases it. The buttons are registered in
`oldsrc/Camera.cpp` with a counter (0 to 2), so two keys bound to the same button keep it down
until both are released.

When a bound key is pressed, the bind runs. When it is released, the engine runs `-x` for every
`+x` in the bind (`MakeReleaseCommand`). For example a bind `"+forward; +speed"` releases as
`-forward; -speed`. Other commands in the bind run only on press.

### `wait`

`wait [frames]` pauses the command buffer for that many frames (default 1, values below 1
count as 1). Commands after it stay in the buffer and run when the wait ends. This lets a
script let the game run between commands:

```
Launcher.exe +exec test.cfg +wait 60 +screenshot test +quit
```

### `exec`

`exec <file>` reads a file through the virtual file system (a mod's file wins over the base
game's, see [filesystem.md](filesystem.md)) and inserts its text at the front of the command
buffer, as GoldSrc does. So the file's commands run before whatever was queued after the
`exec`.

- A UTF-8 byte order mark at the start of the file is skipped.
- Nesting is limited to 32 levels. A cfg that execs itself stops there with an error.
- At most 10000 commands run per frame. The rest run on the next frames, with one warning.
  Nothing is thrown away, so a `+quit` queued after a huge cfg still runs.

### Aliases

There is no `alias` command. Use a bind with several commands, or a cfg file run with `exec`.

## Binds

| Command | Effect |
| --- | --- |
| `bind <key>` | Print the key's command, or that it is not bound. |
| `bind <key> <command>` | Bind the key. |
| `unbind <key>` | Remove one bind. |
| `unbindall` | Remove every bind. |
| `bindlist` | List the binds. |

```
bind f5 screenshot
bind k "echo a; echo b"      // one quoted argument: stored as is
bind j echo "a b"            // several arguments: joined back with the quotes they need
bind mouse1 +jump
```

Rules from the code:

- Key names are case-insensitive. Unknown names are refused with `Unknown key name`.
- `ESCAPE` cannot be bound: it closes the console.
- The console key has no name on purpose, so it cannot be bound.
- Binds do not fire while the console is open, or while ImGui wants the keyboard or mouse.
  Pending releases of `+` commands still run, so a key held when the console opens is
  released properly.
- `MWHEELUP` and `MWHEELDOWN` are pressed and released in the same frame: a `+` command on
  the wheel runs its `-` command right after.

### Key names

| Names | Keys |
| --- | --- |
| `a` ... `z`, `0` ... `9` | Letters and digits |
| `F1` ... `F12` | Function keys |
| `SPACE`, `ENTER`, `TAB`, `ESCAPE`, `BACKSPACE` | |
| `UPARROW`, `DOWNARROW`, `LEFTARROW`, `RIGHTARROW` | Arrow keys |
| `SHIFT`, `RSHIFT`, `CTRL`, `RCTRL`, `ALT`, `RALT` | Left and right modifiers |
| `INS`, `DEL`, `HOME`, `END`, `PGUP`, `PGDN`, `PAUSE`, `CAPSLOCK` | |
| `SEMICOLON`, `-`, `=`, `[`, `]`, `\`, `'`, `,`, `.`, `/` | Punctuation (`;` needs a name because it separates commands) |
| `KP_0` ... `KP_9`, `KP_ENTER`, `KP_PLUS`, `KP_MINUS`, `KP_MULTIPLY`, `KP_SLASH`, `KP_DEL` | Keypad |
| `MOUSE1` ... `MOUSE8` | Mouse buttons (`MOUSE1` is the left button) |
| `MWHEELUP`, `MWHEELDOWN` | Mouse wheel |

A key without a name is written as `KEY<n>` (its GLFW code) by `bindlist` and `config.cfg`.
That form is not read back by `bind`.

### Default binds

`Console::RunStartupConfigs` adds these after the cfg files have run:

| Key | Command |
| --- | --- |
| `w` | `+forward` |
| `s` | `+back` |
| `a` | `+moveleft` |
| `d` | `+moveright` |
| `space` | `+jump` |
| `ctrl` | `+duck` |
| `shift` | `+speed` |

- The weapon binds (`mouse1` `+attack`, `mouse2` `+attack2`, `r` `+reload`, `1` to `5` `slot1` to `slot5`, `q`
  `lastinv`, `e` `+use`) are added one by one when their command is bound nowhere and the key is free.
- The seven above are added only when no key is bound to any of these seven commands (the first start, or
  an old `config.cfg`). A key that already has another command is left alone.
- Older builds bound Space to `+moveup` and Ctrl to `+movedown`. If `+jump` (or `+duck`) is not
  bound anywhere and the key still has the old command, it is changed to the new one. Shift
  gets `+speed` if Shift is free and `+speed` is not bound anywhere.

## Cvars

A cvar is a named string value with a default, a description, flags and an optional change
callback. The registry is in `oldsrc/Cvar.cpp`.

- Names are case-insensitive and stored in lower case.
- Registering a name that exists returns the existing cvar and keeps its value. This is how
  game cvars survive a hot reload of `Game.dll`.
- Each change parses the value once into `floatValue` and `intValue` (`strtod`; for
  `intValue`, out-of-range values are clamped to the `int` range and NaN reads as 0).
- Setting the same value again does nothing and calls no callback.
- Many readers clamp the value where they use it (see the tables below). The stored string is
  not changed.

### Flags

Defined in `shared/api.h` (`CvarFlags`):

| Flag | Letter in `cvarlist` | Meaning |
| --- | --- | --- |
| `CVAR_NONE` | | No flag. |
| `CVAR_ARCHIVE` | `A` | Saved to `config.cfg`. Ignored together with `CHEAT` or `READONLY`. |
| `CVAR_CHEAT` | `C` | The console can only change it while `sv_cheats` is 1. |
| `CVAR_READONLY` | `R` | The console cannot change it. Code still can. |

The `CHEAT` and `READONLY` checks apply to values set from the console: typed, run by `exec`,
by a bind or from the command line. Engine code and `SetCvar_a` from the game can always set.
No cvar in the current code uses `CHEAT` or `READONLY`.

### Cvars from the game

`Game.dll` uses `RegisterCvar_a`, `SetCvar_a`, `GetCvarFloat_a`, `GetCvarInt_a`,
`GetCvarBool_a` and `GetCvarString_a` from the `EngineAPI` (see [game-api.md](game-api.md)).
The change callback of a game cvar is kept apart from engine callbacks and is cleared before
the DLL is unloaded (`Cvar_ClearGameCallbacks`). The new DLL registers it again.

## Startup order and config files

The order in `Entry` (`oldsrc/main.cpp`):

1. `FS_Init` reads `-game`.
2. Video options (`-width`, `-height`, `-fullscreen`, `-windowed`) are read and the window is
   created. The console is created with it.
3. Engine cvars and commands are registered, with the commands and cvars of the file system,
   WAD, camera, player, map, level change, studio model and entity systems. `EntityWorld_Init` then registers
   the sky light cvars and loads the FGD files, `Sound_Init` registers the sound cvars (and
   reads `-nosound`) before the sound commands, and `MapRender_Init` registers the rendering
   cvars.
4. `Game.dll` is loaded and registers its cvars.
5. `config.cfg` and then `autoexec.cfg` are run, each only if it exists in the search paths.
6. Default binds are added (see above).
7. The `+commands` of the command line are queued. They run from the first frame, so they win
   over both cfg files.

| File | Written by | Purpose |
| --- | --- | --- |
| `config.cfg` | The engine, on quit and on `host_writeconfig` | Binds and archived cvars. Overwritten every time. |
| `autoexec.cfg` | You | Your own settings. Runs after `config.cfg`, never overwritten. |

`config.cfg` is written to the write folder: `valve/`, or the mod folder with `-game`
(see [filesystem.md](filesystem.md)). It is written when the main loop ends normally, which
includes `quit` and closing the window. Its layout:

```
// Written by the engine on quit, changes here are overwritten. Use autoexec.cfg for your own settings.
unbindall
bind "a" "+moveleft"
bind "F5" "screenshot"
...
con_maxlines "2048"
fov "90"
...
```

- `unbindall` comes first, so a key unbound in a session stays unbound after a restart.
- Cvars are written in name order. Only `CVAR_ARCHIVE` cvars without `CHEAT` or `READONLY` are
  saved.
- A bind whose command contains quotes is written without outer quotes, because quotes cannot
  nest. Such a command must not also contain a `;` outside its quotes: it cannot be written
  back in a form a cfg line can carry.

## Launcher command line

```
Launcher.exe [-game <mod>] [-windowed | -fullscreen] [-width <w> -height <h>] [-console] [-nosound] [+command args ...]
```

| Option | Read in | Effect |
| --- | --- | --- |
| `-game <mod>` | `FileSystem.cpp` | Adds `<exe folder>/<mod>` as the first search path and write folder. Must be a plain folder name. |
| `-width <w>`, `-w <w>` | `main.cpp` | Start width. |
| `-height <h>`, `-h <h>` | `main.cpp` | Start height. |
| `-fullscreen`, `-full` | `main.cpp` | Start borderless fullscreen. |
| `-windowed`, `-window` | `main.cpp` | Start in a window. |
| `-console` | `main.cpp` | Start with the console open. |
| `-nosound` | `Sound.cpp` | Sets `nosound 1` (null audio output). |
| `+command args` | `main.cpp` | Queues `command args` as a console command. |

How `+commands` are split (`QueueCommandLine`):

- An unquoted token starting with `+` starts a new command. The following tokens are its
  arguments, up to the next `+name` or `-name` token.
- An unquoted token starting with `-` followed by a digit or `.` is an argument (a negative
  number), not an option.
- A quoted token is always an argument, so `+bind mouse1 "+jump"` keeps `+jump`.
- Arguments that the buffer would split or cut (empty, spaces, tabs, `;` or `//`) are quoted
  again before queuing.

```
Launcher.exe -console +map test_box +r_speeds 1
Launcher.exe -nosound +volume 0 +snd_show 2 +play test_loop +wait 120 +soundinfo +quit
```

## Command reference

All 60 commands registered with `Console::RegisterCommand`. The description column sums up
the registered text that `cmdlist` prints; that text is often worded differently and usually
ends with the usage. The game cannot register commands: the `EngineAPI` has
no function for it.

### Console core (`oldsrc/Console.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `help` | | List command names. |
| `clear` | | Clear the console output. |
| `echo` | `[text ...]` | Print the arguments, joined with spaces. |
| `cmdlist` | `[prefix]` | List commands with descriptions and a count. |
| `cvarlist` | `[prefix]` | List cvars with flags (`A`, `C`, `R`), value and description. |
| `exec` | `<file.cfg>` | Run the commands in a cfg file. |
| `wait` | `[frames]` | Pause the command buffer (default 1 frame). |
| `bind` | `<key> [command]` | Bind a key to a command, or print its bind. |
| `unbind` | `<key>` | Remove a key binding. |
| `unbindall` | | Remove every key binding. |
| `bindlist` | | List key bindings. |
| `host_writeconfig` | | Save binds and archived cvars to `config.cfg` (also done on quit). |

The `cmdlist` and `cvarlist` prefix is compared as typed with the lower-case names, so use a
lower-case prefix, for example `cvarlist sv_`.

### Engine (`oldsrc/main.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `quit` | | Exit the engine. Ends the frame loop normally, so `config.cfg` is written. |
| `screenshot` | `[name]` | Save the next frame, console included, to `screenshots/<name>.bmp` in the write folder. Without a name: the first free `shotNNNN.bmp`. Characters not allowed in file names become `_`. |
| `vid_size` | `<width> <height>` | Set the window size (at least 320x200). Without arguments, print the back buffer size. In fullscreen it sets the size used when leaving fullscreen. |

### File system and WADs (`oldsrc/FileSystem.cpp`, `oldsrc/WadManager.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `path` | | List the search paths in order (missing folders marked) and the write folder. |
| `wad_add` | `<file.wad> [more files]` | Add WAD files to the texture search list. |
| `wadlist` | | List the mounted WADs in search order. |

### Camera and movement buttons (`oldsrc/Camera.cpp`, `oldsrc/Player.cpp`)

| Command | Description |
| --- | --- |
| `+forward` / `-forward` | Move forward. |
| `+back` / `-back` | Move back. |
| `+moveleft` / `-moveleft` | Move left. |
| `+moveright` / `-moveright` | Move right. |
| `+moveup` / `-moveup` | Move up (speed `cl_upspeed`; flies up in noclip). |
| `+movedown` / `-movedown` | Move down (flies down in noclip). |
| `+jump` / `-jump` | Jump (fly up in noclip). |
| `+duck` / `-duck` | Crouch (fly down in noclip). |
| `+speed` / `-speed` | Walk slowly (speed scaled by `cl_movespeedkey`). |

| Command | Arguments | Description |
| --- | --- | --- |
| `setpos` | `<x> <y> <z>` | Move the camera (eye position). A walking player follows it. |
| `setang` | `<pitch> <yaw> [roll]` | Turn the camera. Pitch is clamped to -89..89, yaw is wrapped to -180..180, roll defaults to 0. |
| `getpos` | | Print the eye position and angles as a `setpos x y z;setang pitch yaw roll` line. |
| `noclip` | | Toggle flying through walls (the free camera) and walking. |

See [movement.md](movement.md) for what the buttons do.

### Maps (`oldsrc/Map.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `map` | `<name>` | Load `maps/<name>.bsp`. Without a name, print the current map and the usage. |
| `disconnect` | | Unload the current map. |
| `maps` | `[filter]` | List the maps in the `maps` folders. The filter is a case-insensitive substring. |
| `lightstyle` | `<0-63> [pattern]` | Show or set a light style's pattern (letters `a` to `z`, `a` = dark, `m` = normal, `z` = bright). |

See [rendering.md](rendering.md).

### Level changes (`oldsrc/ChangeLevel.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `changelevel` | `<map> [landmark]` | Go to `maps/<map>.bsp` at the end of the frame, keeping the player's offset from the `info_landmark` named `landmark` in both maps, its view, velocity and crouch. Without a landmark (or one missing from either map) the player starts at `info_player_start`. Needs a loaded map. |

See [entities.md](entities.md#level-changes).

### Combat (`oldsrc/Combat.cpp`, `oldsrc/GameInput.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `+attack` / `-attack`, `+attack2` / `-attack2`, `+reload` / `-reload` | | Weapon buttons (default binds `mouse1`, `mouse2`, `r`). |
| `+use` / `-use` | | The use button: the game picks the person in front of the player (default bind `e`). |
| `slot1` ... `slot5`, `lastinv` | | Ask the game for a weapon slot, or the previous one (default binds `1` to `5`, `q`). |
| `hurtme` | `[amount]` | Hurt the player (default 10). |
| `sethealth` | `<amount>` | Set the player's health. |
| `debugpanel` | `[0\|1] [entities\|values\|toggles]` | Show or hide the [debug panel](debug-panel.md). |
| `reload_config` | | Game command: reload the four [config files](config.md). |
| `ent_damage` | `<entity index> <amount> [hit group]` | Hurt an entity. |

See [combat.md](combat.md#console-commands). The demo game adds the cheat cvar `give`
([weapons.md](weapons.md#in-the-game)).

### Studio models (`oldsrc/StudioModel.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `mdl_spawn` | `<models/name.mdl> [sequence]` | Put a studio model 64 units in front of the camera, facing it. |
| `mdl_list` | | List the model instances (owner, sequence, frame, skin, body, origin). |
| `mdl_clear` | | Remove every model spawned with `mdl_spawn`. |

### Entities and FGD (`oldsrc/EntityWorld.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `ent_list` | `[classname filter]` | List the entities (index, class, targetname, model, origin). The filter is a case-insensitive substring. |
| `ent_info` | `<index> \| <classname>` | Show an entity's fields and keys, or a class's FGD definition. |
| `ent_fire` | `<targetname> [on\|off\|toggle\|set]` | Use every entity with that targetname (default `toggle`). The player is activator and caller. |
| `ent_create` | `<classname> [key value ...]` | Spawn an entity 64 units in front of the camera, facing it, unless `origin` is given. Needs a loaded map. |
| `ent_remove` | `<index>` | Remove an entity at the end of the tick. Not 0 (the world) or 1 (the player). |
| `fgd_load` | `<file.fgd>` | Load entity definitions from a Valve `.fgd` file. Entities spawned from then on use it. |
| `fgd_classes` | `[filter]` | List the classes of the loaded FGD files. The filter is a case-insensitive substring. |

See [entities.md](entities.md).

### Sound (`oldsrc/Sound.cpp`)

| Command | Arguments | Description |
| --- | --- | --- |
| `play` | `<sound> [sound ...]` | Play sounds at full volume, at the listener (names relative to `sound/`). |
| `playvol` | `<sound> <volume> [<sound> <volume> ...]` | Play sounds at a volume (0 to 1). |
| `stopsound` | | Stop every playing sound. |
| `soundlist` | | List the loaded sounds (rate, bits, channels, length, loop). |
| `soundinfo` | | Print the sound output, the listener and every playing channel. |
| `snd_listener` | `<x> <y> <z> [yaw]` | Move the listener until the camera sets it (yaw in degrees, 0 = facing +x). |

See [sound.md](sound.md).

## Cvar reference

All 48 cvars: 40 registered by the engine with `Cvar_Register` and 8 by the demo game with
`RegisterCvar_a`. "Saved" means `CVAR_ARCHIVE`. Descriptions are the registered text, which
`cvarlist` and `name` print; notes in *italics* come from the code that reads the cvar.

### Console (`oldsrc/Console.cpp`)

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `sv_cheats` | `0` | no | Allow changing cheat-protected cvars. |
| `con_maxlines` | `2048` | yes | Lines kept in the console output, older ones are dropped (min 16). |

### Engine and video (`oldsrc/main.cpp`)

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `fps_max` | `0` | yes | Frame rate cap (10 or more), 0 = no cap (waits for vsync). *Values between 0 and 10 are raised to 10.* |
| `sensitivity` | `3` | yes | Mouse look sensitivity. *0.022 degrees per mouse count at 1.* |
| `r_drawfps` | `0` | yes | Draw the frame rate in the top-right corner. *Averaged over half a second.* |
| `vid_fullscreen` | `0` | no | 1 = borderless window covering the monitor, 0 = window (Alt+Enter toggles). *Set at start from `-fullscreen` / `-windowed`.* |

### Camera and player movement (`oldsrc/Camera.cpp`, `oldsrc/Player.cpp`)

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `noclip_speed` | `400` | yes | Free camera speed in units per second. *Negative values count as 0.* |
| `sv_gravity` | `800` | no | Gravity, units per second squared. |
| `sv_stopspeed` | `100` | no | Below this speed, ground friction stops the player as if moving this fast. |
| `sv_maxspeed` | `320` | no | Fastest the player can walk or run, units per second. |
| `sv_accelerate` | `10` | no | Acceleration on the ground. |
| `sv_airaccelerate` | `10` | no | Acceleration in the air (each command adds at most 30 units/s along the wish direction). |
| `sv_friction` | `4` | no | Ground friction. |
| `edgefriction` | `2` | no | Friction multiplier near a drop. |
| `sv_stepsize` | `18` | no | Highest step walked up without jumping. |
| `sv_maxvelocity` | `2000` | no | Speed limit on each axis. |
| `cl_forwardspeed` | `400` | yes | Speed +forward asks for (sv_maxspeed caps it). |
| `cl_backspeed` | `400` | yes | Speed +back asks for. |
| `cl_sidespeed` | `400` | yes | Speed +moveleft and +moveright ask for. |
| `cl_upspeed` | `320` | yes | Speed +moveup and +movedown ask for. |
| `cl_movespeedkey` | `0.3` | yes | Speed scale while +speed is held (walking). |

The `sv_` cvars are not saved because they are server settings in GoldSrc. See
[movement.md](movement.md).

### Rendering (`oldsrc/MapRender.cpp`)

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `fov` | `90` | yes | Horizontal field of view in degrees on a 4:3 screen (wider screens see more to the sides). *Clamped to 10..170.* |
| `r_novis` | `0` | no | 1 = ignore the map's visibility data and draw every leaf in the view. |
| `r_speeds` | `0` | no | 1 = show and log the faces, leaves and draw calls of each frame. |
| `r_lightmap` | `0` | no | 1 = draw the lighting alone, with white instead of the textures. |
| `gamma` | `2.5` | yes | Screen gamma (1.8 to 3): higher is brighter. *Clamped to 1.8..3.* |
| `brightness` | `0` | yes | Lifts the dark parts of the lighting (0 to 2, 0 = as the map was lit). *Clamped to 0..2.* |
| `texgamma` | `2.0` | no | Gamma the textures were authored for (1 to 3): lower is brighter. *Clamped to 1..3.* |
| `lightgamma` | `2.5` | no | Gamma of the lightmaps (1 to 3): higher is darker. *Clamped to 1..3.* |

See [rendering.md](rendering.md).

### Entities (`oldsrc/EntityWorld.cpp`)

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `developer` | `0` | no | 1 = log more about what entities do (FGD defaults, killtargets). |
| `sv_skycolor_r`, `sv_skycolor_g`, `sv_skycolor_b` | `0` | no | Sky light colour (0..255), set by the map's light_environment. |
| `sv_skyvec_x`, `sv_skyvec_y`, `sv_skyvec_z` | `0` | no | Direction the sky light shines in, set by the map's light_environment. |

See [entities.md](entities.md).

### Sound (`oldsrc/Sound.cpp`)

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `volume` | `0.7` | yes | Sound volume, 0 to 1. *Clamped to 0..1.* |
| `snd_show` | `0` | no | 1 = list the playing sounds on screen, 2 = also log every start, loop, steal and stop. |
| `snd_maxchannels` | `32` | yes | Sounds that can play at once (1 to 64); past that the quietest one is stopped. *Clamped to 1..64.* |
| `nosound` | `0` | no | 1 = sounds still play but go to a null output (nothing is heard), 0 = to the audio device. *Set at start from `-nosound`.* |

See [sound.md](sound.md).

### Monster AI (`Game/Ai.cpp`)

Registered by `Game.dll`, with the monster AI.

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `ai_think` | `1` | no | 0 stops every monster from thinking and moving. |
| `ai_debug_senses` | `0` | no | Draw view cones, sight lines, remembered places and heard noises. |
| `ai_debug_paths` | `0` | no | Draw monster paths; 2 also draws the walking graph around the player. |
| `ai_debug_log` | `0` | no | Log mood and intent changes, paths, stuck monsters and deaths. |
| `ai_nav_cell` | `16` | no | Distance between walking graph columns, used the next time the graph is built. |
| `ai_nav_rebuild` | `0` | no | Set to 1 to scan the map for the graph again. |
| `god` | `0` | no | Cheat. The player takes no damage. |
| `notarget` | `0` | no | Cheat. Monsters ignore the player. |
| `r_drawhitboxes` | `0` | no | Engine cvar of the debug panel: draw hit boxes. |

See [monsters.md](monsters.md).

### Demo game (`Game/triangle.cpp`)

Registered by `Game.dll` in `InitTriangle`, so they exist only while the game is loaded and
keep their values across a hot reload.

| Cvar | Default | Saved | Description |
| --- | --- | --- | --- |
| `game_sprite_scale` | `0.5` | yes | Sprite height as a fraction of the screen height. |
| `game_sprite` | `fire.spr` | no | Sprite file drawn in the middle of the screen. |
| `game_background` | `0` | no | 1 = draw a checkerboard behind the sprite, to see how it blends. |
| `game_wadtexture` | (empty) | no | `"<wad file> <texture>"` (or just `"<texture>"` from the mounted WADs) drawn at full, 1/2, 1/4 and 1/8 size (mip 0 to 3). |
| `game_model` | (empty) | no | Studio model the game places at game_model_origin and turns, e.g. `models/oldsrc_test.mdl` (empty = none). |
| `game_model_origin` | `0 0 0` | no | Where game_model stands: `"x y z"`. |
| `game_model_sequence` | `0` | no | Sequence game_model plays. |
| `game_sound` | (empty) | no | `"<sound> [x y z]"`: loop that sound at that position (default 0 0 0), empty = none. |

See [game-api.md](game-api.md).

## Adding commands and cvars

Engine code registers commands in a `<System>_RegisterCommands(Console&)` function, called
from `Entry` in `oldsrc/main.cpp`:

```cpp
void Foo_RegisterCommands(Console& console)
{
	// Cache the pointer: Cvar* stays valid for the whole run
	g_fooScale = Cvar_Register("foo_scale", "1", CVAR_ARCHIVE, "Scale of foo (0 to 4)",
		[](Cvar& cvar) { Foo_Rebuild(cvar.floatValue); });

	console.RegisterCommand("foo_info", [](const std::vector<std::string>& args)
		{
			Log_Printf(LogLevel::Info, "foo_scale is %g", g_fooScale->floatValue);
		}, "Print foo's state: foo_info");
}
```

- Register archived cvars before `RunStartupConfigs`, or `config.cfg` cannot set them
  (unknown names are reported as unknown commands).
- Read cached `Cvar*` fields (`floatValue`, `intValue`) in per-frame code instead of calling
  `Cvar_Find` by name.
- Put the usage in the description, as the existing commands do, so `cmdlist` shows it.

The game registers cvars with `api->RegisterCvar_a(name, default, flags, description,
callback, userData)` from `Game_Init` (see [game-api.md](game-api.md)).
