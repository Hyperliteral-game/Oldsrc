#pragma once

#include <cstdint>
#include <vector>
#include <d3d11.h>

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

bool CreateTexture2DFromRGBA8(
	ID3D11Device* device,
	uint32_t width,
	uint32_t height,
	const uint8_t* rgbaPixels,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv);

bool CreateTexture2DFromIndexed8(
	ID3D11Device* device,
	const IndexedTexture8& src,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv);

bool CreateTexture2DWithMipsFromRGBA8(
	ID3D11Device* device,
	uint32_t width,
	uint32_t height,
	const std::vector<std::vector<uint8_t>>& rgbaMips,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv);

bool CreateTexture2DWithMipsFromIndexed8(
	ID3D11Device* device,
	const IndexedTexture8& src,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv);