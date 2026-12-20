// api.h
#pragma once

// Everything here crosses the engine/game DLL boundary, so it uses plain C types only:
// no STL containers, no D3D11 objects, no engine structs. Resources are opaque u32 handles
// owned by the engine, which keeps the game independent of the renderer and the CRT layout.

#include "defines.h"
#include <utilities.h>

// Severity passed to Engine_Print / EngineAPI::Print_a; the engine logger maps it
// to info, warning or error (colour in the in-game console, tag in oldsrc.log).
enum SysErrCode : int
{
    SYS_OK = 0,
    SYS_WARNING = 1,
    SYS_ERROR = 2,
    SYS_FATAL = 3,
};

// 0 is never a valid handle. Handles of freed resources are rejected rather than reused,
// so a stale handle draws nothing instead of drawing someone else's texture.
typedef u32 TextureHandle;
typedef u32 SpriteHandle;
typedef u32 ModelHandle;
typedef u32 ModelInstanceHandle;
typedef u32 SoundHandle;        // a precached sound file
typedef u32 SoundChannelHandle; // one playing instance of a sound
constexpr u32 INVALID_HANDLE = 0;

struct Color4f
{
    f32 r, g, b, a;
};

// World position or direction, in GoldSrc units and axes (x forward, y left, z up for an
// entity with no rotation)
struct Vec3f
{
    f32 x, y, z;
};

struct SpriteInfo
{
    u32 frameCount;
    u32 maxWidth;   // pixels, largest frame
    u32 maxHeight;
    u32 texFormat;  // SPR texture format: 0 normal, 1 additive, 2 index alpha, 3 alpha test
};

struct ModelInfo
{
    u32 sequenceCount;
    u32 skinCount;  // skin families
    u32 bodyCount;  // different "body" values: the product of the body parts' submodel counts
    u32 boneCount;
};

struct ModelSequenceInfo
{
    char name[32];
    u32 frameCount;
    f32 fps;
    u32 looping;    // 1 = wraps at its last frame, 0 = stops on it
};

typedef int(*PrintFunc_a)(const char*, enum SysErrCode);
typedef void(*PrintIntFunc_a)(i32);
typedef void* (*GetWindowFunc_a)();
typedef void (*GetScreenSizeFunc_a)(i32* outWidth, i32* outHeight);

// Textures. Draw calls take pixel coordinates, origin at the top-left of the window,
// and are only valid while the game is rendering a frame.
// wadPath is relative to the game folders; null or "" searches the mounted WADs in order.
typedef TextureHandle (*LoadWad3TextureByNameFunc_a)(const char* wadPath, const char* textureName);
typedef TextureHandle (*CreateTextureIndexed8Func_a)(
    u32 width,
    u32 height,
    const u8* indices,      // width * height palette indices
    const u8* palette,      // 256 RGB triplets
    bool transparentMask);  // index 255 is transparent, like '{' WAD textures
typedef bool (*GetTextureSizeFunc_a)(TextureHandle, u32* outWidth, u32* outHeight);
typedef void (*DrawTextureFunc_a)(TextureHandle, f32 x, f32 y, f32 w, f32 h, Color4f tint);
typedef void (*FreeTextureFunc_a)(TextureHandle);

// Sprites (.spr): every frame lives in the engine; the game picks which frame to draw.
// Frame numbers here count images: the frames inside a frame group are numbered one after
// another (frameCount includes them). GoldSrc counts a whole group as one frame and picks the
// image inside it by time, so its frame numbers (e.g. from map entities) do not match these
// for sprites with groups; mapping them needs a group lookup that this API does not have yet.
typedef SpriteHandle (*LoadSpriteFunc_a)(const char* sprPath);
typedef bool (*GetSpriteInfoFunc_a)(SpriteHandle, SpriteInfo* outInfo);
typedef f32 (*GetSpriteFrameIntervalFunc_a)(SpriteHandle, u32 frame);
typedef void (*DrawSpriteFunc_a)(SpriteHandle, u32 frame, f32 x, f32 y, f32 w, f32 h, Color4f tint);
typedef void (*FreeSpriteFunc_a)(SpriteHandle);

// Studio models (.mdl) in the 3D view. A model is loaded once (with its <name>T.mdl and
// <name>01.mdl.. files) and placed in the world as instances, which the engine draws every frame
// while they are visible, lit by the map, from the next frame on. Each instance plays its own
// sequence at the sequence's frames per second times its framerate. Origins are in world units,
// angles are pitch, yaw and roll in degrees. Instances keep their model alive after FreeModel.
// Everything the game still holds is freed when game.dll is unloaded.
typedef ModelHandle (*LoadModelFunc_a)(const char* mdlPath);
typedef bool (*GetModelInfoFunc_a)(ModelHandle, ModelInfo* outInfo);
typedef bool (*GetModelSequenceInfoFunc_a)(ModelHandle, u32 sequence, ModelSequenceInfo* outInfo);
typedef void (*FreeModelFunc_a)(ModelHandle);
typedef ModelInstanceHandle (*SpawnModelInstanceFunc_a)(ModelHandle, const f32* origin3, const f32* angles3);
typedef void (*SetModelInstanceTransformFunc_a)(ModelInstanceHandle, const f32* origin3, const f32* angles3, f32 scale);
// Starts the sequence at frame; framerate multiplies its speed (0 holds the frame)
typedef void (*SetModelInstanceSequenceFunc_a)(ModelInstanceHandle, i32 sequence, f32 frame, f32 framerate);
typedef void (*SetModelInstanceAppearanceFunc_a)(ModelInstanceHandle, i32 skin, i32 body);
typedef void (*SetModelInstanceVisibleFunc_a)(ModelInstanceHandle, bool visible);
typedef f32 (*GetModelInstanceFrameFunc_a)(ModelInstanceHandle); // frame the instance is at now, drawn or not
typedef void (*FreeModelInstanceFunc_a)(ModelInstanceHandle);

