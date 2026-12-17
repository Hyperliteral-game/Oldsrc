# File system and asset loading

The engine reads every asset through a small virtual file system in
`oldsrc/FileSystem.h` / `oldsrc/FileSystem.cpp`. WAD textures go through a second layer, the
WAD manager in `oldsrc/WadManager.h` / `oldsrc/WadManager.cpp`, which uses the WAD3 parser in
`oldsrc/WadGS.h` / `oldsrc/WadGS.cpp`.

See also: [index.md](index.md), [architecture.md](architecture.md), [formats.md](formats.md),
[console.md](console.md), [rendering.md](rendering.md), [sound.md](sound.md),
[game-api.md](game-api.md).

## Search paths

A relative path such as `sprites/fire.spr` or `config.cfg` is looked up in a list of folders.
The first folder that has the file wins.

| Order | Folder | When |
| --- | --- | --- |
| 1 | `<exe folder>/<mod>` | Only when started with `-game <mod>` and `<mod>` is not `valve` |
| 2 | `<exe folder>/valve` | Always. The base game folder, same name as in a Half-Life install |
| 3 | `<exe folder>` | Always. Files dropped next to `Launcher.exe` keep working |

`<exe folder>` is the folder of the running executable (`GetModuleFileNameW`). If that call
fails, the current directory is used.

A mod only ships the files it changes and inherits the rest from `valve/`.

The search paths are built once by `FS_Init`, before anything loads a file (`oldsrc/main.cpp`
calls it right after the EngineAPI is set up, before the window, the console and the configs).
They do not change while the engine runs.

## The game folder and `-game`

```
Launcher.exe -game mymod
```

- `FS_Init` reads `-game <dir>` from the command line. The name is compared to `valve`
  without regard to case.
- The value must be a plain folder name. Empty names, `.`, `..` and names that contain any of
  `/ \ : * ? " < > |` are refused with a warning, and `valve` is used instead. So `-game`
  cannot point outside the executable's folder.
- If the mod folder does not exist, the engine logs a warning and still starts. Files then
  come from `valve/` and the executable's folder.
- `FS_GetGameDir()` returns the game folder name: `valve`, or the `-game` value.

### Write folder

Files the engine writes go to `<exe folder>/<game folder>`: `valve/`, or the mod folder
with `-game`. That folder is also search path 1 (or 2), so a written file is found first on
the next start.

| Written file | Path in the write folder | Code |
| --- | --- | --- |
| `config.cfg` (on quit, or with `host_writeconfig`) | `config.cfg` | `Console::WriteConfig` in `oldsrc/Console.cpp` |
| Screenshots | `screenshots/<name>.bmp`, or `screenshots/shotNNNN.bmp` without a name | `oldsrc/Screenshot.cpp` |

The log file `oldsrc.log` is the exception: `oldsrc/Log.cpp` opens it with plain `fopen_s` in
the current working directory, not through the file system, and truncates it on each start.

### The `path` command

`path` prints the search paths in order, marks folders that do not exist with `(missing)`,
and prints the write folder. It is registered by `FS_RegisterCommands`.

## Path rules

