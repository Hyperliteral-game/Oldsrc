#pragma once

// Kept apart from Texture.h so the WAD/SPR parsers (and the parser test) build without D3D11
#include <cstdint>
#include <vector>

struct IndexedTexture8
{
	uint32_t width = 0;
	uint32_t height = 0;
	bool transparentMask = false; // True for '{'-prefixed GoldSrc textures (index 255 = alpha 0)
	bool indexAlpha = false; // True for IndexAlpha sprites: colour = palette[255], alpha = index
	std::vector<uint8_t> indices; // width * height bytes (mip 0)
	uint8_t palette[256 * 3] = {}; // 256 RGB triplets
	std::vector<std::vector<uint8_t>> mipIndices; // Optional mips 1..3 (half, quarter, eighth)
};