// Console variables, shared with the engine console ("name" prints it, "name value" sets it).
// Registering an existing name keeps its current value (for example one loaded from config.cfg)
// and attaches the callback. Callbacks into the game are dropped when game.dll is unloaded.
enum CvarFlags : u32
{
    CVAR_NONE = 0,
    CVAR_ARCHIVE = 1 << 0,  // saved to config.cfg on quit (ignored with CHEAT or READONLY)
    CVAR_CHEAT = 1 << 1,    // console can only change it while sv_cheats is 1
    CVAR_READONLY = 1 << 2, // console cannot change it, code still can
};
typedef void (*CvarChangedFunc_a)(const char* name, const char* value, void* userData);
typedef bool (*RegisterCvarFunc_a)(const char* name, const char* defaultValue, u32 flags,
    const char* description, CvarChangedFunc_a onChange, void* userData);
typedef bool (*SetCvarFunc_a)(const char* name, const char* value);
typedef f32 (*GetCvarFloatFunc_a)(const char* name);  // 0 if the cvar does not exist
typedef i32 (*GetCvarIntFunc_a)(const char* name);
typedef bool (*GetCvarBoolFunc_a)(const char* name);
// Copies the value (always null-terminated) and returns its full length, 0 if the cvar does not exist
typedef u32 (*GetCvarStringFunc_a)(const char* name, char* outBuffer, u32 bufferSize);

// Sounds. Names are relative to the sound/ folder of the game folders ("weapons/pistol.wav",
// ".wav" may be left out); a name is loaded once and stays cached for the engine's lifetime, so
// handles survive a game.dll reload. Like GoldSrc, a sound fades out linearly with distance:
// gain = volume * (1 - distance * attenuation / SOUND_NOMINAL_CLIP_DIST), so with ATTN_NORM it
// is silent at 1250 units. ATTN_NONE plays at full volume everywhere, centred (no panning).
constexpr f32 ATTN_NONE = 0.0f;
constexpr f32 ATTN_NORM = 0.8f;
constexpr f32 ATTN_IDLE = 2.0f;
constexpr f32 ATTN_STATIC = 1.25f;
constexpr f32 SOUND_NOMINAL_CLIP_DIST = 1000.0f;

enum SoundFlags : u32
{
    SOUND_NONE = 0,
    // Loop the whole sound. A sound with a cue point in its file always loops from the cue,
    // as in GoldSrc, with or without this flag.
    SOUND_LOOP = 1 << 0,
};

typedef SoundHandle (*PrecacheSoundFunc_a)(const char* name); // INVALID_HANDLE if it cannot be loaded
// Starts the sound at origin. volume 0..1. Returns INVALID_HANDLE when nothing was started (bad
// handle, or every channel busy with a louder sound). A channel handle goes stale on its own
// once a non-looping sound ends or another sound steals its channel.
typedef SoundChannelHandle (*EmitSoundFunc_a)(SoundHandle, Vec3f origin, f32 volume, f32 attenuation, u32 flags);
typedef void (*StopSoundFunc_a)(SoundChannelHandle);
// Where the sounds are heard from, normally the camera: position plus its forward and right
// unit vectors (right decides which ear a sound is panned to). Lasts until set again.
typedef void (*SetListenerFunc_a)(Vec3f origin, Vec3f forward, Vec3f right);

// Entities: everything placed in a map (the entities lump), plus what the engine or the game
// spawns later. Entity 0 is worldspawn and entity 1 the player. A handle is the entity's index
// and a serial number that changes whenever the slot is freed, so a handle kept after its
// entity was removed is refused (functions return false/0) instead of reaching the slot's next
// entity. Removal is deferred to the end of the tick, so a handle stays readable for the rest of
// the tick it was removed in; but from the moment of RemoveEntity_a the entity no longer thinks,
// touches or takes new callbacks, and IsEntityValid_a returns false for it.
//
// Keys are the map's key/value pairs, kept in their file order and looked up case-insensitively.
// The keys the engine itself uses (origin, angles, model, targetname, target, rendermode,
// spawnflags, ...) read back the entity's current value and setting them changes it, so
// "origin" follows the entity as it moves. Engine-only fields can be read and set the same way:
// velocity, avelocity, solid, movetype, effects, flags, nextthink, ltime, mins, maxs, health.
//
// Classes: a map entity whose classname the game registered (RegisterEntityClass_a) is spawned
// by calling the game's function; otherwise the engine's own class, if any, spawns it. Unknown
// classnames are kept as plain entities with all their keys. Callbacks into the game are dropped
// when game.dll is unloaded; after a reload the game's classes are spawned again from their keys.
typedef u32 EntityHandle;

// GoldSrc's values, so a map's keys and the game code mean the same numbers
enum RenderMode : i32
{
    kRenderNormal = 0,
    kRenderTransColor,   // flat colour (rendercolor) at renderamt opacity
    kRenderTransTexture, // texture at renderamt opacity
    kRenderGlow,
    kRenderTransAlpha,
    kRenderTransAdd,     // added to the screen, scaled by renderamt
};