- **Relative paths** are searched through the search paths. Both `/` and `\` work as
  separators (they go through `std::filesystem::path` on Windows).
- **Absolute paths** skip the search. A path counts as absolute if it has a root name or a
  root directory: `C:\x`, `\\server\x` and `\x` are all absolute. `FS_FindFile` returns an
  absolute path as is if the file exists. This is meant for tools and quick tests.
- **Case.** The file system does no case folding of its own. Lookups rely on the Windows file
  system being case-insensitive. Some loaders lower-case names before the lookup (sounds,
  studio models); see the table below.
- **Text encoding.** Narrow strings are converted with the ANSI code page. A string that cannot
  be converted is treated as "not found". `FS_DisplayPath` converts back for log messages;
  characters the code page lacks become `?`.
- **Writes stay in the write folder.** `FS_GetWritePath` refuses absolute paths and any path
  with a `..` part, logs a warning and returns an empty path. Missing parent folders are
  created.
- **Reads are not restricted** in the same way: a relative read path that contains `..` is
  joined to each search path and opened if it exists.
- **Listings** (`FS_ListFiles`) refuse absolute folders.

## FS API

Declared in `oldsrc/FileSystem.h`. These are engine functions; the game DLL does not call them
directly but goes through the loaders in the EngineAPI (see [game-api.md](game-api.md)).

| Function | What it does |
| --- | --- |
| `bool FS_Init(const char* commandLine)` | Reads `-game <dir>`, builds the search paths and the write folder. Call before anything loads a file. Always returns `true`. |
| `void FS_Shutdown()` | Clears the search paths. |
| `void FS_RegisterCommands(Console& console)` | Adds the `path` command. |
| `std::filesystem::path FS_FindFile(const char* path)` | Full path of the first match in the search paths, empty if not found. An absolute path is returned as is if the file exists. Only regular files match, not folders. |
| `bool FS_Exists(const char* path)` | `!FS_FindFile(path).empty()`. |
| `bool FS_ReadFile(const char* path, std::vector<uint8_t>& outData)` | Reads the whole file into `outData` (cleared first). `false` if missing or unreadable. |
| `std::vector<std::string> FS_ListFiles(const char* directory, const char* extension)` | File names in `directory` of every search path whose extension matches (any case), each name once and sorted. Folders are left out. Duplicates are found by lower-case name, so the same file in a mod and in `valve/` is listed once. |
| `bool FS_FileTime(const char* path, uint64_t& outTime)` | Last write time of the found file in 100 ns ticks. Only meaningful compared with other `FS_FileTime` values. |
| `FILE* FS_Open(const char* path, const char* mode)` | `fopen` through the file system. A mode that contains `w`, `a` or `+` opens the file in the write folder (through `FS_GetWritePath`), so `"r+"` also goes there. Other modes (`"r"`, `"rb"`) search the search paths. `nullptr` on failure. Close with `fclose`. |
| `std::filesystem::path FS_GetWritePath(const char* path)` | Full path for writing `path` inside the write folder, creating missing folders. Empty for absolute paths, paths with `..`, or when the folders cannot be created. |
| `std::string FS_DisplayPath(const std::filesystem::path& path)` | Path as ANSI text for messages. |
| `const std::string& FS_GetGameDir()` | Game folder name: `valve` or the `-game` value. |

Example, reading a file the way the loaders do:

```cpp
std::vector<uint8_t> data;
if (!FS_ReadFile("gfx/env/desertrt.tga", data))
{
    Log_Printf(LogLevel::Warning, "not found");
}
```

## What loads from where

Every loader below calls `FS_ReadFile` (or `FS_Exists` / `FS_ListFiles`), so every path in this
table goes through the search paths.

| Asset | Path that is looked up | Notes | Code |
| --- | --- | --- | --- |
| Startup configs | `config.cfg`, then `autoexec.cfg` | Each runs only if it exists. `autoexec.cfg` runs second so it can override `config.cfg`. They run after `Game.dll` is loaded; `+command` arguments from the command line are queued after them, so they win. | `Console::RunStartupConfigs` |
| `exec <file>` | `<file>` as typed | No extension is added. Nesting is limited to 32 levels (`kMaxExecDepth`). A UTF-8 BOM is skipped. | `Console::ExecFile` |
| Maps | `maps/<name>.bsp` | `map foo`, `map foo.bsp` and `map maps/foo.bsp` all load `maps/foo.bsp`: the folder and the `.bsp` extension are stripped first. | `Map_Load` in `oldsrc/Map.cpp` |
| Map list | every `.bsp` in `maps/` | `maps [filter]`, through `FS_ListFiles("maps", ".bsp")`. | `oldsrc/Map.cpp` |
| Map textures | embedded in the BSP, else the mounted WADs | See [WAD manager](#wad-manager). | `LoadTextures` in `oldsrc/MapRender.cpp` |
| Sky | `gfx/env/<skyname><side>.tga`, sides `rt bk lf ft up dn` | `skyname` comes from worldspawn, default `desert`. Missing or unreadable sides are drawn as a flat colour, with one warning. | `LoadSky` in `oldsrc/MapRender.cpp` |
| Sounds | `sound/<name>` | The name is lower-cased, `\` becomes `/`, a leading `sound/` is removed, and `.wav` is added when the name has no extension. So `weapons\Pistol` loads `sound/weapons/pistol.wav`. | `NormaliseName` / `FindOrLoadSample` in `oldsrc/Sound.cpp` |
| Studio models | `<path>`, then `models/<path>` | The path is lower-cased with `\` turned into `/`, and must end in `.mdl`. `models/` is only tried when the path has no folder. | `LoadModel` in `oldsrc/StudioModel.cpp` |
| Model textures | `<base>t.mdl` next to the model | Only when the main file holds no textures. | `oldsrc/StudioModel.cpp` |
| Model sequence groups | `<base>NN.mdl` (`01`, `02`, ...), then the file name stored in the group | Stored names are written by compilers relative to the game folder (for example `models/x01.mdl`). | `oldsrc/StudioModel.cpp` |
| Sprites (2D, game API) | the path given to `LoadSprite_a` | | `Render2D_LoadSprite` in `oldsrc/Render2D.cpp` |
| Sprites (world, entities) | the entity's sprite path | Cached by path, compared without regard to case. | `FindWorldSprite` in `oldsrc/MapRender.cpp` |
| FGD files | every `.fgd` at the top of each search path | Read at start-up through `FS_ListFiles(".", ".fgd")`. `fgd_load <file>` reads more. `@include "x.fgd"` is looked for next to the including file first, then through the search paths. | `oldsrc/EntityWorld.cpp` |
| WAD files | the name given to `wad_add`, or the file name from the map's `wad` key | | `oldsrc/WadManager.cpp`, `oldsrc/Map.cpp` |

`Game.dll` is not loaded through the file system. It is loaded from the executable's own
folder (`GameModule.cpp` copies it to `Game_loaded_<n>.dll` there before loading it).

## WAD manager

`oldsrc/WadManager.h` keeps two things:

- **A cache** of every WAD that was opened, keyed by its lower-case canonical full path. So
  `test.wad` and `TEST.WAD` share one entry, and each file's directory is read only once.
  Only the header and the lump directory are kept in memory: a hash map from lower-case lump
  name to lump. Lump data stays on disk and is read on demand.
- **A search list** of mounted WADs, in mount order. Texture lookups walk this list.

Lump reads re-open the file instead of keeping a handle open, so no WAD stays locked while a
WAD tool edits it. Before each lookup the file's size and last write time are checked (a stat
only). If either changed, the directory is read again and a message is logged. A failed
re-read leaves the size at 0, so the next lookup tries again.

### Functions

| Function | What it does |
| --- | --- |
| `bool Wad_Mount(const char* path)` | Opens `path` through the file system if it is not cached yet, and appends it to the search list. `true` if it is mounted, including when it already was. A missing or invalid file logs a warning and returns `false`. |
| `bool Wad_Unmount(const char* path)` | Takes one WAD out of the search list. It stays cached. `false` if it was not mounted. |
| `bool Wad_IsMounted(const char* path)` | `true` if `path` names a WAD in the search list. Only looks in the cache, so it never opens a file or warns. |
| `void Wad_UnmountAll()` | Empties the search list. Cached WADs stay. |
| `bool Wad_FindTexture(const char* textureName, IndexedTexture8& outTexture)` | Searches the mounted WADs in mount order. The first one with the texture wins. |
| `bool LoadWad3TextureByName(const char* wadPath, const char* textureName, IndexedTexture8& outTexture)` | One texture from one WAD file. The WAD is opened and cached but not mounted. |
| `void Wad_RegisterCommands(Console& console)` | Adds `wad_add` and `wadlist`. |
| `void Wad_Shutdown()` | Clears the search list and the cache. |

### Console commands

| Command | What it does |
| --- | --- |
| `wad_add <file.wad> [more files]` | Mounts each file (appended to the search list). The names go through the search paths, so `wad_add test.wad` finds `valve/test.wad`. |
| `wadlist` | Lists the mounted WADs in search order with their texture and lump counts and full paths, then the number mounted and the number open (cached). |

### Lump names

Lump names are matched by `Wad3_LumpKey`: lower case, at most 16 characters. So `BRICK` and
`brick` are the same texture, and a name longer than 16 characters is cut to 16.

When a WAD has several lumps with the same key, the first one wins, except that a texture lump
replaces an earlier non-texture lump. A texture lump is a lump of type `0x43`
(`WAD3_TYPE_MIPTEX`), uncompressed, that lies inside the file. A texture whose requested name
or the name stored in its miptex header starts with `{` is marked as transparent (palette
index 255).

### The `wad` key in worldspawn

When a map loads, `MountMapWads` in `oldsrc/Map.cpp` reads the `wad` key of the first entity
in the BSP (worldspawn). Compilers write it as the mapper's full paths, separated by `;`:

```
"wad" "\half-life\valve\halflife.wad;\half-life\valve\decals.wad"
```

For each entry:

1. Everything up to the last `/` or `\` is dropped. Only the file name is kept, as GoldSrc
   does, so the map works wherever the game is installed.
2. Trailing white space is trimmed. Empty entries are skipped.
3. A WAD that is already mounted (for example by `wad_add`) is skipped.
4. Otherwise it is mounted with `Wad_Mount`, which looks the file name up through the search
   paths. Copy the WADs into `valve/` (or the mod folder). A missing WAD is only a warning.

The map remembers which WADs it mounted. `disconnect`, loading another map, or a map that
fails after its WADs were mounted (renderer data could not be built) unmounts only those. A map
file that is missing or not a valid BSP changes nothing: the current map and its WADs stay.
WADs added with `wad_add` before the map loaded stay mounted, also when the map's `wad` key
names them too. A `wad_add` of a WAD the map already mounted does not change that: the WAD is
still unmounted with the map.

### Texture lookup order for a map

For each texture the BSP lists (`LoadTextures` in `oldsrc/MapRender.cpp`):

1. Names starting with `sky` (any case) are sky faces. No pixels are loaded for them.
2. If the BSP embeds the texture's pixels, those are used.
3. Otherwise `Wad_FindTexture` searches the mounted WADs in mount order. WADs mounted with
   `wad_add` before the map loaded come first, then the map's WADs in the order of its `wad`
   key.
4. A texture that is still not found is drawn with a magenta and black checker, with one
   warning per texture and a total count at the end.

### WAD textures from the game DLL

The game API function `LoadWad3TextureByName_a(wadPath, textureName)` maps to
`Render2D_LoadWad3TextureByName`:

- `wadPath` set: reads the texture from that one WAD (`LoadWad3TextureByName`). The path is
  relative to the game folders.
- `wadPath` null or `""`: searches the mounted WADs (`Wad_FindTexture`).

The demo game uses it for the `game_wadtexture` cvar (default empty): `"<wad file> <texture>"`
reads from one file, a single word searches the mounted WADs.

```
Launcher.exe +wad_add test.wad +game_wadtexture "{fence"
```

## WAD3 parser

`oldsrc/WadGS.h` works on bytes only, through a read callback (`Wad3ReadFunc`), so the same
code runs on a file on disk (the WAD manager) and on a buffer in memory
(`Wad3_LoadTextureFromMemory`, used by `Tests/ParserFuzz`). Every offset and size read from the
data is bounds checked; corrupt input returns `false`. The format itself is described in
[formats.md](formats.md), and the tests in [testing.md](testing.md).
