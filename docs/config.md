# Config files

The game layer reads its numbers from four text files in `config/`, in the game folder
(`valve/config/` next to `Launcher.exe`). Every number has a built-in default in the code, so a missing or
broken file never stops the game: the file only overrides what it names.

| File | Content |
| --- | --- |
| `config/weapons.cfg` | One block per weapon: `[weapon_crowbar]`, `[weapon_9mmhandgun]`. Times, damage, range, spread, ammo, `hit_group_*` multipliers. |
| `config/monsters.cfg` | One block per monster class: `[monster_aitest]`, `[monster_headcrab]`, `[monster_zombie]`, `[monster_barney]`, `[monster_barney_pistol]` (the guard's pistol), `[monster_scientist]`. Health, speeds, `sense.*`, `brain.*`, `attack.*`. |
| `config/relationships.cfg` | One block per class that has an opinion: `[zombie]`, then lines `<other class> ally\|neutral\|enemy [hostile]`. `*` means every other class. |
| `config/game.cfg` | `[player]` (max health, restart on death, restart delay), `[healthkit]` (amount), `[noise]` (how far footsteps, shots, combat and explosions are heard, footstep speeds). |

The `config/` folder of the repository is the shipped set: copy it into the game folder (for example
`copy config\*.cfg oldsrc\x64\Release\valve\config\`). The shipped files hold every default, so they double as the reference of what can be set. They are written by
`ConfigTest --write-defaults <folder>` from the compiled-in tables, and the test checks they still match.

## Format

Plain text, one `key value` per line, in `[block]` sections. `//` starts a comment (outside quotes). A value may be
in double quotes. Keys are not case sensitive. Blank lines are ignored. A UTF-8 byte order mark is skipped and
CRLF, LF and CR line ends all work. A key left out keeps its built-in value.

## Bad lines

A bad line is skipped, the rest of the file still applies, and the log names the file, line, block and key:
`config: config/weapons.cfg:7: [weapon_crowbar] damge: unknown key`. A line is bad when it is longer than 256 characters,
contains a control character, has a malformed `[block]` header, has a key over 48 or a value over 200 characters, has a
key without a value, names an unknown block or key, or has a value that is not a number, not in the key's range, not
a yes/no, too long for its text field, or not one of the key's words (`attack.kind` is `none`, `melee`, `hitscan` or
`leap`). Numbers must be finite. At most 24 problems per file are logged, followed by one line with the number of
further problems. The summary line of each file says `N entries, M rejected`. A file over 64 KB is cut and said so.

## Reloading

- `reload_config` (a game command) reloads all four files.
- The game checks the files' times every half second of game time and reloads when one changes (the file system API
  `GetFileTime_a`), so saving a file in an editor is enough.
- A reload first puts every value back to the built-in default and then applies the files, so removing a line
  from a file restores the default and an edit made with a debug panel slider is replaced by the file's value.
- Monsters that are already spawned pick up the new numbers: monster classes are edited in place. The turn speed is refreshed
  for each monster.
- The weapon in hand keeps its state (clip, phase); only the numbers change.

## Code

| File | Role |
| --- | --- |
| `Game/Config.cpp` / `.h` | The engine-free line parser (`Config_Parse`) and the typed field tables (`FieldSet`) with ranges. |
| `Game/GameConfig.cpp` / `.h` | Binds each block and key of the four files to the live objects, applies a file, and writes the default files (`GameConfig_Dump`). |
| `Game/ConfigFiles.cpp` / `.h` | Reads the files through the engine API, the `reload_config` command, the timestamp check, and registration of every number as a debug panel slider. |

Test: `ConfigTest` in [testing.md](testing.md#configtest). The sliders are in [debug-panel.md](debug-panel.md).