enum EntityUseType : i32
{
    USE_OFF = 0,
    USE_ON = 1,
    USE_SET = 2,
    USE_TOGGLE = 3,
};

enum EntitySolid : i32
{
    SOLID_NOT = 0,      // touches nothing
    SOLID_TRIGGER = 1,  // touch callbacks only, never blocks
    SOLID_BBOX = 2,
    SOLID_SLIDEBOX = 3, // players and monsters
    SOLID_BSP = 4,      // brush models
};

enum EntityMoveType : i32
{
    MOVETYPE_NONE = 0,     // never moves; think only
    MOVETYPE_WALK = 3,
    MOVETYPE_STEP = 4,
    MOVETYPE_FLY = 5,
    MOVETYPE_TOSS = 6,
    MOVETYPE_PUSH = 7,     // brush movers: move by velocity on their own clock (ltime)
    MOVETYPE_NOCLIP = 8,   // moves by velocity and avelocity through everything
    MOVETYPE_FLYMISSILE = 9,
    MOVETYPE_BOUNCE = 10,
};

// "effects" bits
constexpr u32 EF_NODRAW = 128;

// "flags" bits
constexpr u32 FL_CLIENT = 1u << 3;
constexpr u32 FL_MONSTER = 1u << 5;
constexpr u32 FL_WORLDBRUSH = 1u << 25;
constexpr u32 FL_KILLME = 1u << 30; // removed at the end of the tick

typedef void (*EntitySpawnFunc_a)(EntityHandle self);
// nextthink came: the callback sets the next one (SetEntityThink_a) to keep thinking
typedef void (*EntityThinkFunc_a)(EntityHandle self);
// other touched self: a SOLID_TRIGGER self overlapped by other, or two solid entities meeting
typedef void (*EntityTouchFunc_a)(EntityHandle self, EntityHandle other);
// self is used (a target fired at it, ent_fire): activator started the chain, caller fired it
typedef void (*EntityUseFunc_a)(EntityHandle self, EntityHandle activator, EntityHandle caller, i32 useType, f32 value);

typedef bool (*RegisterEntityClassFunc_a)(const char* classname, EntitySpawnFunc_a spawn);
typedef u32 (*GetEntityCountFunc_a)(); // highest entity index in use + 1
typedef EntityHandle (*GetEntityByIndexFunc_a)(u32 index); // INVALID_HANDLE for a free slot
// Searches in index order after "after" (INVALID_HANDLE starts at entity 0); INVALID_HANDLE when there is no more
typedef EntityHandle (*FindEntityByClassnameFunc_a)(EntityHandle after, const char* classname);
typedef EntityHandle (*FindEntityByTargetnameFunc_a)(EntityHandle after, const char* targetname);
typedef EntityHandle (*FindEntityInSphereFunc_a)(EntityHandle after, Vec3f origin, f32 radius);
typedef bool (*IsEntityValidFunc_a)(EntityHandle);
// Copies the value (always null-terminated); false if the entity does not exist, or the key is
// not stored and not one of the engine's fields. Those fields always read back (as 0 or empty
// when nothing set them), so whether the map gave one shows only in the key list
// (GetEntityKeyCount_a, GetEntityKeyByIndex_a).
typedef bool (*GetEntityKeyValueFunc_a)(EntityHandle, const char* key, char* outValue, u32 valueSize);
typedef bool (*SetEntityKeyValueFunc_a)(EntityHandle, const char* key, const char* value);
typedef u32 (*GetEntityKeyCountFunc_a)(EntityHandle);
typedef bool (*GetEntityKeyByIndexFunc_a)(EntityHandle, u32 index, char* outKey, u32 keySize, char* outValue, u32 valueSize);
typedef bool (*GetEntityVectorFunc_a)(EntityHandle, Vec3f* outValue);
typedef void (*SetEntityVectorFunc_a)(EntityHandle, Vec3f value);
// ".mdl" (studio model), ".spr" (sprite) or "*N" (brush model N of the map); also sets the bounds of a brush model
typedef bool (*SetEntityModelFunc_a)(EntityHandle, const char* model);
// Spawns an entity of classname with keyValuePairs[0..2*pairCount) as "key", "value" pairs, as
// if it came from the map. INVALID_HANDLE when no map is loaded or the class removed it while spawning.
typedef EntityHandle (*SpawnEntityFunc_a)(const char* classname, const char* const* keyValuePairs, u32 pairCount);
typedef void (*RemoveEntityFunc_a)(EntityHandle);
// nextThink is in entity time (GetEntityTime_a), or on the entity's own ltime for MOVETYPE_PUSH; 0 stops thinking
typedef void (*SetEntityThinkFunc_a)(EntityHandle, EntityThinkFunc_a think, f64 nextThink);
typedef void (*SetEntityTouchFunc_a)(EntityHandle, EntityTouchFunc_a touch);
typedef void (*SetEntityUseFunc_a)(EntityHandle, EntityUseFunc_a use);
typedef void (*UseEntityFunc_a)(EntityHandle target, EntityHandle activator, EntityHandle caller, i32 useType, f32 value);
// GoldSrc's SUB_UseTargets: after self's "delay", removes the "killtarget" entities and uses
// every entity named by self's "target"
typedef void (*UseEntityTargetsFunc_a)(EntityHandle self, EntityHandle activator, i32 useType, f32 value);
typedef void (*FireTargetsFunc_a)(const char* targetname, EntityHandle activator, EntityHandle caller, i32 useType, f32 value);
// Seconds of entity time: advances with the fixed game ticks while a map is loaded
typedef f64 (*GetEntityTimeFunc_a)();

