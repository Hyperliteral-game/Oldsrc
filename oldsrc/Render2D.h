#pragma once

#include <api.h>

struct AppContext;

// Engine-side 2D renderer behind the texture/sprite handles in EngineAPI. It owns every
// D3D11 object the game draws with, so game.dll never sees the device.
bool Render2D_Init(AppContext& app);
void Render2D_Shutdown();

// Binds and clears the back buffer and sets up the pixel-space projection for the frame.
void Render2D_BeginFrame();

// Releases every texture and sprite still alive and returns how many there were.
// Called when the game is unloaded so a game that forgets to free cannot leak GPU memory.
u32 Render2D_FreeAll();

// EngineAPI implementations
void Render2D_GetScreenSize(i32* outWidth, i32* outHeight);
TextureHandle Render2D_LoadWad3TextureByName(const char* wadPath, const char* textureName);
TextureHandle Render2D_CreateTextureIndexed8(u32 width, u32 height, const u8* indices, const u8* palette, bool transparentMask);
bool Render2D_GetTextureSize(TextureHandle handle, u32* outWidth, u32* outHeight);
void Render2D_DrawTexture(TextureHandle handle, f32 x, f32 y, f32 w, f32 h, Color4f tint);
void Render2D_FreeTexture(TextureHandle handle);
SpriteHandle Render2D_LoadSprite(const char* sprPath);
bool Render2D_GetSpriteInfo(SpriteHandle handle, SpriteInfo* outInfo);
f32 Render2D_GetSpriteFrameInterval(SpriteHandle handle, u32 frame);
void Render2D_DrawSprite(SpriteHandle handle, u32 frame, f32 x, f32 y, f32 w, f32 h, Color4f tint);
void Render2D_FreeSprite(SpriteHandle handle);
