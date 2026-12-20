# Entities and FGD files

This page covers the entity system: what an entity holds, how handles work, how a map's
entities are spawned, how classes give them behaviour, how targets fire, which classes the
engine implements, and how FGD files and the class defaults fill in what a map leaves out.

Source files:

| File | What it holds |
| --- | --- |
| `oldsrc/Entity.h`, `oldsrc/Entity.cpp` | The entity core: slots, handles, keys, spawning, think/touch/use, target firing, the class registry. No renderer or file system dependencies. |
| `oldsrc/EntityClasses.cpp` | The engine's own classes (`worldspawn`, `light`, `func_door`, `trigger_once` ...). |
| `oldsrc/EntityDefaults.h`, `oldsrc/EntityDefaults.cpp` | The class defaults: the built-in table of Half-Life monsters, items and weapons (model, box, how they spawn) and the entries `Game.dll` sets. |
| `oldsrc/EntityMonsters.cpp` | How a class-defaults entity spawns (drop to floor, idle by activity) and how a script drives such a monster. |
| `oldsrc/EntityScripts.cpp`, `oldsrc/ScriptMachine.cpp`, `oldsrc/EntityHelpers.cpp` | `scripted_sequence`, `aiscripted_sequence`, `scripted_sentence`, `trigger_auto`, `monstermaker`, `info_node`. See [scripted-sequences.md](scripted-sequences.md). |
| `oldsrc/EntityWorld.h`, `oldsrc/EntityWorld.cpp` | The glue to the rest of the engine (`EntityHost`), FGD loading, rendering sync, console commands and the entity part of the EngineAPI. |
| `oldsrc/Fgd.h`, `oldsrc/Fgd.cpp` | The Valve FGD parser and class database. No engine dependencies. |
| `oldsrc/ChangeLevel.h`, `oldsrc/ChangeLevel.cpp` | Level changes: the queued request, the landmark offset, the `changelevel` command and `ChangeLevel_a`. |
| `shared/api.h` | The entity types and functions `Game.dll` sees (`EntityHandle`, `USE_*`, `SOLID_*`, `MOVETYPE_*`, `RegisterEntityClass_a` ...). |
| `Game/entities.cpp` | The demo game's class, `game_spinner`. |
| `tools/oldsrc_test.fgd` | The entity definitions of the test map. |
| `Tests/EntityTest/main.cpp` | The entity and FGD test (see [testing.md](testing.md)). |

See [architecture.md](architecture.md) for where the entity system sits in the frame, and
[game-api.md](game-api.md) for the full EngineAPI.

## The Entity struct

`struct Entity` (`oldsrc/Entity.h`) is plain data. Classes attach behaviour through function
pointers and keep extra state in `classData`.

### Slot and identity