// Collision with the loaded map: the world and its solid brush entities, through the map's clip
// hulls as GoldSrc's traces do. A trace moves a point or a box from start to end and stops in
// front of the first thing in the way. Without a map nothing is hit and the calls return false.
// Hulls: 0 a point, 1 the standing player (-16 -16 -36)..(16 16 36), 2 large monsters
// (-32 -32 -32)..(32 32 32), 3 the crouching player (-16 -16 -18)..(16 16 18); a hull's box is
// centred on the traced position.
enum TraceContents : i32
{
    CONTENTS_EMPTY = -1,
    CONTENTS_SOLID = -2,
    CONTENTS_WATER = -3,
    CONTENTS_SLIME = -4,
    CONTENTS_LAVA = -5,
    CONTENTS_SKY = -6,
};

struct TraceInfo
{
    u32 allSolid;      // the whole move was inside solid
    u32 startSolid;    // it started inside solid (fraction is then 0)
    u32 inOpen;        // it went through empty space
    u32 inWater;       // it went through water, slime or lava
    f32 fraction;      // part of the move done, 1 = nothing hit
    Vec3f endPos;      // where it stopped
    Vec3f planeNormal; // the surface hit, facing the start
    f32 planeDist;
    EntityHandle hitEntity; // what was hit: worldspawn for the world, INVALID_HANDLE for nothing
    i32 hitModel;      // brush model hit ("*N" is N, the world 0), -1 nothing
};

typedef i32 (*PointContentsFunc_a)(Vec3f point); // TraceContents at a point
typedef bool (*TraceLineFunc_a)(Vec3f start, Vec3f end, TraceInfo* out); // a point (hull 0)
typedef bool (*TraceHullFunc_a)(Vec3f start, Vec3f end, i32 hull, TraceInfo* out);
// Any box, with mins/maxs relative to start and end. Like GoldSrc it uses the hull its size
// fits (up to 8 wide a point, up to 36 wide hull 1, or 3 when 36 tall or less, else hull 2),
// placed at the box's bottom corner, so other sizes collide as that hull does.
typedef bool (*TraceBoxFunc_a)(Vec3f start, Vec3f end, Vec3f mins, Vec3f maxs, TraceInfo* out);

// Level changes, as GoldSrc's changelevel: loads maps/<map>.bsp and keeps the player where it
// stands relative to the info_landmark whose targetname is landmark (in both maps), with its
// view, velocity and crouch. Without a landmark, or one missing from either map, the player
// starts at info_player_start. The change is queued and happens at the end of the frame's game
// ticks, so it is safe to ask from a think, touch or use callback; entity handles of the old
// map are stale afterwards. False when no map is loaded, map is empty or not found, or another
// change is already waiting. The game hears of the change through Game_LevelChanged.
typedef bool (*ChangeLevelFunc_a)(const char* map, const char* landmark);

// Class defaults: what a map entity of a class gets when neither the map nor an FGD gives it,
// standing in for what Half-Life's game code sets in each class's Spawn(): the model, the box,
// and how it is placed and animated. The engine has a built-in table for Half-Life's monsters,
// items and weapons (monster_scientist gets models/scientist.mdl, item_battery
// models/w_battery.mdl ...). The game can replace an entry or add classes. The model goes in
// as the entity's "model" key, after the map's own and the FGD's (studio()/model()); the box as
// "mins"/"maxs" when neither the map nor the FGD's size() gave one.
enum EntityClassDefaultsFlags : u32
{
    // A monster: FL_MONSTER, SOLID_SLIDEBOX, faces its angles and loops an idle sequence picked
    // by activity. Without it the class is an item: SOLID_TRIGGER, playing sequence 0 (or the
    // one given) unless ENTITY_DEFAULTS_FROZEN.
    ENTITY_DEFAULTS_MONSTER = 1 << 0,
    ENTITY_DEFAULTS_SIZE = 1 << 1,    // mins and maxs are given
    ENTITY_DEFAULTS_NO_DROP = 1 << 2, // flies, swims or hangs: stays where the map put it instead of dropping to the floor
    // Holds the first frame of its sequence (framerate 0), as Half-Life's corpses
    // (MonsterInitDead), items and weapons do, whatever framerate the map gives
    ENTITY_DEFAULTS_FROZEN = 1 << 3,
    // The scientist's heads: once body is resolved, body 2 (Luther, HEAD_LUTHER) wears skin 1
    // for his darker hands and every other head skin 0, as the scientist classes set it
    ENTITY_DEFAULTS_SCIENTIST_SKIN = 1 << 4,
};

struct EntityClassDefaults
{
    char model[64];          // "" leaves the model to the map's "model" key (monster_generic)
    Vec3f mins;              // with ENTITY_DEFAULTS_SIZE, relative to the origin
    Vec3f maxs;
    u32 flags;               // EntityClassDefaultsFlags
    i32 body;                // >= 0 replaces the map's body; -1 keeps it
    i32 randomBodies;        // > 0: a body of -1 picks one of 0 .. randomBodies - 1 (the scientist's heads)
    i32 sequence;            // >= 0: always this sequence instead of an idle
    // A fixed sequence by name instead of an idle; with several names separated by commas the
    // entity's "pose" key picks one (corpses). "name+N" is that sequence or one of the N after
    // it, picked at random per entity (the sitting scientist's poses). "" picks an idle.
    char sequenceNames[128];
};

