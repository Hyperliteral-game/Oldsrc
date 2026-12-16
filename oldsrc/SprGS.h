#pragma once

#include "IndexedTexture.h"

#include <cstdint>
#include <vector>

enum class SprType : uint32_t
{
	VpParallelUpright = 0,
	FacingUpright = 1,
	VpParallel = 2,
	Oriented = 3,
	VpParallelOriented = 4
};

enum class SprTexFormat : uint32_t
{
	Normal = 0,
	Additive = 1,
	IndexAlpha = 2,
	AlphaTest = 3
};

enum class SprSyncType : uint32_t
{
	Synchron = 0,
	Random = 1
};

struct SpriteFrameGS
{
	int32_t originX = 0;
	int32_t originY = 0;
	float interval = 0.1f; // Seconds this frame is shown (frame groups; the file stores end times)
	IndexedTexture8 texture;
};

struct SpriteGS
{
	SprType type = SprType::VpParallel;
	SprTexFormat texFormat = SprTexFormat::Normal;
	float boundingRadius = 0.0f;
	uint32_t maxWidth = 0;
	uint32_t maxHeight = 0;
	float beamLength = 0.0f;
	SprSyncType syncType = SprSyncType::Synchron;
	std::vector<SpriteFrameGS> frames;
};

// Parses a whole .spr file held in memory (FS_ReadFile hands over the bytes). Every read is
// bounds checked, so a truncated or corrupt file returns false instead of reading past the end.
bool ParseSprGS(const uint8_t* data, size_t size, SpriteGS& outSprite);

// In SprGSBlend.cpp, so the parser above does not depend on D3D11
struct ID3D11BlendState;
struct ID3D11Device;
bool CreateSprGSBlendState(
	ID3D11Device* device,
	SprTexFormat texFormat,
	ID3D11BlendState** outBlendState);