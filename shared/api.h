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
constexpr u32 INVALID_HANDLE = 0;

struct Color4f
{
    f32 r, g, b, a;
};

struct SpriteInfo
{
    u32 frameCount;
    u32 maxWidth;   // pixels, largest frame
    u32 maxHeight;
    u32 texFormat;  // SPR texture format: 0 normal, 1 additive, 2 index alpha, 3 alpha test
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

    RegisterCvarFunc_a RegisterCvar_a;
    SetCvarFunc_a SetCvar_a;
    GetCvarFloatFunc_a GetCvarFloat_a;
    GetCvarIntFunc_a GetCvarInt_a;
    GetCvarBoolFunc_a GetCvarBool_a;
    GetCvarStringFunc_a GetCvarString_a;
};

// Bump whenever EngineAPI or the game exports below change shape. The engine refuses a
// game.dll built against another version instead of calling through a stale layout.
constexpr u32 ENGINE_API_VERSION = 4;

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