// Replaces the built-in entry of classname, or adds a class; defaults nullptr removes the game's
// entry again. Entities spawned from then on use it. False for an empty classname. The game's
// entries are forgotten when game.dll is unloaded.
typedef bool (*SetEntityClassDefaultsFunc_a)(const char* classname, const EntityClassDefaults* defaults);
// The entry in use for classname (the game's, else the built-in one); false when there is none
typedef bool (*GetEntityClassDefaultsFunc_a)(const char* classname, EntityClassDefaults* outDefaults);

// Combat: damage, hit boxes, view model, effects and the buttons the player holds.
//
// Damage: an entity takes damage when it has been made damageable (SetEntityDamageHandlers_a,
// or the engine's own player). DamageEntity_a lowers its health by the amount (the game has
// already applied whatever multipliers it wants, such as a hit group's), pushes it along
// "direction" by "knockback" units per second when it can move, and calls the handlers. When
// health reaches 0 the entity is dead ("deadflag" 1): it takes no more damage and "killed" runs
// once. Entity 1, the player, is damageable from the start.
//
// Hit boxes: studio models carry boxes bound to bones, each with a group number. TraceBullet_a
// moves a ray through the map and through every entity that has a hit box model (or else a
// solid box), the models posed as they are drawn, and stops at the nearest thing hit.
enum DamageKind : i32
{
    DAMAGEKIND_GENERIC = 0,
    DAMAGEKIND_BULLET,
    DAMAGEKIND_MELEE,
    DAMAGEKIND_BLAST,
    DAMAGEKIND_FALL,
    DAMAGEKIND_CRUSH,
    DAMAGEKIND_BURN,
    DAMAGEKIND_POISON,
};

// The group numbers studiomdl writes for hit boxes ($hgroup); 0 is "not a particular part"
enum HitGroup : i32
{
    HITGROUP_GENERIC = 0,
    HITGROUP_HEAD,
    HITGROUP_CHEST,
    HITGROUP_STOMACH,
    HITGROUP_LEFT_ARM,
    HITGROUP_RIGHT_ARM,
    HITGROUP_LEFT_LEG,
    HITGROUP_RIGHT_LEG,
    HITGROUP_COUNT
};

// What a surface is made of, for the sound and the mark a hit leaves. The engine reads it from
// the first letter of the texture's name (c concrete, m metal, d dirt, v vent, g grate, t tile,
// w wood, p computer, y glass, f flesh; a leading '{', '~' or "+N" is skipped, and water, '!', counts
// as concrete).
enum SurfaceMaterial : i32
{
    SURFACE_CONCRETE = 0,
    SURFACE_METAL,
    SURFACE_DIRT,
    SURFACE_VENT,
    SURFACE_GRATE,
    SURFACE_TILE,
    SURFACE_WOOD,
    SURFACE_COMPUTER,
    SURFACE_GLASS,
    SURFACE_FLESH,
    SURFACE_SKY,
    SURFACE_COUNT
};

struct DamageInfo
{
    EntityHandle attacker;   // who gets the credit (the player for a weapon), INVALID_HANDLE for the world
    EntityHandle inflictor;  // what did it (a weapon, a projectile), INVALID_HANDLE if the same as the attacker
    f32 amount;              // health taken
    i32 kind;                // DamageKind
    Vec3f direction;         // unit vector from the source towards the target
    Vec3f point;             // where it hit, world space
    i32 hitGroup;            // HitGroup of the box that was hit, HITGROUP_GENERIC if not known
    f32 knockback;           // units per second added to the target's velocity along direction
};

struct BulletTraceInfo
{
    TraceInfo trace;         // where the ray stopped; hitEntity is the entity hit, worldspawn for the map
    i32 hitbox;              // index of the hit box in the model, -1 when no hit box was hit
    i32 hitGroup;            // HitGroup of that box, HITGROUP_GENERIC otherwise
    i32 material;            // SurfaceMaterial of what was hit (flesh for a model, sky for the sky)
};

// The player's view, where shots start and where the view model is held
struct ViewInfo
{
    Vec3f eye;
    Vec3f angles;            // pitch (positive looks down), yaw, roll in degrees
    Vec3f forward;
    Vec3f right;
    Vec3f up;
    Vec3f velocity;          // of the player
    u32 onGround;            // 1 while the player stands on something
};

// Buttons the player holds, from the console commands +attack, +attack2, +reload and +use (bound to
// the left and right mouse buttons, R and E when the player has not bound them)
enum InputButtons : u32
{
    INPUT_ATTACK = 1u << 0,
    INPUT_ATTACK2 = 1u << 1,
    INPUT_RELOAD = 1u << 2,
    INPUT_USE = 1u << 3,
};

// An event of the sequence a model instance played, written into the model by its author
// (a footstep, a muzzle flash, a sound). event and type are the numbers studiomdl stored, options
// is its text.
struct ModelEvent
{
    i32 event;
    i32 type;
    char options[64];
};

// Marks left on surfaces
enum DecalKind : i32
{
    DECAL_BULLET_HOLE = 0,
    DECAL_MELEE_MARK = 1,
};

