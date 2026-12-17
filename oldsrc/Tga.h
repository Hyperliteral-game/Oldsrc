#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Truevision TGA decoding on bytes in memory, kept free of D3D11 and file access so the parser
// test can feed it any buffer. GoldSrc ships its skyboxes as TGAs (gfx/env/<name><side>.tga).

// Images larger than this on either side are refused: skies are 256 or 512 texels, and the limit
// keeps a corrupt header from asking for gigabytes
constexpr uint32_t TGA_MAX_SIZE = 4096;

struct TgaImage
{
	uint32_t width = 0;
	uint32_t height = 0;
	std::vector<uint8_t> rgba; // width * height * 4 bytes, top row first
};

// Decodes true colour images, uncompressed (type 2) or run-length encoded (type 10), with 24 or
// 32 bits per pixel, stored bottom-up or top-down (and left-to-right or right-to-left).
// 24-bit images, and 32-bit ones whose header declares no alpha bits, get alpha 255.
// False for any other kind of TGA and for truncated or inconsistent data.
bool Tga_Decode(const uint8_t* data, size_t size, TgaImage& out);
