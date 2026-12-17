# File formats

oldsrc reads the GoldSrc file formats listed below. Each parser works on bytes in memory and
has no renderer or file system code in it, so the tests can feed it any buffer. Every offset,
count and size read from a file is checked against the buffer before it is used. A corrupt or
truncated file makes the parser return `false` (or `std::nullopt`). It never reads outside the
buffer. The FGD parser is the exception: it collects the errors and skips only the broken
entries (see [FGD](#fgd-entity-definitions)).

Files are found through the virtual file system (see [filesystem.md](filesystem.md)). How the
loaded data is drawn is in [rendering.md](rendering.md), how sounds are played is in
[sound.md](sound.md), and how entities use FGD data is in [entities.md](entities.md).

| Format | Parser | Main entry point | Used by | Test |
| --- | --- | --- | --- | --- |
| WAD3 textures | `oldsrc/WadGS.cpp`, `oldsrc/WadManager.cpp` | `Wad3_ReadDirectory`, `Wad3_ReadTexture`, `Wad_FindTexture` | map textures, `wad_add`, the demo game | `Tests/ParserFuzz` |
| SPR v2 sprites | `oldsrc/SprGS.cpp`, `oldsrc/SprGSBlend.cpp` | `ParseSprGS` | `Render2D.cpp`, `MapRender.cpp`, `EntityWorld.cpp` | `Tests/ParserFuzz` |
| TGA images | `oldsrc/Tga.cpp` | `Tga_Decode` | sky images in `MapRender.cpp` | `Tests/ParserFuzz` |
| WAV sounds | `oldsrc/WavGS.cpp` | `ParseWavGS` | `Sound.cpp` | `Tests/SoundTest` |
| BSP v30 maps | `oldsrc/BspGS.cpp` | `ParseBsp` | `Map.cpp`, `MapRender.cpp`, `Collision.cpp` | `Tests/BspParseTest` |
| MDL v10 studio models | `oldsrc/MdlGS.cpp`, `oldsrc/StudioModel.cpp` | `ParseStudioModelGS` | `StudioModel.cpp` | `Tests/MdlParseTest` |
| FGD entity definitions | `oldsrc/Fgd.cpp` | `FgdDatabase::Parse` | `EntityWorld.cpp`, `Entity.cpp` | `Tests/EntityTest` |

See [testing.md](testing.md) for how to run the tests and generate the synthetic assets.

## Shared texture type

The WAD and SPR parsers fill an `IndexedTexture8` (`oldsrc/IndexedTexture.h`):

| Field | Meaning |
| --- | --- |
| `width`, `height` | size of mip 0 |
| `indices` | `width * height` palette indices of mip 0 |
| `mipIndices` | mips 1 to 3 (WAD textures only; empty for sprites) |
| `palette` | 256 RGB triplets; entries past the file's palette count stay 0 |
| `transparentMask` | index 255 is transparent (`{` textures, AlphaTest sprites) |
| `indexAlpha` | IndexAlpha sprite: colour is `palette[255]`, alpha is the index |

`ExpandIndexedMipToRGBA` in `oldsrc/Texture.cpp` turns this into RGBA8. Texels that end up with
alpha 0 are written as black, so their palette colour does not bleed into neighbours under
linear filtering.

## WAD3

Parser: `oldsrc/WadGS.h`, `oldsrc/WadGS.cpp`. File cache and search list:
`oldsrc/WadManager.h`, `oldsrc/WadManager.cpp`.

### What is supported

- Header `"WAD3"`, lump count, directory offset (12 bytes).
- Directory entries of 32 bytes. The 16-byte name is not always null-terminated in the file,
  so it is copied into a 17-byte buffer and terminated.
- Texture lumps: type `0x43` (`WAD3_TYPE_MIPTEX`) and compression 0. The miptex header, the
  four mip levels and the palette (a 16-bit count, then RGB triplets) are decoded.
- Names are looked up case-insensitively, using at most 16 characters (`Wad3_LumpKey`).
- A texture is transparent (`transparentMask`) when the name stored in the lump or the name
  asked for starts with `{`.

### What is not supported

- Lumps of any other type (for example pictures or fonts) and compressed lumps. They stay in
  the directory but are never returned as textures.
- WAD2 and other magics.

### Validation

| Check | Result on failure |
| --- | --- |
| Magic is `WAD3` and the lump count is not 0 | file refused |
| Directory (`numLumps * 32` bytes at `dirOffset`) fits in the file | file refused |
| Lump lies inside the file and holds at least a miptex header | not a texture |
| Width, height and mip 0 offset are not 0 | texture refused |
| Each mip level (sizes `max(1, w >> m)` by `max(1, h >> m)`) is inside the lump, and mips 1 to 3 have non-zero offsets | texture refused |
| Palette count is 1 to 256 and the triplets fit | texture refused |

There is no upper limit on width and height in the WAD parser. The size is only limited by the
lump's bytes.

When two lumps have the same name, the first one wins, except that a texture replaces an
earlier non-texture lump. This matches a linear search for the first texture of that name.

### WAD manager

- `Wad_Mount` opens a WAD through the search paths and adds it to the search list. Each file
  is opened once and cached by its lower-case full path.
- Only the header and directory are kept in memory. A texture read opens the file again, so no
  WAD stays locked while a WAD tool edits it.
- Before a read, the file's size and write time are compared with the cached ones. If they
  changed, the directory is read again and a line is logged.
- `Wad_FindTexture` searches the mounted WADs in mount order. The first WAD that has the
  texture wins.
- A WAD that cannot be found or parsed logs a warning and is not mounted.

| Command | What it does |
| --- | --- |
| `wad_add <file.wad> [more files]` | adds WAD files to the texture search list |
| `wadlist` | lists the mounted WADs in search order, with texture and lump counts |

The `wad` key of a map's worldspawn is split at `;`. Only the file name of each entry is kept
(the mapper's folders are dropped) and mounted, unless it is already mounted. This is done by
`MountMapWads` in `oldsrc/Map.cpp`. The WADs a map mounted are unmounted again when the map is
unloaded. A missing WAD is a warning, and its textures are drawn as a checker.

## SPR (sprite version 2)

Parser: `oldsrc/SprGS.h`, `oldsrc/SprGS.cpp`. Blend states for 2D drawing:
`oldsrc/SprGSBlend.cpp`.

### What is supported

- Header `"IDSP"`, version 2 (the GoldSrc version), followed by a 16-bit palette count and
  the palette.
- Single frames (frame type 0) and frame groups (frame type 1).
- In a frame group, the file stores the time at which each frame ends, counted from the start
  of the group. The parser converts these to the time each frame is shown. A time that does
  not move forward (or is not finite) is invalid, and that frame gets the default of 0.1 s.
- Frame groups are flattened: their frames are appended to the sprite's frame list.

The header fields kept in `SpriteGS`:

| Field | Use |
| --- | --- |
| `type` | orientation in the 3D world |
| `texFormat` | how the sprite is blended |
| `maxWidth`, `maxHeight` | kept by `Render2D.cpp` |
| `boundingRadius`, `beamLength`, `syncType` | parsed, not used by the engine |

### Sprite types

`SpriteAxes` in `oldsrc/MapRender.cpp` picks the quad's axes for a sprite drawn in the world.
The 2D renderer (`Render2D.cpp`) does not use the type.

| Value | `SprType` | In the world |
| --- | --- | --- |
| 0 | `VpParallelUpright` | stands upright, turns about the vertical towards the view direction |
| 1 | `FacingUpright` | stands upright, turns about the vertical towards the eye |
| 2 | `VpParallel` | parallel to the view plane |
| 3 | `Oriented` | uses the entity's `angles` |
| 4 | `VpParallelOriented` | parallel to the view plane, turned by the entity's roll |

Any other value is drawn like `VpParallel`.

### Texture formats

| Value | `SprTexFormat` | Pixels | Blending |
| --- | --- | --- | --- |
| 0 | `Normal` | palette colour, opaque | none |
| 1 | `Additive` | palette colour | added to the screen (`ONE`, `ONE`); black adds nothing |
| 2 | `IndexAlpha` | colour `palette[255]`, alpha = index | alpha blended |
| 3 | `AlphaTest` | index 255 transparent | cut out, the rest opaque |

Any other value is drawn like `Normal`. For sprite entities in a map, the entity's
`rendermode`, `renderamt` and `rendercolor` also apply (see [rendering.md](rendering.md)).

### Validation

| Check | Result on failure |
| --- | --- |
| Buffer holds the header and the palette count | refused |
| Magic `IDSP`, version 2, frame count not 0 | refused |
| Palette count 1 to 256, and the palette fits | refused |
| Frame type is 0 or 1 | refused |
| Frame width and height 1 to 4096 | refused |
| Frame pixels fit in the remaining bytes (checked before allocating) | refused |
| Group frame count not 0 and not more than the remaining bytes can hold | refused |

Frame and group counts come from the file. The parser never reserves more entries than the
remaining bytes can hold, so a corrupt count cannot cause a huge allocation.

## TGA

Parser: `oldsrc/Tga.h`, `oldsrc/Tga.cpp`. The engine uses TGA only for the six sky images,
`gfx/env/<skyname><side>.tga` (see [rendering.md](rendering.md)).

### What is supported

- Image type 2 (uncompressed true colour) and type 10 (run-length encoded true colour).
- 24 and 32 bits per pixel.
- Bottom-up and top-down rows, left-to-right and right-to-left columns (descriptor bits
  `0x20` and `0x10`).
- Run-length packets may run across scanlines.
- A colour map in a true colour file is skipped.
- Output is RGBA8, top row first. 24-bit images, and 32-bit images whose descriptor declares no
  alpha bits, get alpha 255.

### What is not supported

- Colour-mapped and greyscale images (types 1, 3, 9, 11).
- 8, 15 and 16 bits per pixel.
- Images larger than `TGA_MAX_SIZE` (4096) on either side.

### Validation

| Check | Result on failure |
| --- | --- |
| At least the 18-byte header | refused |
| Supported type, colour map type 0 or 1, 24 or 32 bits, size 1 to 4096 | refused |
| ID field and colour map fit in the file | refused |
| Enough bytes for the pixels (uncompressed), or for the smallest possible packets (RLE), checked before allocating | refused |
| A packet that runs past the image or past the data | refused |

For the sky, an image that cannot be read is replaced by a flat colour, with one warning that
lists the missing sides. All six images are resized (nearest texel) to a square whose side is
the larger side of the first image found.
Only RGB is used for the sky. Alpha is ignored.

## WAV

Parser: `oldsrc/WavGS.h`, `oldsrc/WavGS.cpp`. Sounds are loaded from `sound/<name>` by
`oldsrc/Sound.cpp` (see [sound.md](sound.md)).

### What is supported

- RIFF `WAVE` files with a `fmt ` chunk and a `data` chunk, in any order.
- Uncompressed PCM (format tag 1), 8-bit unsigned or 16-bit signed, mono or stereo.
- Sample rates from 1 to 384000 Hz.
- Chunks are walked with their even-size padding. A chunk that claims more bytes than are left
  is cut to what is there, so a file truncated in its `data` chunk still plays what it has.
- Partial frames at the end of `data` are dropped.

### Looping (cue points)

GoldSrc loops a sound that has a `cue ` chunk. The parser fills `loopStart` and `loopEnd` in
`WavSound`:

- Only the first cue point is used. Its sample offset becomes `loopStart`.
- The part before the cue plays once, as an intro. Then the sound loops from `loopStart` to
  `loopEnd` forever.
- `loopEnd` is the end of the sound, or `loopStart` plus the length of a `ltxt` label with
  purpose `mark` for that cue id in a `LIST` `adtl` chunk, when that length is shorter than the
  rest of the sound.
- A cue at or past the end of the sound is ignored, and the sound plays once.
- Without a cue, `loopStart` is -1.

### What is not supported

- Compressed formats (ADPCM, IEEE float, `WAVE_FORMAT_EXTENSIBLE` and others), 24 and 32-bit
  PCM, and more than two channels.
- `smpl` loop chunks, and cue points after the first.

### Validation

| Check | Result on failure |
| --- | --- |
| `RIFF` and `WAVE` magics, at least 12 bytes | refused |
| `fmt ` chunk of at least 16 bytes | refused |
| Format, channels, bits and sample rate as listed above | refused |
| `blockAlign` equals `channels * bits / 8` | refused |
| `data` chunk with at least one whole frame | refused |

The RIFF size field is not checked. A refused sound logs
`Sound <path> is not an 8 or 16-bit PCM mono/stereo WAV` and is remembered as failed.

## BSP version 30

Parser: `oldsrc/BspGS.h`, `oldsrc/BspGS.cpp`. Loaded by `Map_Load` in `oldsrc/Map.cpp` from
`maps/<name>.bsp`.

### Lumps

The header is the version (30) and 15 lump entries (offset and length). Every lump must lie
inside the file.

| Index | Lump | Record size | Parsed into | Used for |
| --- | --- | --- | --- | --- |
| 0 | entities | text | `entityText`, `entities` | the entity system |
| 1 | planes | 20 | `planes` | rendering, PVS walk, collision |
| 2 | textures | variable | `textures`, `textureOffsets` | map textures |
| 3 | vertices | 12 | `vertices` | face geometry |
| 4 | visibility | bytes | `visibility` | PVS |
| 5 | nodes | 24 | `nodes` | hull 0 tree, leaf lookup |
| 6 | texinfo | 40 | `texInfos` | texture coordinates, `TEX_SPECIAL` flag |
| 7 | faces | 20 | `faces` | rendering, lightmaps |
| 8 | lighting | bytes (RGB) | `lighting` | lightmap atlas, studio model lighting |
| 9 | clipnodes | 8 | `clipNodes` | collision hulls 1 to 3 |
| 10 | leafs | 28 | `leafs` | visibility, contents |
| 11 | marksurfaces | 2 | `markSurfaces` | faces per leaf |
| 12 | edges | 4 | `edges` | face geometry |
| 13 | surfedges | 4 | `surfEdges` | face geometry |
| 14 | models | 64 | `models` | world (model 0) and brush entities (`*N`) |

The leaf's `ambientLevel` bytes are parsed but not used.

### Entity lump

- The text ends at the first NUL byte. Anything after it is padding.
- The tokenizer reads quoted strings (no escape sequences), bare words, `{` and `}`, and `//`
  line comments.
- Keys are kept in file order. Duplicate keys are kept. `BspEntity::Find` returns the first.
- An unterminated quote, a missing `{`, a key without a value, or text that ends inside an
  entity is an error, and the map is refused.

### Textures lump

- An empty lump is accepted (some compilers write one for maps without textures).
- An offset of -1 marks a texture the compiler could not find. Its slot stays empty and is
  drawn as a checker.
- All four mip offsets 0 means the pixels are in a WAD (`embedded = false`). The engine then
  looks the name up in the mounted WADs.
- Otherwise all four mips and the palette are read from the lump (`embedded = true`).
- Width and height must be 1 to 4096 and multiples of 16.
- A texture with some mip offsets 0 and others not is an error.
- The palette count must be 1 to 256 and the palette must fit in the lump.

### Validation

`ParseBsp` refuses the whole file on any of these, with a message in `outError`:

- the file is smaller than the header, or the version is not 30;
- a lump lies outside the file;
- a fixed-size lump is not a whole number of records;
- an error in the entity text or the textures lump, as listed above;
- the file has no models (model 0 is the world).

`Map_Load` logs `map: <path> is not a valid BSP v30 file: <message>` and keeps the current map.

Index errors inside the data (a face pointing at a missing edge, a node pointing at a missing
plane) are not checked by `ParseBsp`. The helper functions check them when they use the data:

| Function | Behaviour on bad data |
| --- | --- |
| `GetBspFaceVertices` | returns `false` for bad edge ranges, edge indices or vertex indices |
| `GetBspFaceLightmapInfo` | returns `false` for bad face vertices or texinfo, when a style's lightmap runs past the lighting lump, or when the extents are not finite or too large |
| `DecompressBspPVS` | returns `false` for a bad `visLeafs` count, offset or truncated row; leaf 0 and leaves without data see everything |
| `FindBspLeaf`, `GetBspHullPointContents` | bounded walks; return `nullopt` on bad indices or a cycle |

In the renderer (`oldsrc/MapRender.cpp`):

- A face with a bad texinfo, bad edges or fewer than 3 vertices is skipped.
- A face whose texinfo has no valid texture uses the checker.
- A face whose lightmap cannot be read is drawn black in a lit map, as in GoldSrc. Faces with
  `TEX_SPECIAL` (flag 1), and every face of a map without lighting, are drawn fullbright.
- When the PVS row cannot be decompressed, every leaf is marked visible.
- The lightmap atlas starts at 256x256 and grows to at most 4096x4096. If the lightmaps do not
  fit, the map is refused (`The map's lightmaps do not fit in a 4096x4096 atlas`).
- A map with no drawable faces is refused.

### What is not supported

- Other BSP versions (Quake's 29, BSP2 and others).
- Variants that keep version 30 but change the lump order are not detected.
- Water, slime and lava contents are read into the leaves and clipnodes, but movement does not
  handle them yet, and there is no ladder movement (see [movement.md](movement.md)).

## MDL version 10 (studio models)

Parser and animation sampler: `oldsrc/MdlGS.h`, `oldsrc/MdlGS.cpp`. Loader, cache and renderer:
`oldsrc/StudioModel.cpp`.

### Files of one model

`LoadModel` in `StudioModel.cpp` loads a model the way GoldSrc does. The path is lower-cased
and `\` becomes `/`. A path that does not end in `.mdl` is refused with a warning. A name
without a folder is also looked for in `models/`. Loaded models are cached by path.

| File | When it is read |
| --- | --- |
| `<name>.mdl` | always; magic `IDST`, version 10 |
| `<name>t.mdl` | when the main file has no textures (`numtextures` is 0) |
| `<name>01.mdl` ... `<name>99.mdl` | one per sequence group past group 0; magic `IDSQ`, version 10 |

For each sequence group `g` from 1 to `numseqgroups - 1` (at most 100 groups), the loader tries
`<name>NN.mdl` first (`NN` is `g` with two digits). If that file is missing, it tries the
file name stored in the group, which compilers write relative to the game folder (for example
`models/x01.mdl`).

### What is parsed

`ParseStudioModelGS` reads:

- bones (name, parent, controllers, default values and scales);
- bone controllers, hitboxes and attachments;
- sequences, with their events and the run-length compressed animation of each blend and bone;
- sequence groups (label and file name);
- textures (8-bit indices and a 256-colour palette) and skin families;
- body parts, their sub-models (vertices, normals, the bone of each) and meshes with their
  triangle strip and fan commands.

The sound and transition tables of the header are not read.

### What the engine uses

- Sequences are played with blend 0. Bone controllers are not applied, and events,
  hitboxes, attachments and motion data are parsed but not used yet.
- `skin` selects a skin family (out of range: family 0). `body` selects a sub-model per body
  part as `(body / base) % models`.
- Texture flags used by the renderer: `FlatShade` (0x01), `Chrome` (0x02), `FullBright`
  (0x04), `NoMips` (0x08), `Additive` (0x20) and `Masked` (0x40, index 255 is cut out). The
  `Alpha` flag (0x10) is not used.
- A model must have 1 to 128 bones (`kMaxBones`, GoldSrc's limit) and at least one sequence,
  or it is refused with a warning.

### Validation

`ParseStudioModelGS` returns `false`, with a reason in `error`, when:

- the header is too small, the magic is not `IDST`, the version is not 10, or the header's
  `length` is smaller than the header or larger than the buffer;
- any table (bones, controllers, hitboxes, sequence groups, sequences, events, attachments,
  textures, skins, body parts, models, vertices, normals, meshes) lies outside the file or has a
  negative count;
- a bone's parent is not lower than its own index, or it references a missing controller;
- a controller references a missing bone, or its slot is not 0 to 4;
- a hitbox or attachment references a missing bone;
- a sequence has no frames or no blends, its motion bone is out of range, or its group is out
  of range;
- a compressed animation run is inconsistent (`total` not 0 and `valid` 0 or larger than
  `total`) or runs out of data;
- a texture has a size of 0 or less, or its pixels or palette lie outside the file;
- a skin references a missing texture;
- a vertex or normal references a missing bone;
- a triangle command has fewer than 3 vertices, or a vertex or normal index out of range;
- textures are loaded and a mesh references a missing skin;
- a sequence group file that was supplied has a bad header (`IDSQ`, version 10, length) or
  bad animation data.

Empty tables are not range checked, because they often carry a zero or stale offset.

How the loader reacts:

| Situation | Result |
| --- | --- |
| Main file is shorter than the studio header | model refused with `Model <path>: file too small for a studio header` |
| Main file fails to parse | model refused with `Model <path> is not a valid studio model: <reason>` |
| `<name>t.mdl` is missing | model loads; textures are drawn as a magenta checker, with a warning |
| `<name>t.mdl` is present but broken | the whole model is refused (the texture file goes through the same parse call) |
| A sequence group file is missing | warning listing the missing files; the other groups still load |
| A sequence group file is broken | warning; the model is kept as parsed without any group files |
| A sequence whose animation is not loaded is asked for | warning once per instance; sequence 0 is shown |
| A texture cannot be created on the GPU | warning; drawn as a checker |

## FGD (entity definitions)

Parser: `oldsrc/Fgd.h`, `oldsrc/Fgd.cpp`. Loading and console commands:
`oldsrc/EntityWorld.cpp`. Applying defaults to entities: `ApplyFgdDefaults` in
`oldsrc/Entity.cpp`. See [entities.md](entities.md) for how the defaults are used.

### What is supported

The Valve FGD format, as written for Hammer, J.A.C.K. and similar editors:

- `@BaseClass`, `@PointClass` and `@SolidClass`. Other entry types ending in `class` (for
  example `@NPCClass`, `@KeyFrameClass`, `@MoveClass`, `@FilterClass`) are read as point
  classes.
- Class helpers: `base(...)`, `size(x y z, x y z)` or `size(x y z)` (a box of that size centred
  on the origin), `color(r g b)` (clamped to 0..255), `studio("path")`, `model("path")`,
  `model({"path": "..."})`, `sprite("path")` and `iconsprite("path")`. `studio()`, `model()`
  or `sprite()` without a path means the `model` key names the model. Every other helper is
  kept as written in `helpers` and has no effect.
- Keys: `name(type) [readonly] [: "Display" [: default [: "Description"]]] [= [ choices ]]`.
  Key names and types are lower-cased. `report` is accepted and ignored. `: :` leaves the
  default out but still allows a description.
- Choices and flags lists. For a `flags` key without a default, the default is the bitwise OR
  of the bits whose third field is non-zero (`FgdFlagsDefault`).
- Strings joined with `+`, `//` comments, and `@include "file"`.
- Source-style `input` and `output` lines inside a class are parsed and dropped.
- Entries that are not classes (`@mapsize(...)`, `@MaterialExclusion [...]`,
  `@AutoVisGroup ...`) are skipped.

### Database rules

- Class names are case-insensitive. A class defined again (in a later file, or in a file loaded
  twice) replaces the earlier one. A key defined twice in one class keeps the later one.
- `FgdDatabase::Resolve` merges a class with its bases: the keys of the bases (recursively, in
  base order), then its own keys, a key defined again replacing the inherited one in place. The
  helpers (size, colour, model, sprite) are merged the same way: the class's own helper wins,
  and among its bases a later base wins over an earlier one.
- Each class is merged once per resolve, so cycles and shared bases are skipped. Inheritance
  deeper than 32 levels (`kMaxBaseDepth`) is cut. Unknown bases are skipped.

### Error handling

- Errors are collected as `file:line: message`. After an error, parsing resumes at the next
  `@`, so one broken entry does not lose the rest of the file. The broken entry is not added.
- An unterminated quoted string ends the token list. The entries before it are kept and the
  rest of the file is skipped, with an error.
- A helper left open stops at the next `@`, so it does not swallow the classes after it.
- `@include` is refused when nested deeper than 8 levels (`kMaxIncludeDepth`), when a file
  includes itself (directly or through others), or when the file is not found. An included file
  is looked for next to the including file first, then through the search paths.
- `LoadFgd` logs at most 20 errors per file (`kMaxReportedFgdErrors`), then the number of the
  others, and a summary line with the class count.

### Loading and commands

Every `.fgd` at the top of the game folders is read at start-up.

| Command | What it does |
| --- | --- |
| `fgd_load <file>` | reads another FGD file; entities spawned from then on use it |
| `fgd_classes [filter]` | lists the classes read (the filter is a case-insensitive substring of the name), with their type, and marks point and solid classes the engine and game do not know |
| `ent_info <classname>` | prints a resolved FGD class (see [console.md](console.md)) |

### How defaults are applied

When an entity is spawned and its class is in the database (`ApplyFgdDefaults`):

- Each key with a non-empty default that the entity does not have is added, except
  `classname`, `flags` keys (a missing `spawnflags` stays 0, because editors leave it out when
  no flag is ticked), and `angle`/`angles` when the entity has the other spelling.
- A point entity without a `model` key gets the class's `studio`/`model` path, or else its
  `sprite` path. `iconsprite` is never used in game.
- A point entity without `mins` and `maxs` gets the class's `size()` box.
- Solid classes get neither a model nor a size from the FGD.
- With `developer 1`, the number of keys the FGD added is logged.