// Called after the entity lost health (applied is what was taken); the entity may be dead
typedef void (*EntityDamagedFunc_a)(EntityHandle self, const DamageInfo* info, f32 applied);
// Called once when health reaches 0
typedef void (*EntityKilledFunc_a)(EntityHandle self, const DamageInfo* info);
// Makes the entity damageable and sets its handlers (either may be null)
typedef void (*SetEntityDamageHandlersFunc_a)(EntityHandle, EntityDamagedFunc_a damaged, EntityKilledFunc_a killed);
// Returns the damage taken (0 for an entity that cannot be hurt or is dead already)
typedef f32 (*DamageEntityFunc_a)(EntityHandle target, const DamageInfo* info);
// Whether anything was hit before end. ignore (usually the shooter) is skipped.
typedef bool (*TraceBulletFunc_a)(Vec3f start, Vec3f end, EntityHandle ignore, BulletTraceInfo* out);
typedef bool (*GetViewFunc_a)(ViewInfo* out);
typedef u32 (*GetInputButtonsFunc_a)();
// The weapon slot the player asked for with the console commands slot1, slot2 ... (1 and up),
// -1 for "lastinv"; 0 when nothing was asked. Each request is returned once.
typedef i32 (*TakeWeaponSelectFunc_a)();
// Events passed since the last call for this instance (its sequence started over counts as a
// new start, so an event at frame 0 plays again), at most maxEvents, in the order they come.
// Only the game's own instances.
typedef u32 (*PollModelEventsFunc_a)(ModelInstanceHandle, ModelEvent* outEvents, u32 maxEvents);
// Draws the instance as the player's view model: placed at the eye along the view angles with
// offset (forward, right, up) added, projected with its own field of view (degrees, horizontal
// on a 4:3 screen), after the world and with the depth buffer cleared so it never sinks into
// walls. enabled false makes it an ordinary instance again.
typedef void (*SetModelInstanceViewModelFunc_a)(ModelInstanceHandle, bool enabled, f32 fov, const f32* offset3);
typedef void (*AddDecalFunc_a)(i32 kind, Vec3f position, Vec3f normal, f32 size);
// A short additive flash at an attachment of an instance (it follows the instance)
typedef void (*AddMuzzleFlashFunc_a)(ModelInstanceHandle, i32 attachment, f32 size, f32 seconds);
// Text in pixels from the top-left of the window, drawn over everything for one frame
typedef void (*DrawTextFunc_a)(f32 x, f32 y, const char* text, Color4f color, f32 scale);
// A line in the world for debugging (senses, paths): drawn through walls, about a pixel wide, by the
// next frame's world pass and then forgotten, so ask again every frame it should show. Colour
// is 0..1 and added to what is behind it. At most 256 segments a frame.
typedef void (*DrawDebugLineFunc_a)(Vec3f from, Vec3f to, Color4f color);

// Scripted sequences: the engine runs the script entities (scripted_sequence, aiscripted_sequence)
// and asks the game's monsters to do what a script says through this table. The game fills it
// once and hands it over with SetScriptActorOps_a; a monster the engine's class defaults animate
// by themselves needs nothing from the game. Every function takes the monster's handle, and
// "script" is the handle of the script entity that holds it, so one script cannot take a
// monster another one is using.
enum ScriptActorFlags : u32
{
    SCRIPT_ACTOR_OVERRIDE_AI = 1u << 0,     // take it even while it fights
    SCRIPT_ACTOR_NO_INTERRUPTION = 1u << 1, // damage during the script does not change what it does
};

enum ScriptActorMove : i32
{
    SCRIPT_ACTOR_MOVE_BUSY = 0,    // still on its way
    SCRIPT_ACTOR_MOVE_ARRIVED = 1,
    SCRIPT_ACTOR_MOVE_FAILED = 2,  // no way there, or stuck
};

struct ScriptActorOps
{
    // Whether the game's own code runs this entity as a monster a script can take
    bool (*IsActor)(EntityHandle actor);
    // Takes it over: its own behaviour stops. False when it is dead, held by another script or (without the override flag) fighting.
    bool (*Claim)(EntityHandle actor, EntityHandle script, u32 flags);
    // Gives it back to its own behaviour; with leaveCorpse it stays where it is, dead and not solid
    void (*Release)(EntityHandle actor, EntityHandle script, bool leaveCorpse);
    bool (*IsAlive)(EntityHandle actor);
    // Whether it was hurt since the last call (only while a script holds it)
    bool (*TakeHurt)(EntityHandle actor);
    // Starts walking or running to a place on the floor
    bool (*MoveTo)(EntityHandle actor, Vec3f goal, bool run);
    i32 (*MoveState)(EntityHandle actor); // ScriptActorMove
    // Turns on the spot towards a yaw; true once it faces it
    bool (*TurnTo)(EntityHandle actor, f32 yaw);
    // Puts it there, facing yaw
    void (*Place)(EntityHandle actor, Vec3f origin, f32 yaw);
    // Plays the sequence of that name (any case) from its first frame. Returns the seconds one pass takes, negative when the model has none.
    f32 (*Play)(EntityHandle actor, const char* sequence);
};
typedef void (*SetScriptActorOpsFunc_a)(const ScriptActorOps* ops);

// ---- Files, commands and the debug panel ----

