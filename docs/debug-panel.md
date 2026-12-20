# Debug panel

A Dear ImGui window in the engine (`oldsrc/DebugPanel.cpp`) for looking at entities and changing game numbers while
the game runs.

- `debugpanel [0|1] [entities|values|toggles]` shows or hides it (no argument toggles). The optional word selects the tab,
  so a script can pick one.
- It takes mouse input only while the console is open, because the cursor is free then. Without the console it is a
  picture.
- It is drawn after the HUD text and costs nothing while hidden.

## Tabs

**Entities.** A table of entities: class, health, mood, intent, enemy and origin. A filter shows only entities that
take damage (the default), and a text field filters by class. Selecting a monster shows what it senses: its view range, whom it
sees, remembered places and heard noises (the data of `ai_debug_senses`, through the `DebugPanelOps` callbacks the
game registers with `SetDebugPanelOps_a`).

**Values.** Sliders for every float and double the config files define (see [config.md](config.md)), grouped by block. A slider writes
straight into the live value. A `reload_config`, or a change of a file, puts the file's values back.

**Toggles.** `god` (the player takes no damage), `notarget` (monsters ignore the player: it is not a
candidate for sight and the player's noises are dropped), `r_drawhitboxes`, `ai_debug_paths` (2), `ai_debug_senses`, `ai_debug_log` and `ai_think`.

## Commands and cvars

| Name | Description |
| --- | --- |
| `debugpanel` | See above. Engine. |
| `r_drawhitboxes` | Draws the hit boxes of entities with models as debug lines, coloured by hit group, at most 160 boxes. Engine. |
| `god` | Cheat cvar of the game. Sets the player's `godmode` key; `Damage_Apply` then returns 0 for the player. |
| `notarget` | Cheat cvar of the game. |
| `reload_config` | See [config.md](config.md). |

God mode and notarget are `CVAR_CHEAT`: they need `sv_cheats 1`.

## How the game feeds it

The game never links to ImGui. Through the API (version 15) it registers numbers with `RegisterTunable_a(group, name, type, pointer, min, max)`
and its monster list with `SetDebugPanelOps_a`. When the game unloads (hot reload) the engine drops both, and
the game's commands, so a rebuilt `Game.dll` registers them again. See [game-api.md](game-api.md).
