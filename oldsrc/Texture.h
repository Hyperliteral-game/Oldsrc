#pragma once

#include "IndexedTexture.h"

#include <cstdint>
#include <vector>
#include <d3d11.h>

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