// Reads a text file through the engine's search paths (config/weapons.cfg and so on). Returns the
// number of bytes written to outText, which is always terminated; 0 when the file is missing or
// empty. A longer file is cut to outSize - 1 bytes.
typedef u32 (*ReadTextFileFunc_a)(const char* path, char* outText, u32 outSize);
// Last write time in 100 ns ticks, only meaningful compared with an earlier value of the same file
typedef bool (*GetFileTimeFunc_a)(const char* path, u64* outTime);
// Name of the loaded map without folder or extension. Returns its length, 0 with no map.
typedef u32 (*GetMapNameFunc_a)(char* outName, u32 outSize);

// A console command the game adds (reload_config). argv[0] is the command's name. Dropped when
// the game unloads.
typedef void (*GameCommandFunc_a)(i32 argc, const char* const* argv);
typedef bool (*RegisterCommandFunc_a)(const char* name, GameCommandFunc_a function, const char* description);

// A number the debug panel can change with a slider. The engine writes straight into *value, so it
// must stay valid until the game unloads or ClearTunables_a is called. Group and name are copied.
enum TunableType : i32
{
    TUNABLE_FLOAT = 0, // value points to an f32
    TUNABLE_DOUBLE,    // value points to an f64
};
typedef bool (*RegisterTunableFunc_a)(const char* group, const char* name, i32 type, void* value, f64 minValue, f64 maxValue);
typedef void (*ClearTunablesFunc_a)();

// What the debug panel shows about one monster
struct MonsterDebugInfo
{
    EntityHandle handle;
    EntityHandle enemy;     // INVALID_HANDLE when it has none
    char classname[32];
    char mood[16];
    char intent[16];
    f32 health;
    f32 enemyDistance;      // 0 without an enemy
    f32 memoryAge;          // seconds since the enemy was seen, -1 when it has no memory of one
    f32 heardAge;           // seconds since the last noise it heard, -1 when none
    f32 eyeHeight;
    f32 viewRange;
    f32 fieldOfView;
    f32 hearingScale;
    f32 occludedHearing;
    u32 enemyVisible;
    u32 scripted;
    u32 dead;
};

// What the game answers the panel with. Both run on the main thread, only while the panel is open.
struct DebugPanelOps
{
    u32 (*monsterCount)();                                   // slots to ask about, some may be empty
    bool (*getMonster)(u32 slot, MonsterDebugInfo* out);     // false for an empty slot
};
typedef void (*SetDebugPanelOpsFunc_a)(const DebugPanelOps* ops); // nullptr removes it

struct EngineAPI
{
    PrintFunc_a Print_a;
    PrintIntFunc_a PrintInt_a;
    GetWindowFunc_a GetWindow_a;
    GetScreenSizeFunc_a GetScreenSize_a;

    LoadWad3TextureByNameFunc_a LoadWad3TextureByName_a;
    CreateTextureIndexed8Func_a CreateTextureIndexed8_a;
    GetTextureSizeFunc_a GetTextureSize_a;
    DrawTextureFunc_a DrawTexture_a;
    FreeTextureFunc_a FreeTexture_a;

    LoadSpriteFunc_a LoadSprite_a;
    GetSpriteInfoFunc_a GetSpriteInfo_a;
    GetSpriteFrameIntervalFunc_a GetSpriteFrameInterval_a;
    DrawSpriteFunc_a DrawSprite_a;
    FreeSpriteFunc_a FreeSprite_a;

    LoadModelFunc_a LoadModel_a;
    GetModelInfoFunc_a GetModelInfo_a;
    GetModelSequenceInfoFunc_a GetModelSequenceInfo_a;
    FreeModelFunc_a FreeModel_a;
    SpawnModelInstanceFunc_a SpawnModelInstance_a;
    SetModelInstanceTransformFunc_a SetModelInstanceTransform_a;
    SetModelInstanceSequenceFunc_a SetModelInstanceSequence_a;
    SetModelInstanceAppearanceFunc_a SetModelInstanceAppearance_a;
    SetModelInstanceVisibleFunc_a SetModelInstanceVisible_a;
    GetModelInstanceFrameFunc_a GetModelInstanceFrame_a;
    FreeModelInstanceFunc_a FreeModelInstance_a;

    RegisterCvarFunc_a RegisterCvar_a;
    SetCvarFunc_a SetCvar_a;
    GetCvarFloatFunc_a GetCvarFloat_a;
    GetCvarIntFunc_a GetCvarInt_a;
    GetCvarBoolFunc_a GetCvarBool_a;
    GetCvarStringFunc_a GetCvarString_a;

    PrecacheSoundFunc_a PrecacheSound_a;
    EmitSoundFunc_a EmitSound_a;
    StopSoundFunc_a StopSound_a;
    SetListenerFunc_a SetListener_a;

    RegisterEntityClassFunc_a RegisterEntityClass_a;
    GetEntityCountFunc_a GetEntityCount_a;
    GetEntityByIndexFunc_a GetEntityByIndex_a;
    FindEntityByClassnameFunc_a FindEntityByClassname_a;
    FindEntityByTargetnameFunc_a FindEntityByTargetname_a;
    FindEntityInSphereFunc_a FindEntityInSphere_a;
    IsEntityValidFunc_a IsEntityValid_a;
    GetEntityKeyValueFunc_a GetEntityKeyValue_a;
    SetEntityKeyValueFunc_a SetEntityKeyValue_a;
    GetEntityKeyCountFunc_a GetEntityKeyCount_a;
    GetEntityKeyByIndexFunc_a GetEntityKeyByIndex_a;
    GetEntityVectorFunc_a GetEntityOrigin_a;
    SetEntityVectorFunc_a SetEntityOrigin_a;
    GetEntityVectorFunc_a GetEntityAngles_a;
    SetEntityVectorFunc_a SetEntityAngles_a;
    SetEntityModelFunc_a SetEntityModel_a;
    SpawnEntityFunc_a SpawnEntity_a;
    RemoveEntityFunc_a RemoveEntity_a;
    SetEntityThinkFunc_a SetEntityThink_a;
    SetEntityTouchFunc_a SetEntityTouch_a;
    SetEntityUseFunc_a SetEntityUse_a;
    UseEntityFunc_a UseEntity_a;
    UseEntityTargetsFunc_a UseEntityTargets_a;
    FireTargetsFunc_a FireTargets_a;
    GetEntityTimeFunc_a GetEntityTime_a;

