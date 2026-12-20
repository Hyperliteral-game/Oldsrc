#pragma once

#include <api.h>

#include <cstdint>
#include <vector>

// Short-lived things drawn on top of the world: decals (bullet holes, melee marks) and muzzle
// flashes. This file keeps the data and makes the pictures; MapRender.cpp draws them.
//
// Decals are flat quads laid on the surface that was hit. They are not clipped to the surface's
// edges, so a mark near a corner sticks out past it by up to half its size. Flashes are
// camera-facing quads that follow an attachment of a model instance and fade out.

constexpr size_t kMaxDecals = 256; // the oldest is replaced after that
constexpr int kDecalKindCount = 2;
// Segments kept for the next draw; more than this in one frame are dropped. It has to fit the
// effect vertex buffer (6 vertices a segment).
constexpr size_t kMaxDebugLines = 2048;

struct EffectDecal
{
	int kind = DECAL_BULLET_HOLE;
	float position[3] = {};
	float normal[3] = {};
	float size = 4.0f; // edge length in world units
	float roll = 0.0f; // turn about the normal, degrees, so repeated marks do not look stamped
};

// One segment of the game's debug drawing (DrawDebugLine_a): colour 0..1, drawn once
struct EffectDebugLine
{
	float from[3] = {};
	float to[3] = {};
	float color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
};

struct EffectFlash
{
	u32 instance = 0; // StudioModel instance handle
	int attachment = 0;
	float size = 0.0f;
	float roll = 0.0f;
	double start = 0.0;
	double end = 0.0;
};

// Map change: everything goes
void Effects_Clear();
// The clock the effects age by (the renderer's time, seconds); once per frame before drawing
void Effects_SetTime(double now);
// A decal on a surface at position with the surface's unit normal. Ignored for a non-finite
// position, a normal that is not a unit vector, or a size below 0.5.
void Effects_AddDecal(int kind, const float position[3], const float normal[3], float size);
void Effects_AddFlash(u32 instance, int attachment, float size, float seconds);

// Oldest first
const std::vector<EffectDecal>& Effects_GetDecals();
// Flashes still alive at the time Effects_SetTime gave (expired ones are dropped)
const std::vector<EffectFlash>& Effects_GetFlashes();
// 0 at the start of a flash, 1 when it is over
float Effects_FlashAge(const EffectFlash& flash);

// Debug segments, drawn through walls by the next MapRender_Draw and then forgotten, so the game
// queues them every frame it wants them shown. Dropped for non-finite ends or a full queue.
void Effects_AddDebugLine(const float from[3], const float to[3], const float color[4]);
const std::vector<EffectDebugLine>& Effects_GetDebugLines();
void Effects_ClearDebugLines();

// The corners of a decal's quad: four world positions, going round, and the unit axes it was laid with
void Effects_DecalQuad(const EffectDecal& decal, float outCorners[4][3]);

// The picture of a decal kind or of the muzzle flash: size x size RGBA, straight alpha
constexpr int kEffectTextureSize = 64;
void Effects_MakeDecalTexture(int kind, std::vector<uint8_t>& outRgba);
void Effects_MakeFlashTexture(std::vector<uint8_t>& outRgba);