| Field | Type | Meaning |
| --- | --- | --- |
| `index` | `u32` | Slot index. 0 is worldspawn (`ENTITY_WORLD`), 1 the player (`ENTITY_PLAYER`). |
| `serial` | `u32` | Changes every time the slot is freed. Starts at 1. |
| `used` | `bool` | The slot holds an entity. |
| `freeTime` | `double` | Entity time the slot was freed at (see [Slot reuse](#slot-reuse)). |
| `classname`, `targetname`, `target`, `killtarget`, `netname`, `message` | `std::string` | Copied from the keys of the same name. |

### Position and model

| Field | Default | Meaning |
| --- | --- | --- |
| `origin[3]`, `angles[3]` | 0 | `angles` is pitch, yaw, roll in degrees. |
| `velocity[3]`, `avelocity[3]` | 0 | Units and degrees per second. |
| `model` | empty | As written: `"models/x.mdl"`, `"sprites/x.spr"`, `"*3"` or empty. |
| `modelKind` | `None` | `None`, `Brush` (`*N`), `Studio` (`.mdl`) or `Sprite` (`.spr`). |
| `modelIndex` | 0 | Slot in the model precache list: 1 is the world, 2.. are `*1`.., then the rest. |
| `brushModel` | -1 | N of `*N`, -1 for other models. |
| `mins[3]`, `maxs[3]` | 0 | Box relative to the origin. |
| `absmin[3]`, `absmax[3]` | 0 | World bounds, updated whenever origin, model or size change. |

### Rendering

| Field | Default | Meaning |
| --- | --- | --- |
| `sequence` | 0 | Studio sequence. |
| `frame` | 0 | Studio: where the sequence starts (0..256 of its length). Sprite: current frame. Brush: non-zero selects the alternate texture frames. |
| `framerate` | 1 | Animation speed. |
| `sequenceStarts` | 0 | Not a key. A class adds 1 when it starts its sequence again from the first frame, so the renderer restarts it even when `sequence` did not change. |
| `skin`, `body` | 0 | Studio skin and body group value. |
| `scale` | 1 | Sprite and studio scale. |
| `rendermode` | `kRenderNormal` (0) | 0..5, see `RenderMode` in `shared/api.h`. Out-of-range values become 0. |
| `renderamt` | 0 | 0..255, clamped. |
| `rendercolor[3]` | 0 | 0..255 per channel, clamped. |
| `renderfx` | 0 | Stored, read back by `ent_info`. |

Rendering itself is described in [rendering.md](rendering.md).

### Logic and physics

| Field | Default | Meaning |
| --- | --- | --- |
| `spawnflags` | 0 | Class-specific bits. |
| `solid` | `SOLID_NOT` | `SOLID_NOT` 0, `SOLID_TRIGGER` 1, `SOLID_BBOX` 2, `SOLID_SLIDEBOX` 3, `SOLID_BSP` 4. |
| `movetype` | `MOVETYPE_NONE` | See [Ticks](#ticks-think-touch-use). |
| `effects` | 0 | `EF_NODRAW` (128) hides the entity. |
| `flags` | 0 | `FL_CLIENT`, `FL_MONSTER`, `FL_WORLDBRUSH`, `FL_KILLME`. |
| `health`, `speed` | 0 | Read from the keys of the same name. |
| `delay` | 0 | Seconds `Entity_UseTargets` waits before firing. |
| `nextthink` | 0 | When the next think runs: entity time, or `ltime` for `MOVETYPE_PUSH`. 0 means no think. |
| `ltime` | 0 | A pusher's own clock. It only runs while the pusher moves or waits to think. |

### Keys, callbacks and bookkeeping

| Field | Meaning |
| --- | --- |
| `keyValues` | Every key of the map entity (or the spawn call), in file order, duplicates included. |
| `think`, `touch`, `use`, `blocked` | Engine-class callbacks (`void (*)(Entity&, ...)`). |
| `gameThink`, `gameTouch`, `gameUse` | `Game.dll` callbacks (`EntityThinkFunc_a` ...). When set, they run instead of the engine ones. |
| `gameClass` | The entity was spawned by a class `Game.dll` registered. |
| `spawnOwner` | The game-class entity whose spawn function created this one, else `INVALID_HANDLE`. |
| `classData` | `std::unique_ptr<EntityClassData>`: per-class state, freed with the entity. |
| `fgdDefaults`, `fgdFirstDefault` | The keys an FGD added at spawn are `keyValues[fgdFirstDefault .. fgdFirstDefault + fgdDefaults)`. |
| `renderHandle`, `renderModel`, `renderFailed` | Owned by `EntityWorld.cpp`: the studio instance made for the model. |

`Entity::IsRemoved()` is true when the slot is free or `FL_KILLME` is set.

## Keys

All keys stay in `keyValues`. Lookups are case-insensitive.

**Common keys** also set a field. `Entity_IsCommonKey` lists them:

`classname`, `targetname`, `target`, `killtarget`, `netname`, `message`, `origin`, `angles`,
`angle`, `velocity`, `avelocity`, `model`, `sequence`, `frame`, `framerate`, `skin`, `body`,
`scale`, `rendermode`, `renderamt`, `rendercolor`, `renderfx`, `spawnflags`, `solid`,
`movetype`, `effects`, `flags`, `mins`, `maxs`, `health`, `speed`, `delay`, `nextthink`,
`ltime`.

Rules worth knowing:

- Vectors (`origin`, `angles`, `rendercolor` ...) take up to three numbers. Missing numbers
  keep their old value. Non-finite numbers become 0.
- `angle` is a yaw. -1 means straight up (pitch -90), -2 straight down (pitch 90). It is
  ignored when the entity also has an `angles` key, whichever comes first.
- `model` goes through `Entity_SetModel`. `*N` must name a brush model of the map; the
  entity then takes the brush model's bounds as its size. Anything not `*N`, `.mdl` or `.spr`
  is refused with a warning.
- `flags` never sets `FL_KILLME` from a key.
- `mins` or `maxs` alone changes only that corner (`Entity_SetSize` orders the two corners).

Reading a key (`Entity_GetKeyValue`, `GetEntityKeyValue_a`) gives the **current field value**
for common keys, so `origin` follows a moving entity. It also answers `absmin` and `absmax`.
Other keys give their stored text. Because of this, a common key always reads back, as `0`
(or an empty string for the text fields such as `targetname`) when nothing set it. `angle` is
the exception: it has no field of its own, so it reads back only when the entity has the key.
Use the key list (`GetEntityKeyCount_a` and `GetEntityKeyByIndex_a`) to
tell whether a key is really there. `game_spinner`'s `HasKey` does exactly that for `speed`.

Writing a key (`Entity_SetKeyValue`, `SetEntityKeyValue_a`) replaces the first key of that
name, or appends it, and then updates the field.

Helpers for class code:

| Function | Result |
| --- | --- |
| `Entity_FindKey(entity, key)` | Pointer to the stored text, `nullptr` when missing. |
| `Entity_KeyFloat(entity, key, fallback)` | The key as a float, or `fallback` when missing or not a number. |
| `Entity_KeyInt(entity, key, fallback)` | The key as an int, or `fallback`. |

## Handles and serials

A handle is the serial above the slot index:

```cpp
constexpr u32 ENTITY_INDEX_BITS = 13;                                  // 8192 slots
constexpr u32 ENTITY_INDEX_MASK = (1u << ENTITY_INDEX_BITS) - 1;
constexpr u32 ENTITY_SERIAL_MASK = 0xFFFFFFFFu >> ENTITY_INDEX_BITS;   // 19 bits

EntityHandle Handle() const { return (serial << ENTITY_INDEX_BITS) | index; }
```

- `ENTITY_MAX` is `1 << 13` = 8192 slots.
- `INVALID_HANDLE` is 0. A serial is never 0, so worldspawn's handle is never 0 either.
- Freeing a slot increments its serial (wrapping inside 19 bits, skipping 0). A handle kept
  after its entity was freed no longer matches: `Entity_FromHandle` returns `nullptr`, and the
  EngineAPI functions return false or 0.
- `Entity_Clear` (map unload) keeps the slots and their next serials, so handles from the
  previous map do not match entities of the next map.

### Removal

`Entity_Remove` only marks the entity: it sets `FL_KILLME`, clears every callback,
`nextthink`, `solid` (to `SOLID_NOT`) and sets `EF_NODRAW`. The slot is freed by
`Entity_FreeRemoved` at the end of the tick (and at the end of `Entity_SpawnMapEntities`).
Until then the handle still resolves, but `IsEntityValid_a` already returns false, and finds
(`Entity_FindBy*`, `Entity_ForEach`) skip it. Entities 0 and 1 cannot be removed.

### Slot reuse

`Entity_Alloc` takes the lowest free slot, except a slot freed less than 0.5 s ago (when it
was freed at entity time 2.0 or later, so not during map load). Entities that come and go
every tick, such as delayed-use helpers, spread over several slots instead of spinning one
slot's serial. When all 8192 slots are taken, it logs an error and returns `nullptr`.

## Spawning from the BSP

`EntityWorld_LoadMap` (called by the map loader, see [formats.md](formats.md)) does:

1. `Entity_BeginMap("maps/<name>.bsp", brushModelCount)`: clears everything, starts entity
   time at 1.0 (0 means "never" for `nextthink`) and fills the precache list with an empty
   slot 0, the world (1) and `*1` .. `*N-1`.
2. `Entity_SpawnMapEntities` with the key lists of the entities lump:
   - The first entity, if its classname is `worldspawn`, becomes entity 0. Otherwise a
     warning is logged and an empty `worldspawn` is made.
   - Entity 1 is spawned with only `classname` `player`.
   - The rest follow in file order.
   - Classnames with no class are counted and logged once per class at the end of the load,
     for example `No class monster_oldsrc_test: 1 entity kept with its keys only`. A class first
     met after the load (`ent_create`, `SpawnEntity_a`) logs
     `No class <name>: kept as a plain entity with its keys`, once per class and map.
   - Everything marked for removal while spawning (for example `info_null`) is freed.

Every entity, from the map, the console or the game, is spawned by `Entity_SpawnFromKeys`:

1. Skip with a warning if there is no `classname`.
2. `Entity_Alloc` a slot. Inside a game class's spawn function, the new entity's
   `spawnOwner` is the entity being spawned.
3. Copy the keys.
4. Append the FGD defaults (see [How defaults apply](#how-defaults-apply)).
5. Append the class defaults' `model`, `mins` and `maxs` when still missing (see
   [Class defaults](#class-defaults-monsters-items-and-weapons)).
6. Apply every key to its field in order.
7. Call the spawn function: a game class first, then an engine class, then the class defaults'
   spawn, else the generic behaviour below.

The result can already be marked for removal; `ent_create` and `SpawnEntity_a` treat that as
"not created".

### Entities without a class

A classname nothing registered keeps its keys and its model, so maps made for any GoldSrc
game load. Only brush entities get extra handling (`SpawnGeneric`):

- `trigger_*` brushes: hidden (`EF_NODRAW`) and `SOLID_NOT`.
- `func_water` and `func_ladder`: drawn but not solid (swimming and climbing are not handled).
- Every other brush entity: `SOLID_BSP`, `MOVETYPE_PUSH`, so it blocks the player.
- Angles are cleared for `func_water`, `momentary_door`, `func_button`, `func_conveyor`,
  `func_plat`, `func_platrot`, `func_trackchange`, `func_trackautochange` and
  `func_rot_button`, since their game code reads `angle` as a direction. `func_breakable`
  only loses its yaw.

Point entities without a class just sit there and are drawn if they have a model.

## Class defaults: monsters, items and weapons

Half-Life maps leave out the model of most point entities, because the game code sets it in
`Spawn()`: a `monster_scientist` is only a classname and an origin, and `Game.dll` calls
`SET_MODEL("models/scientist.mdl")`. Without that game code the entity would have no model.
The class defaults are the engine's copy of what the game sets: per classname, the model, the
box and how the entity is placed and animated. They are data only (`EntityClassDefaults` in
`shared/api.h`), so no Half-Life file ships with the engine; the model files come from the game
folder like any other.

### Where a model comes from

For an entity without a game or engine class, from the first of:

1. The map's own `model` key.
2. The FGD class's `studio("...")` / `model("...")` (see [How defaults apply](#how-defaults-apply)).
3. The class's entry: the one `Game.dll` set with `SetEntityClassDefaults_a`, else the
   built-in table in `oldsrc/EntityDefaults.cpp`.

Only one entry is used, whole: a game entry replaces the built-in one rather than filling in
what it leaves out. A game entry whose `model` is `""` leaves the model to the map's key, so
the entity has no model if the map gives none, even when the built-in row has one.

The box follows the same order: the map's `mins`/`maxs`, the FGD's `size()`, then the entry
(when it has `ENTITY_DEFAULTS_SIZE`). A built-in box can depend on the model the map gives:
`monster_generic` has `VEC_HULL` (-16 -16 -36)..(16 16 36) around its origin, and the human
hull (-16 -16 0)..(16 16 72) only with `models/player.mdl`, as `CGenericMonster` does. Both are appended as keys, after the FGD defaults, and
marked `(class default)` in `ent_info`. An entity with a game or engine class still gets the
model and box keys from its entry, but its own spawn function decides what to do with them.

### The built-in table

| Group | Classes | Model and box |
| --- | --- | --- |
| Monsters | `monster_alien_controller`, `monster_alien_grunt`, `monster_alien_slave`, `monster_vortigaunt`, `monster_apache`, `monster_babycrab`, `monster_barnacle`, `monster_barney`, `monster_bigmomma`, `monster_bloater`, `monster_bullchicken`, `monster_cockroach`, `monster_flyer`, `monster_gargantua`, `monster_babygarg`, `monster_gman`, `monster_headcrab`, `monster_houndeye`, `monster_human_assassin`, `monster_human_grunt`, `monster_ichthyosaur`, `monster_leech`, `monster_miniturret`, `monster_nihilanth`, `monster_osprey`, `monster_rat`, `monster_scientist`, `monster_sentry`, `monster_sitting_scientist`, `monster_snark`, `monster_tentacle`, `monster_turret`, `monster_zombie` | The model and hull the game sets (`monster_flyer`: `models/boid.mdl`). Flying, swimming and mounted ones (controller, apache, barnacle, bloater, flyer, ichthyosaur, leech, miniturret, nihilanth, osprey, sentry, tentacle, turret) do not drop. `monster_sitting_scientist` sits in `sitlookleft` or one of the four sequences after it, picked per entity. |
| Corpses | `monster_scientist_dead`, `monster_barney_dead`, `monster_hgrunt_dead`, `monster_hevsuit_dead` | The living monster's model holding the first frame of the dead pose the `pose` key picks. `monster_hevsuit_dead` always wears `player.mdl` body 1. |
| Scenery | `monster_generic`, `monster_furniture` | No model: they use the map's `model` key. Both drop. `monster_generic` idles, with `VEC_HULL` (the human hull with `models/player.mdl`), `monster_furniture` plays sequence 0. |
| Mounted tripmine | `monster_tripmine` | `v_tripmine.mdl` body 3, sequence 7 (`TRIPMINE_WORLD`), box (-8 -8 -8)..(8 8 8), held where the map put it (on a wall). |
| Xen | `xen_plantlight`, `xen_hair`, `xen_tree`, `xen_spore_small`, `xen_spore_medium`, `xen_spore_large` | `light.mdl`, `hair.mdl`, `tree.mdl`, `fungus(small).mdl`, `fungus.mdl`, `fungus(large).mdl`, in place and animated. `xen_tree` idles by activity like a monster; the others play sequence 0. The plant light, hair and tree have the game's boxes, the spores none. The random frame and speed the game gives the hair, tree and spores are not copied. |
| Weapons | `weapon_crowbar`, `weapon_9mmhandgun`, `weapon_glock`, `weapon_357`, `weapon_python`, `weapon_9mmAR`, `weapon_mp5`, `weapon_shotgun`, `weapon_crossbow`, `weapon_rpg`, `weapon_gauss`, `weapon_egon`, `weapon_hornetgun`, `weapon_handgrenade`, `weapon_satchel`, `weapon_tripmine`, `weapon_snark`, `weaponbox` | The world model (`w_*.mdl`), no box. `weapon_tripmine` uses `v_tripmine.mdl` body 3, sequence 8, as the game does. |
| Ammo | `ammo_9mmclip`, `ammo_glockclip`, `ammo_9mmAR`, `ammo_mp5clip`, `ammo_9mmbox`, `ammo_ARgrenades`, `ammo_mp5grenades`, `ammo_buckshot`, `ammo_357`, `ammo_crossbow`, `ammo_rpgclip`, `ammo_gaussclip`, `ammo_egonclip` | The `w_*` model and the item box (-16 -16 0)..(16 16 16). |
| Items | `item_healthkit`, `item_battery`, `item_suit`, `item_longjump`, `item_security`, `item_antidote`, `item_airtank`, `item_sodacan` | As ammo. `item_airtank` has the box (-16 -16 0)..(16 16 36) and stays where the map put it (it flies in the game); `item_sodacan` has no box. |

The table is the classes a Half-Life map places and whose model only the game code gives, not
every class the game has: ones spawned only by other entities or by the game (grenades,
gibs, `monster_flyer_flock`'s flyers ...) are not in it.

`ent_info <classname>` prints a class's entry (`class defaults: monster, model ..., box ...`)
even when no FGD has the class. To support another class, add a row to the table.

### How they spawn

A classname with an entry but neither a game nor an engine class spawns like Half-Life's game
code leaves it before any AI runs (`Entity_SpawnWithDefaults`):

- **Monsters** get `FL_MONSTER`, `SOLID_SLIDEBOX` and `MOVETYPE_STEP` (`MOVETYPE_FLY` for those
  that do not drop). They face their `angles`. On their first tick, once every brush entity
  exists, they drop to the floor: the box is traced up to 256 units straight down and moved to
  where it stops (`DROP_TO_FLOOR`). One that starts inside a solid or finds nothing below stays
  where the map put it, with a warning, where Half-Life would remove it. A monster is lifted one
  unit first, as `StartMonster` does, so one the map sank slightly into the floor still lands
  on it; items are not.
- **Idle**: a monster plays a sequence picked by activity `ACT_IDLE` (1), weighted by each
  sequence's activity weight, as Half-Life's `LookupActivity` does. The random numbers come
  from a seed made of the entity index, so a map looks the same every time it loads, and two
  monsters of the same model usually pick differently. As in Half-Life's `MonsterThink`, the
  next idle is picked whenever one ends, a looping one at the end of every pass: after a loop
  by the same weighted pick, which may start a fidget (an idle that does not loop), and after a
  fidget the idle with the highest weight (`LookupActivityHeaviest`), usually the subtle loop.
  A new pick restarts from frame 0 (`sequenceStarts`); the same loop picked again goes on
  without a restart. Without an `ACT_IDLE` sequence it plays the first sequence whose name
  contains `idle`, else sequence 0; that one loops if it loops, else restarts when it ends.
- **Body and skin** come from the map keys. A `body` of -1 on a class with `randomBodies`
  (the scientists' four heads) picks one of them with the entity's seed. An entry with a body
  of its own (`weapon_tripmine`, `monster_hevsuit_dead`) replaces the map's. The scientists
  (`ENTITY_DEFAULTS_SCIENTIST_SKIN`) then get skin 1 with body 2 (Luther's head, whose skin
  darkens the hands) and skin 0 with every other head, whatever the map's `skin`.
- **Items, weapons and ammo** are `SOLID_TRIGGER` and `MOVETYPE_TOSS`, and drop to the floor
  the same way (`item_airtank` does not).
- **Frozen**: corpses, items, weapons, ammo and the mounted tripmine
  (`ENTITY_DEFAULTS_FROZEN`) get `framerate` 0, whatever the map gives, so they hold the first
  frame of their sequence as Half-Life's do (`MonsterInitDead`, items never advancing frames).
  Monsters and the Xen plants are animated.

Moving, attacking, talking and following are game code and not done. A `Game.dll` that wants
them registers its own class (see [A game class](#a-game-class)).

### Missing models

A model file that is not in the game folder does not stop the map: every entity with it is
kept, with its keys, box and logic, but not drawn. The loader logs why (`Model <path> not
found`) and the first such entity drawn logs
`<model> did not load: <classname> at x y z and every other entity with it are kept but not drawn`,
each once per model and map. A sequence name an entry asks for that the model does not have is
logged once per model and name, and sequence 0 plays instead.

### Overriding from Game.dll

`SetEntityClassDefaults_a` replaces a built-in entry or adds a class; `nullptr` removes the
game's entry again, so the built-in one is back. `GetEntityClassDefaults_a` reads the entry in
use, which is the easiest way to change one field:

```cpp
EntityClassDefaults defaults = {};
if (api->GetEntityClassDefaults_a("monster_barney", &defaults))
{
    strcpy_s(defaults.model, "models/barney_hd.mdl");
    api->SetEntityClassDefaults_a("monster_barney", &defaults);
}
```

Entities spawned afterwards use it; set entries in `Game_Init`, before a map loads. The game's
entries are forgotten when `Game.dll` unloads (also on a hot reload, before `Game_Init` runs
again). After a hot reload every entity on the map that the class defaults spawned, or whose
keys came from an entry, is spawned again from its keys with the entries in use then: the
model and box keys of the old entry are replaced, and the body, sequence and animation are
chosen again (an entity held by a script is let go).

A `Game.dll` that has its own monster code registers a class for the `monster_*` name, which
then spawns instead of the engine's idle behaviour. It still receives the entry's `model`,
`mins` and `maxs` keys:

```cpp
static void ScientistSpawn(EntityHandle self)
{
    char model[64];
    api->GetEntityKeyValue_a(self, "model", model, sizeof(model)); // "models/scientist.mdl" from the class defaults
    api->SetEntityModel_a(self, model);
    // ... the game's own schedules, thinking, talking
}

api->RegisterEntityClass_a("monster_scientist", ScientistSpawn);
```

## The class registry

There are two tables, both keyed by the lower-case classname:

- **Engine classes**, filled at static initialisation by `LINK_ENTITY_TO_CLASS`.
- **Game classes**, filled by `Game.dll` through `RegisterEntityClass_a`
  (`Entity_RegisterGameClass`). A game class wins over an engine class of the same name.

| Function | Purpose |
| --- | --- |
| `LINK_ENTITY_TO_CLASS(name, spawnFunction)` | Registers an engine class. `spawnFunction` is `void (*)(Entity&)`. |
| `Entity_RegisterGameClass(name, spawn)` | Registers a game class. False for an empty name or null function. |
| `Entity_HasClass(name)` | Engine or game class exists, or class defaults spawn it. |
| `Entity_HasEngineClass(name)` | Engine class exists. |
| `Entity_IsGameClass(name)` | Game class exists. |
| `Entity_ForEachClass(visit)` | Every registered name, with whether it is a game class. |
| `Entity_GameUnloading()` | Before `Game.dll` unloads: forgets game classes and every game callback. Game-class entities stop thinking. |
| `Entity_GameLoaded()` | After a reloaded `Game.dll` initialised: removes what old game spawns made (by `spawnOwner`, recursively), then respawns each game-class entity from its keys. |

On a hot reload (`oldsrc/GameModule.cpp`), a game-class entity keeps its slot, handle and
keys, but every field is reset and rebuilt from the keys before its spawn function runs
again. State a game class wants to keep across reloads belongs in keys. See
[game-api.md](game-api.md) for the reload sequence.

## Ticks: think, touch, use

Entities run on the fixed game tick, `kGameTickRate` = 60 Hz (`oldsrc/FrameTiming.h`). Each
tick, `EntityWorld_Tick` runs `Entity_RunFrame`, then `GameHost_Update` runs `Game_Update`.

### Think

`Entity_RunFrame(dt)` goes through every live entity in index order (entities spawned during
the tick also run):

| `movetype` | What happens |
| --- | --- |
| `MOVETYPE_PUSH` | The pusher moves by `velocity` and `avelocity` on its own clock `ltime`, at most up to `nextthink`. If it ran into something it cannot push, it goes back, its clock does not advance, and its `blocked` callback runs. The think runs when `ltime` reaches `nextthink`. |
| `MOVETYPE_NOCLIP`, `MOVETYPE_FLY`, `MOVETYPE_FLYMISSILE` | `origin += velocity * dt`, `angles += avelocity * dt` with no collision, then the think. |
| anything else | Only the think. |

A think runs in the tick its time falls in: `0 < nextthink <= time + dt`. `nextthink` is
reset to 0 before the callback, so a callback that wants to think again must set it again.
Inside a think, `Entity_Time()` (and `GetEntityTime_a`) returns the time the think was due
(not before the tick's start), as GoldSrc's `gpGlobals->time` does. A `MOVETYPE_PUSH`
think sees the tick's start instead. After all entities ran,
entity time advances by `dt` and removed entities are freed.

### Touch

`Entity_Touch(self, other)` calls `gameTouch`, else `touch`. Touches come from the player:

- After every player move, `EntityWorld_MovePlayer` places entity 1 and calls
  `Entity_TouchTriggers`. Every `SOLID_TRIGGER` entity whose bounds overlap the player's is
  touched. For a trigger brush the player's box must also be inside the brush shape
  (`EntityHost::brushModelHasBox`, through the clip hull), so a sloped or diagonal trigger only
  fires where the brush really is. The player also touches triggers in `noclip`.
- When the player runs into or stands on a solid entity, `EntityWorld_PlayerImpact` calls
  `Entity_Impact`: each of the two that is not `SOLID_NOT` touches the other. This is how a
  `func_door` without a name opens.

Other entities do not touch each other yet. Movement is in [movement.md](movement.md).

### Use

`Entity_Use(target, activator, caller, useType, value)` calls `gameUse`, else `use`. Entities
marked for removal are skipped. `useType` is one of:

| Value | Name |
| --- | --- |
| 0 | `USE_OFF` |
| 1 | `USE_ON` |
| 2 | `USE_SET` |
| 3 | `USE_TOGGLE` |

`Entity_ShouldToggle(useType, currentlyOn)` is GoldSrc's `ShouldToggle`: `USE_ON` on
something already on, or `USE_OFF` on something already off, does nothing. `USE_TOGGLE` and
`USE_SET` always toggle. Most engine classes use it.

## Firing targets

`Entity_UseTargets(self, activator, useType, value)` is GoldSrc's `SUB_UseTargets`:

1. **Delay.** If `self.delay` is not 0, a helper entity of class `DelayedUse` is allocated.
   It copies `target`, `killtarget` and the origin, keeps the activator by handle, and thinks
   at `Entity_Time() + delay`. Its think fires the targets (with no delay of its own) and
   removes it. `self` may be gone by then, for example a `trigger_once`.
2. **Killtarget.** Every entity whose `targetname` equals `killtarget` is removed. With
   `developer 1`, each removal is logged.
3. **Target.** `Entity_FireTargets(target, activator, self, useType, value)` uses every
   entity whose `targetname` equals `target`, in index order.

Targetnames compare **exactly** (case-sensitive), as GoldSrc's `FIND_ENTITY_BY_TARGETNAME`
does. Classnames compare case-insensitively.

### Loop guard

Map content can make targets fire each other in a loop (two relays naming each other, a
`multi_manager` naming itself). `Entity_Use` counts:

| Constant | Value | Stops |
| --- | --- | --- |
| `kMaxUseDepth` | 64 | Uses nested inside each other (protects the stack). |
| `kMaxChainUses` | 8192 | Uses in all since the outermost use began (protects against a branching loop that would hang). |

When either limit is hit, further uses in that chain are dropped and one warning is logged
per chain: `<class> "<name>": targets fire each other in a loop; the chain was stopped after
N uses`. Both counters reset when the outermost use returns.

A loop through a `delay` or a `multi_manager` think is not nested, so it is not cut. It
fires once per delay for as long as the map runs.

## Built-in classes

All of these are in `oldsrc/EntityClasses.cpp`. Common keys (`origin`, `angles`, `model`,
`targetname`, `target`, `killtarget`, `delay`, render keys ...) apply to every class and are
not repeated. A use with `ent_fire` or from a target is a use.

| Class | Keys read | Spawnflags | Behaviour |
| --- | --- | --- | --- |
| `worldspawn` | | | Entity 0. `SOLID_BSP`, `MOVETYPE_PUSH`, `FL_WORLDBRUSH`, brush model 0, sized to the world's bounds. |
| `player` | | | Entity 1, made by the engine. `FL_CLIENT`, `SOLID_SLIDEBOX`, health 100, hidden, box (-16 -16 -36)..(16 16 36) at spawn, then the player's current hull. Moved by the player code (`EntityWorld_MovePlayer`), not by the tick. |
| `info_player_start`, `info_player_deathmatch`, `info_target`, `info_node`, `info_node_air` | | | Points. The first `info_player_start` (else the first `info_player_deathmatch`) is the spawn point. |
| `info_null` | | | Removed at spawn. |
| `light`, `light_spot` | `style`, `pattern` | 1 start off | Only a `style` from 32 to 63 can switch. On: the style is set to `pattern`, or `"m"` without one. Off: `"a"`. A use toggles. |
| `light_environment` | as `light`, plus `_light`, `pitch` | as `light` | Also sets the sky light: colour from `_light` (`r g b brightness`, default 255 each, colour scaled by brightness / 255), direction from `angles` with `pitch` overriding the pitch. Writes the `sv_skycolor_r/g/b` and `sv_skyvec_x/y/z` cvars. |
| `func_wall` | | | Angles cleared. `SOLID_BSP`, `MOVETYPE_PUSH`, `FL_WORLDBRUSH`. A use switches between the normal and the alternate texture frames (`frame` 0 / 1). |
| `func_illusionary` | | | Angles cleared. Drawn, not solid. |
| `func_wall_toggle` | | 1 starts off | As `func_wall`. A use shows it and makes it solid, or hides it and makes it non-solid. |
| `func_door` | `angle`/`angles`, `speed` (0 becomes 100), `wait` (default 4, -1 stays open), `lip` (default 0) | 1 start open, 32 toggle (no auto return), 256 use only | See [func_door](#func_door). |
| `trigger_once` | `message` | 1 allow monsters, 2 no clients | Hidden `SOLID_TRIGGER` volume. Fires its targets once, then is removed 0.1 s later. |
| `trigger_multiple` | `message`, `wait` (default 0.2, 0 becomes 0.2) | as `trigger_once` | Fires, then ignores touches for `wait` seconds. A negative `wait` fires once, as `trigger_once`. |
| `trigger_relay` | `triggerstate` (0 off, 1 on, anything else toggle; default 2) | 1 remove after firing | A use fires its targets with that use type. |
| `trigger_changelevel` | `map`, `landmark`, `changetarget`, `changedelay` | 2 use only | Hidden `SOLID_TRIGGER` volume that goes to another map. See [Level changes](#level-changes). |
| `info_landmark` | | | Point. The reference a level change keeps the player's offset from. |
| `fireanddie` | `target`, `delay` | | Made by a level change on the new map: on the first tick it fires its targets (through `delay`) with itself as activator, then removes itself. |
| `multi_manager` | every non-common key | 1 multithreaded | See [multi_manager](#multi_manager). |
| `env_sprite` | `framerate` (default 0), `scale` | 1 start on, 2 play once | See [Sprites and models](#sprites-and-models). |
| `cycler_sprite` | `framerate` (default 10) | | Always animating sprite, `SOLID_SLIDEBOX`. A use stops it, the next use restarts it. |
| `cycler` | `sequence`, `framerate` | | Studio model playing its sequence. `SOLID_SLIDEBOX`, health 80000, box (-16 -16 0)..(16 16 72) unless it has a size. A use stops and restarts the animation. |
| `env_model` | | 1 start off | Studio model for scenery, never solid. A use shows or hides it. |
| `scripted_sequence`, `aiscripted_sequence` | `m_iszEntity`, `m_iszPlay`, `m_iszIdle`, `m_flRadius`, `m_fMoveTo`, `m_iszMoveTarget`, `m_iRepeat`, `m_iszFireOnBegin`, `m_iszFireOnCancel` | 1 wait till seen, 4 repeatable, 8 leave corpse, 16 start on spawn, 32 no interruptions, 64 override AI, 128 no script movement, 256 continue on death | Point. A monster walks to it, plays an action and gives the map events. See [scripted-sequences.md](scripted-sequences.md). |
| `scripted_sentence` | `sentence`, `entity`, `radius`, `duration`, `refire`, `volume`, `attenuation` | 1 fire once, 4 interrupt speech, 8 concurrent | Point. A monster says a sound file. See [scripted-sequences.md](scripted-sequences.md#scripted_sentence). |
| `trigger_auto` | `triggerstate` (default 2) | 1 remove after firing | Point. Fires its targets once, 0.1 s after it spawned. |
| `monstermaker` | `monstertype`, `m_cNumMonsters`, `m_imaxlivechildren`, `spawn_interval`, `child_name`, `child_<key>` | 1 start on, 4 cyclic, 16 no space check | Point. Makes monsters of a class. See [scripted-sequences.md](scripted-sequences.md#monstermaker). |

### Triggers

`trigger_once` and `trigger_multiple` (GoldSrc's `InitTrigger`) clear their angles, are hidden
and `SOLID_TRIGGER`. Their volume is the brush model, or the `mins`/`maxs` box for a point
entity. A touch fires when the toucher is a client (`FL_CLIENT`) and spawnflag 2 is not set,
or a monster (`FL_MONSTER`) and spawnflag 1 is set. When it fires:

- `message`, if any, is printed to the log for a client activator.
- `Entity_UseTargets(self, activator, USE_TOGGLE, 0)`.
- `trigger_multiple` waits `wait` seconds (through `nextthink`) before it can fire again.
  `trigger_once` clears its touch and removes itself 0.1 s later.

A use toggles the trigger between `SOLID_TRIGGER` and `SOLID_NOT` (GoldSrc's `ToggleUse`).

### Level changes

`trigger_changelevel` and `info_landmark` work as in Half-Life, for the player only.

**The trigger.** `SpawnChangeLevel` reads `map`, `landmark`, `changetarget` and `changedelay`
(seconds, default 0) and warns, as GoldSrc does, when `map` (`a trigger_changelevel doesn't
have a map`) or `landmark` is missing. It is an invisible trigger like `trigger_once` (brush
model or `mins`/`maxs`, angles cleared). Without spawnflag 2 the player's touch fires it; with
spawnflag 2 only a use does. Only a `trigger_changelevel` with a `targetname` can be used, and
a use never switches it off. Only clients (`FL_CLIENT`) fire it by touch; monsters never do.

When it fires (`ChangeLevelNow`):

1. A second firing in the same entity tick is ignored (several player commands run per tick).
   Without a `map` it only logs `trigger_changelevel without a map; ignored`.
2. Its own `target` and `killtarget` fire through `Entity_UseTargets`, as GoldSrc's does.
3. It asks the engine through `EntityHost::changeLevel(map, landmark, changetarget,
   changedelay)`. The engine only queues the request (`ChangeLevel_Request`): the load frees
   every entity, the trigger included, so it cannot happen inside the touch.

**No bounce back.** A touch only counts once the trigger is *armed*. It starts unarmed; from
the map's first tick, a think (`ChangeLevelArmThink`) looks every 0.1 s whether the player
entity's box is in the trigger (`Entity_IsInTrigger`, the same test as touching, brush shape
included) and arms it once the player is not. After it fires it is unarmed again, so a change
that fails (missing map) is retried only after the player has stepped out and back in. GoldSrc
avoids an immediate bounce only by the mapper putting the way back just outside where the
player arrives. Here a player who arrives inside a `trigger_changelevel` (a landmark offset
that lands in it, a `changelevel` typed while standing where it maps into one, a spawn point in
one) stays until it has walked out and comes back in.

**The change** happens in `ChangeLevel_RunPending`, called by the main loop after the frame's
entity and game ticks (see [architecture.md](architecture.md#frame-loop)):

1. The request is dropped if a map was loaded or unloaded since it was made (a `map`,
   `restart` or `disconnect` in between), even the same map again (`Map_GetChangeCount`).
2. `Player_SaveForLevelChange` keeps the player's state and gives its origin (the box centre).
   The first `info_landmark` whose `targetname` is the landmark name gives the old landmark
   origin (GoldSrc's `FindLandmark`; targetnames compare exactly). If there is none, a warning
   is logged.
3. `Map_Load(map)`. If the map does not parse, the old one keeps running (the file was already
   checked to exist when the request was queued). If it parsed but its renderer data could not
   be built, the old map is already unloaded: no map is loaded, an error is logged and
   `Game_LevelChanged(previousMap, "", "")` tells the game.
4. If both maps have the landmark, the player is put at
   `new landmark origin + (old player origin - old landmark origin)` with its view angles,
   velocity and duck state (see [movement.md](movement.md#level-changes)), and the log says
   `Arrived on <map> by landmark "<name>": player x y z (was x y z on <old map>)`. Otherwise it
   starts at `info_player_start` as after `map`, with `Arrived on <map> at info_player_start`
   (and a warning naming the map without the landmark when the old map had it). The player is
   placed there on the next frame, from the camera `Map_Load` put at the spawn point; until
   then nothing moves the camera back to where the player was on the old map.
5. `Game_LevelChanged(previousMap, map, landmark)` runs in `Game.dll`, if it exports it
   (see [game-api.md](game-api.md#game-exports)).
6. With a `changetarget`, a `fireanddie` entity is spawned with `target` = changetarget and
   `delay` = changedelay. It fires on the new map's first tick, through `Entity_UseTargets`, so
   the targets are used `changedelay` seconds after that, with the `fireanddie` as activator,
   as GoldSrc's `CFireAndDie` does.

Only one change waits at a time; a second request in the same frame is refused with a warning.
Once one is waiting, the player runs no more movement commands that frame, so it leaves from
where it touched the trigger. The time the load takes is not counted as game time: the frame
clock starts again after it, so the player does not run on with its velocity for up to 0.25 s
before the new map is first drawn.

The same change is available as the console command `changelevel <map> [landmark]` and to the
game as `ChangeLevel_a(map, landmark)` (no changetarget). Both check that a map is loaded and
that `maps/<map>.bsp` exists before queuing.

**Known differences from Half-Life:**

| Half-Life | oldsrc |
| --- | --- |
| Entities inside the `trigger_transition` volume (or the landmark's PVS) around the landmark go to the next map with the player, monsters included. | Only the player goes. `trigger_transition` has no class; nothing else is carried over. |
| Visited maps are saved and restored as they were left when the player comes back. | Every map starts fresh from its BSP, each time it is entered. |
| `changelevel` keeps the player's health, weapons and other game state. | The engine keeps the movement state only; anything else is up to `Game.dll` (`Game_LevelChanged`). |
| Deathmatch ignores `trigger_changelevel`. | There is no game mode; it always works. |
| The player could be sent straight back if it arrives in the next map's way back. | It is not: see *No bounce back* above. |

### func_door

1. The move direction comes from `angle`/`angles` (GoldSrc's `SetMovedir`), then the angles are
   cleared.
2. The open position is the origin plus the direction times
   `|dx| * (sizeX - 2) + |dy| * (sizeY - 2) + |dz| * (sizeZ - 2) - lip`.
3. Spawnflag 1 starts it at the open position and swaps the two positions.
4. Touch: a player opens a door **without a targetname**. Spawnflag 256 removes the touch.
5. Use: opens a closed door. With spawnflag 32, also closes an open door.
6. It moves at `speed` on its own clock. At the top it fires its targets, then after `wait`
   seconds moves back, unless `wait` is -1 or spawnflag 32 is set.
7. Blocked by the player: it turns back (closing becomes opening and the other way round).
   A door with a negative `wait` waits until the way is clear. Damage (`dmg`) is not applied.

### multi_manager

Every key is a target with its value as the delay in seconds, except: common keys, keys that
start with `_`, `wait`, `master` and keys starting with `zhlt_`. A `#` and everything after it
is dropped from the key name, so `door#1` and `door#2` fire `door` twice (editors need unique
key names). Delays that are not numbers or are negative count as 0. Targets are sorted by
delay; equal delays keep the map's order.

A use starts the sequence. Targets due at once fire inside the use. While a sequence runs,
another use is ignored, unless spawnflag 1 (multithreaded) is set: then a copy of the entity
runs the sequence again in parallel and removes itself when done.

Because every unknown key is a target, an FGD default for a non-common key on
`multi_manager` would also become a target. Keep `multi_manager` FGD entries free of such
defaults.

### Sprites and models

`env_sprite`:

- An editor sets only the yaw. If yaw is non-zero and roll is 0, the yaw moves to the roll,
  so an oriented sprite turns about its roll.
- A sprite with a `targetname` and without spawnflag 1 starts hidden. Others start visible.
- It animates when `framerate` is not 0 and the sprite has more than 2 frames, or when
  spawnflag 2 is set. The frame advances by `framerate` per second in steps of 0.1 s and wraps.
  With spawnflag 2 it hides itself at the end instead.
- A use toggles it on and off. Turning on resets the frame to 0.

`cycler_sprite` animates the same way but always, and wraps at the frame count.

### scripted_sequence

Handled by `oldsrc/EntityScripts.cpp` and `oldsrc/ScriptMachine.cpp`; the keys, flags, state machine
and limits are in [scripted-sequences.md](scripted-sequences.md). In short: a use makes a monster
(found by name, else by class within a radius) walk or run to the script's place, take its angle,
play `m_iszPlay` the number of times `m_iRepeat` says, and go back to its idles or its AI, firing
the begin, end and cancel targets on the way. It works on monsters the engine animates from the
class defaults and on the monsters of `game.dll` that registered `ScriptActorOps`.

## Adding a class

### An engine class

Engine classes live in `oldsrc/EntityClasses.cpp` (or any engine file that includes
`Entity.h`). Write a spawn function, set fields and callbacks, and register it with
`LINK_ENTITY_TO_CLASS`. The example below is the engine-side equivalent of `game_spinner`. It
is an example, **not** a class that exists in the code.

```cpp
namespace
{
	constexpr double kExampleSpinInterval = 0.05;

	void ExampleSpinnerThink(Entity& self)
	{
		// Stored as the "speed" key, read into self.speed by the common key code
		self.angles[1] = std::fmod(self.angles[1] + self.speed * static_cast<float>(kExampleSpinInterval), 360.0f);
		Entity_UpdateAbsBounds(self);
		self.nextthink = Entity_Time() + kExampleSpinInterval;
	}

	void UseExampleSpinner(Entity& self, Entity*, Entity*, int useType, float)
	{
		const bool on = self.think != nullptr;
		if (!Entity_ShouldToggle(useType, on))
			return;
		self.think = on ? nullptr : ExampleSpinnerThink;
		self.nextthink = on ? 0.0 : Entity_Time() + kExampleSpinInterval;
	}

	void SpawnExampleSpinner(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		if (!Entity_FindKey(self, "model"))
			Entity_SetModel(self, "models/oldsrc_test.mdl");
		if (!Entity_FindKey(self, "speed"))
			self.speed = 90.0f;
		self.use = UseExampleSpinner;
		self.think = ExampleSpinnerThink;
		self.nextthink = Entity_Time() + kExampleSpinInterval;
	}
}

LINK_ENTITY_TO_CLASS(example_spinner, SpawnExampleSpinner);
```

Points to follow:

- The spawn function runs after the keys were applied, so fields already hold the map's
  values. Read class-only keys with `Entity_KeyFloat`/`Entity_KeyInt`/`Entity_FindKey`.
- Keep extra state in a struct derived from `EntityClassData`, stored in `self.classData`.
- For a brush mover use `MOVETYPE_PUSH` and `SOLID_BSP`, move it with `velocity`, and set
  `nextthink` on `ltime` (see `LinearMove` in `EntityClasses.cpp`). Set `blocked` if it must
  react to the player in the way.
- Fire targets with `Entity_UseTargets(self, activator, useType, value)`, not by hand, so
  `delay` and `killtarget` work.
- Add the class to an FGD so editors can place it (see [FGD files](#fgd-files)).
- Add a check to `Tests/EntityTest/main.cpp`; it compiles `EntityClasses.cpp` directly.

### A game class

Game classes live in `Game.dll` and only see handles. `Game/entities.cpp` registers
`game_spinner`, which is the reference example. The full flow:

**1. Register in `Game_Init`** (`Game/main.cpp` calls `RegisterGameEntities()`):

```cpp
bool RegisterGameEntities()
{
	return api->RegisterEntityClass_a("game_spinner", SpinnerSpawn);
}
```

**2. Spawn.** The spawn function gets the handle after the keys and FGD defaults were applied.
`game_spinner` gives itself a default model and speed, then starts thinking:

```cpp
void SpinnerSpawn(EntityHandle self)
{
	char model[260] = {};
	api->GetEntityKeyValue_a(self, "model", model, sizeof(model));
	if (model[0] == '\0')
		api->SetEntityModel_a(self, kSpinnerDefaultModel);   // "models/oldsrc_test.mdl"
	if (!HasKey(self, "speed"))
	{
		char speed[32] = {};
		std::snprintf(speed, sizeof(speed), "%g", kSpinnerDefaultSpeed);   // 90
		api->SetEntityKeyValue_a(self, "speed", speed);
	}
	api->SetEntityKeyValue_a(self, "spinning", "1");
	api->SetEntityUse_a(self, SpinnerUse);
	api->SetEntityThink_a(self, SpinnerDropToFloor, api->GetEntityTime_a() + kSpinnerThinkInterval);
}
```

Defaults are written as keys, so `ent_info` shows them and a hot reload spawns the entity again
with the same values. `HasKey` walks the key list because `GetEntityKeyValue_a` on a common key
(`speed`) always succeeds (see [Keys](#keys)).

**3. Think.** The first think waits until every entity spawned, then traces down up to 256
units with `TraceLine_a` and moves onto what it hits (GoldSrc's `DROP_TO_FLOOR`). The regular
think turns the yaw by `speed * 0.05` and schedules itself 0.05 s later:

```cpp
void SpinnerThink(EntityHandle self)
{
	Vec3f angles = {};
	if (!api->GetEntityAngles_a(self, &angles))
		return;
	angles.y += KeyFloat(self, "speed", 0.0f) * static_cast<float>(kSpinnerThinkInterval);
	if (angles.y >= 360.0f || angles.y <= -360.0f)
		angles.y = static_cast<float>(std::fmod(angles.y, 360.0f));
	api->SetEntityAngles_a(self, angles);
	api->SetEntityThink_a(self, SpinnerThink, api->GetEntityTime_a() + kSpinnerThinkInterval);
}
```

**4. Use.** The use toggles the `spinning` key and starts or stops the think
(`SetEntityThink_a(self, nullptr, 0.0)` stops it). `USE_ON` and `USE_OFF` force the state.

**5. FGD.** `tools/oldsrc_test.fgd` describes the class for editors:

```
@PointClass base(Targetname, Angles) studio() = game_spinner : "A model the game turns (game.dll class)"
[
	model(studio) : "Model" : "models/oldsrc_test.mdl"
	speed(integer) : "Degrees per second" : 90
]
```

With this FGD loaded, a `game_spinner` placed without `model` or `speed` gets both as FGD
defaults before `SpinnerSpawn` runs.

Rules for game classes:

- Keep only handles in the game. Check them with `IsEntityValid_a`; a stale handle is refused.
- Everything a spawn function creates with `SpawnEntity_a` is owned by the spawning entity and
  removed on a hot reload, because spawning the owner again recreates it.
- After `Game.dll` unloads, game callbacks are cleared and game-class entities stop thinking
  until the new `Game.dll` spawns them again.

## FGD files

The engine reads Valve-format FGD files, the entity definitions Hammer, J.A.C.K. and newbspguy
use. It needs them for what an editor shows but a map may leave out: default key values, the
model of a point entity, and its size.

### Loading

- **Autoload.** `EntityWorld_Init` runs after the file system starts and before `Game.dll`
  loads. It reads every `.fgd` file at the top of the game folders
  (`FS_ListFiles(".", ".fgd")`: every name found in any search path, once, sorted). See
  [filesystem.md](filesystem.md).
- **`fgd_load <file>`** reads one more file through the search paths. Entities spawned from
  then on use it. Entities already spawned are not changed; load the map again to apply it.
- `@include "x.fgd"` is looked up next to the including file first, then through the search
  paths. Includes nest up to 8 levels. A file that includes itself, directly or through
  others, is reported and skipped.
- A class defined again (later file, or the same file loaded twice) replaces the earlier
  definition. Class names are case-insensitive.
- Each load logs `Loaded N entity classes from <file> (E errors), M classes known`, and at
  most 20 error lines per file, then `... and K more errors in <file>`.

### Parsed syntax

| Syntax | Handling |
| --- | --- |
| `//` comments | To the end of the line. |
| `@BaseClass`, `@PointClass`, `@SolidClass` | Base (only inherited), point and brush classes. |
| `@NPCClass`, `@KeyFrameClass`, `@MoveClass`, `@FilterClass`, any other `@...Class` | Treated as point classes. |
| `@include "file"` | See above. |
| Other `@` entries (`@mapsize(...)`, `@MaterialExclusion [...]`, `@AutoVisGroup ...`) | Skipped. |
| `base(A, B)` | Inheritance, in order. |
| `size(x y z, x y z)` | The box. The two corners are ordered per axis. |
| `size(x y z)` | A box of that size centred on the origin. |
| `color(r g b)` | Editor colour, clamped to 0..255. |
| `studio("path")`, `model("path")`, `model({"path": "x", ...})`, `studio(path)` | The model drawn for the class. |
| `studio()`, `model()` | The `model` key names the model. |
| `sprite("path")`, `sprite()` | Same for sprites. |
| `iconsprite("path")` | Editor icon only. Shown by `ent_info`, never drawn in game. |
| Any other helper (`decal()`, `flags(Angle)`, `offset()`, `halfgridsnap`, `lightprop()` ...) | Kept as text in `FgdClass::helpers`, otherwise ignored. |
| `name : "Description"` | Class description; `"a" + "b"` joins long strings. |
| `key(type) [readonly] [report] : "Display" : default : "Description"` | A key. Every part after the type is optional. `: :` leaves the default out but keeps a description. Defaults may be numbers or quoted strings. |
| `key(choices) ... = [ value : "Label" ... ]` | Choices. |
| `spawnflags(flags) = [ bit : "Label" : 0/1 ... ]` | Flags. Without an explicit default, the key's default is the sum of the bits marked 1. |
| `input Name(type) : "..."`, `output Name(type) : "..."` | Parsed and dropped, so FGDs written for editors that also target Source can be read. |

Key names and types are stored lower case. A key defined twice in a class keeps the last
definition in the first position.

**Errors** are collected as `file:line: message`. Parsing resumes at the next `@`, so one
broken entry does not lose the rest of the file. An unterminated quoted string stops the file
at that point. The parser is fuzz-tested by `EntityTest` (see [testing.md](testing.md)).

### Inheritance

`FgdDatabase::Resolve(name, out)` merges a class with its bases:

- Keys of the bases come first (recursively, in `base()` order), then the class's own. A key
  defined again replaces the inherited one in place.
- `size`, `color`, model, sprite and icon come from the nearest class that has them.
- Each class is merged once per resolve, so cycles, unknown bases and bases shared by two
  parents are harmless. Inheritance deeper than 32 levels is treated as a cycle.

### How defaults apply

`Entity_SpawnFromKeys` calls `ApplyFgdDefaults` before the keys are applied. For the resolved
class of the entity's classname, it appends to the entity's keys:

- Every key with a non-empty default that the entity does not have, **except**:
  - `classname`;
  - `flags`-type keys (`spawnflags`). Editors leave `spawnflags` out when no flag is ticked,
    and GoldSrc reads a missing one as 0, so a default-on flag the mapper turned off would
    come back on;
  - `angle` when the entity has `angles`, and `angles` when it has `angle`.
- For point classes without a `model` key: `model` from `studio("...")`/`model("...")`, else
  from `sprite("...")`. Nothing for `studio()` without a path.
- For point classes with `size()` and neither `mins` nor `maxs`: `mins` and `maxs`.

Brush classes (`@SolidClass`) never get a model or size from the FGD.

Added keys are marked `(FGD default)` in `ent_info`. With `developer 1`, each spawn logs
`<class>: N keys from the FGD`. Defaults are applied as text, exactly like map keys, so a game
class cannot tell them apart from keys the map wrote.

Example: the test map's `monster_oldsrc_test` has no `model` key. Its FGD entry has
`studio("models/oldsrc_test.mdl")` and `size(-16 -16 0, 16 16 72)`, so it spawns with that
model and box.

## Console commands and cvars

Registered by `EntityWorld_RegisterCommands`, except `changelevel` (`ChangeLevel_RegisterCommands`). See
[console.md](console.md) for the console.

| Command | Usage | What it does |
| --- | --- | --- |
| `ent_list` | `ent_list [classname filter]` | Lists live entities: index, classname, targetname, model, origin, `(hidden)` when `EF_NODRAW`. The filter is a case-insensitive substring of the classname. |
| `ent_info` | `ent_info <index>` | Prints an entity's fields and every key. Keys an FGD added are marked `(FGD default)`, keys from the class defaults `(class default)`. The header says `(game class)` or `(no class)` when it applies. |
| `ent_info` | `ent_info <classname>` | Prints the resolved FGD class: type, description, source file and line, whether `Game.dll`, the engine or the class defaults spawn it, `base()`, `size()`, `color()`, model, sprite, icon and every key with its default and choices. Then the class defaults entry, if any. A class with an entry but no FGD class prints only that. |
| `ent_fire` | `ent_fire <targetname> [on\|off\|toggle\|set]` | Uses every entity with that targetname, with the player as activator and caller. `0`..`3` are accepted for the use type. Default `toggle`. |
| `ent_create` | `ent_create <classname> [key value ...]` | Spawns an entity through `Entity_SpawnFromKeys`. Without `origin`, it is placed 64 units in front of the camera (horizontally) and 64 units below the camera (the feet under a standing eye; no trace to the floor), and then, without `angle`/`angles`, it faces the camera. An entity given an `origin` gets no angles. Needs a loaded map. |
| `ent_remove` | `ent_remove <index>` | Removes the entity at the end of the tick. Not 0 or 1. |
| `fgd_load` | `fgd_load <file.fgd>` | Loads an FGD file (see [Loading](#loading)). |
| `fgd_classes` | `fgd_classes [filter]` | Lists the FGD classes (`base`, `point`, `solid`, name, description). Non-base classes with no engine or game class are marked `[no class]`. |
| `changelevel` | `changelevel <map> [landmark]` | Goes to `maps/<map>.bsp` keeping the player's offset from the `info_landmark` named `landmark` (registered by `ChangeLevel_RegisterCommands`, see [Level changes](#level-changes)). Without a landmark, or one missing from either map, the player starts at `info_player_start`. |

| Cvar | Default | Meaning |
| --- | --- | --- |
| `developer` | `0` | 1 logs the keys an FGD added at each spawn and every entity `killtarget` removes. |
| `sv_skycolor_r`, `sv_skycolor_g`, `sv_skycolor_b` | `0` | Sky light colour (0..255), set by `light_environment`. |
| `sv_skyvec_x`, `sv_skyvec_y`, `sv_skyvec_z` | `0` | Direction the sky light shines in, set by `light_environment`. |

## Maps from newbspguy, Hammer and J.A.C.K.

The engine reads the compiled BSP's entities lump. It does not read `.map` or `.rmf` files.

**Hammer and J.A.C.K.** Load the game's FGD (for example `halflife.fgd`) and
`tools/oldsrc_test.fgd` in the editor's game configuration, so the engine's own and test
classes (`game_spinner`, `monster_oldsrc_test`, and the classes listed there) can be placed.
Compile with the usual GoldSrc tools; the entities lump goes into the BSP unchanged.

**newbspguy** edits the entities lump of a compiled BSP directly. Point it at the same FGD
files. Changes show up the next time the map is loaded.

**Copy the FGD to the game folder** (top level, for example `valve/oldsrc_test.fgd`), so the
engine loads the same definitions as the editor. Without it, entities still spawn, but keys
the editor would have shown as defaults are missing, and point entities without a `model` key
have no model. The test map's setup in the README copies `oldsrc_test.fgd` into
`oldsrc\x64\Release\valve\`.

Things that matter when mapping for this engine:

- `spawnflags` defaults are never applied from the FGD. Tick the flags you want in the editor.
- Targetnames are case-sensitive.
- In a `multi_manager`, use `name#1`, `name#2` to fire the same target twice. Keys starting
  with `_` or `zhlt_`, and `wait` and `master`, are not targets.
- A light only switches if its `style` key is between 32 and 63.
- `trigger_*` brush classes that the engine does not implement are hidden and non-solid.
  Other unknown brush classes block the player. Unknown classes are listed once in the log
  when the map loads; `fgd_classes` marks them `[no class]`.
- Brush entities turn about their `origin`. Without an origin brush the origin is the map
  origin, so a turned brush moves away. `func_wall`, `func_illusionary`, `func_wall_toggle`,
  `func_door` and the triggers clear their angles.
- Use `ent_list`, `ent_info <index>` and `ent_fire <name>` to check a map's logic in the
  engine, and `developer 1` to see FGD defaults and killtargets.
- For map chaining, give both maps an `info_landmark` with the same name in matching places of
  the shared geometry, and put each map's `trigger_changelevel` (with `map` and `landmark`)
  where the player arrives *outside* the other map's one, as in Half-Life. Entities in a
  `trigger_transition` volume do not come along.