    PointContentsFunc_a PointContents_a;
    TraceLineFunc_a TraceLine_a;
    TraceHullFunc_a TraceHull_a;
    TraceBoxFunc_a TraceBox_a;

    ChangeLevelFunc_a ChangeLevel_a;

    SetEntityClassDefaultsFunc_a SetEntityClassDefaults_a;
    GetEntityClassDefaultsFunc_a GetEntityClassDefaults_a;

    SetEntityDamageHandlersFunc_a SetEntityDamageHandlers_a;
    DamageEntityFunc_a DamageEntity_a;
    TraceBulletFunc_a TraceBullet_a;
    GetViewFunc_a GetView_a;
    GetInputButtonsFunc_a GetInputButtons_a;
    TakeWeaponSelectFunc_a TakeWeaponSelect_a;
    PollModelEventsFunc_a PollModelEvents_a;
    SetModelInstanceViewModelFunc_a SetModelInstanceViewModel_a;
    AddDecalFunc_a AddDecal_a;
    AddMuzzleFlashFunc_a AddMuzzleFlash_a;
    DrawTextFunc_a DrawText_a;
    DrawDebugLineFunc_a DrawDebugLine_a;

    SetScriptActorOpsFunc_a SetScriptActorOps_a;

    ReadTextFileFunc_a ReadTextFile_a;
    GetFileTimeFunc_a GetFileTime_a;
    GetMapNameFunc_a GetMapName_a;
    RegisterCommandFunc_a RegisterCommand_a;
    RegisterTunableFunc_a RegisterTunable_a;
    ClearTunablesFunc_a ClearTunables_a;
    SetDebugPanelOpsFunc_a SetDebugPanelOps_a;
};

// Bump whenever EngineAPI or the game exports below change shape. The engine refuses a
// game.dll built against another version instead of calling through a stale layout.
// Branches that each bump it must not merge onto the same number: the one merged second takes
// the next value, or two different layouts would pass the check under one version.
// 7 added the entities on one branch and the traces (PointContents_a .. TraceBox_a) on another;
// 8 has both; 9 names the entity a trace hit (TraceInfo::hitEntity); 10 adds level changes
// (ChangeLevel_a and the optional Game_LevelChanged export); 11 adds class defaults
// (SetEntityClassDefaults_a, GetEntityClassDefaults_a); 12 adds combat (damage, bullet traces
// against hit boxes, model events, the view model, decals, muzzle flashes, input buttons, text);
// 13 adds DrawDebugLine_a; 14 adds SetScriptActorOps_a (scripted sequences driving the game's monsters);
// 15 adds ReadTextFile_a, GetFileTime_a, GetMapName_a, RegisterCommand_a, RegisterTunable_a,
// ClearTunables_a and SetDebugPanelOps_a (config files, console commands and the debug panel).
constexpr u32 ENGINE_API_VERSION = 15;

// Filled by the game's GetGameInfo export with the values it was compiled with.
// The engine calls GetGameInfo before it knows which version the game was built for, so this
// struct must never change: a bigger GameInfo in a newer game.dll would be written past the end
// of an older engine's copy. New data goes into EngineAPI or a new export behind the version check.
struct GameInfo
{
    u32 apiVersion;
    u32 engineApiSize;
};
static_assert(sizeof(GameInfo) == 8, "GameInfo is part of the version handshake and must keep its layout");

// Exports every game.dll must provide (extern "C", looked up by name).
typedef void (*GetGameInfoFunc)(GameInfo*);   // "GetGameInfo"
typedef bool (*GameInitFunc)(EngineAPI*);     // "Game_Init": once after load, false aborts
typedef void (*GameUpdateFunc)(float);        // "Game_Update": game logic, 0..N times per frame at a fixed dt
typedef void (*GameRenderFunc)(float);        // "Game_Render": once per frame, alpha = fraction of a tick since the last update
typedef void (*GameShutdownFunc)();           // "Game_Shutdown": before the dll is unloaded
// "Game_LevelChanged", optional: after a level change (trigger_changelevel, changelevel,
// ChangeLevel_a) loaded the new map and placed the player, before the first game tick there.
// landmark is the one the player arrived by, "" when it started at info_player_start. map is ""
// when the new map failed after the old one was already unloaded: no map is loaded then.
typedef void (*GameLevelChangedFunc)(const char* previousMap, const char* map, const char* landmark);

extern EngineAPI* api;

extern "C" DLL_EXPORT void InitializeEngineAPI();
extern "C" DLL_EXPORT EngineAPI* GetEngineAPI();

inline EngineAPI* Engine()
{
    return GetEngineAPI();
}
