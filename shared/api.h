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
    i32 hitSolid;      // -1 nothing, 0 the world, n the n-th solid brush entity
    i32 hitModel;      // brush model hit ("*N" is N, the world 0), -1 nothing
};

typedef i32 (*PointContentsFunc_a)(Vec3f point); // TraceContents at a point
typedef bool (*TraceLineFunc_a)(Vec3f start, Vec3f end, TraceInfo* out); // a point (hull 0)
typedef bool (*TraceHullFunc_a)(Vec3f start, Vec3f end, i32 hull, TraceInfo* out);
// Any box, with mins/maxs relative to start and end. Like GoldSrc it uses the hull its size
// fits (up to 8 wide a point, up to 36 wide hull 1, or 3 when 36 tall or less, else hull 2),
// placed at the box's bottom corner, so other sizes collide as that hull does.
typedef bool (*TraceBoxFunc_a)(Vec3f start, Vec3f end, Vec3f mins, Vec3f maxs, TraceInfo* out);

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

    PointContentsFunc_a PointContents_a;
    TraceLineFunc_a TraceLine_a;
    TraceHullFunc_a TraceHull_a;
    TraceBoxFunc_a TraceBox_a;
};

// Bump whenever EngineAPI or the game exports below change shape. The engine refuses a
// game.dll built against another version instead of calling through a stale layout.
// Branches that each bump it must not merge onto the same number: the one merged second takes
// the next value, or two different layouts would pass the check under one version.
// 7 adds the traces (PointContents_a .. TraceBox_a). The entity system branch also moves on from
// 6, so the merge of the two renumbers this.
constexpr u32 ENGINE_API_VERSION = 7;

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

extern EngineAPI* api;

extern "C" DLL_EXPORT void InitializeEngineAPI();
extern "C" DLL_EXPORT EngineAPI* GetEngineAPI();

inline EngineAPI* Engine()
{
    return GetEngineAPI();
}
