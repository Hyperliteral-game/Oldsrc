#include "WadGS.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
#pragma pack(push, 1)
	struct Wad3Header
	{
		char magic[4];
		uint32_t numLumps;
		uint32_t dirOffset;
	};

	struct Wad3LumpEntry
	{
		uint32_t offset;
		uint32_t diskSize;
		uint32_t size;
		uint8_t type;
		uint8_t compression;
		uint16_t pad;
		char name[16];
	};

	struct MipTexHeader
	{
		char name[16];
		uint32_t width;
		uint32_t height;
		uint32_t mipOffsets[4];
	};
#pragma pack(pop)

	bool EqualsIgnoreCaseAscii(const char* a, const char* b, size_t maxLen)
	{
		for (size_t i = 0; i < maxLen; ++i)
		{
			const char ca = a[i];
			const char cb = b[i];
			if (ca == '\0' && cb == '\0') return true;
			if (ca == '\0' || cb == '\0') return false;
			const char la = (ca >= 'A' && ca <= 'Z') ? static_cast<char>(ca + ('a' - 'A')) : ca;
			const char lb = (cb >= 'A' && cb <= 'Z') ? static_cast<char>(cb + ('a' - 'A')) : cb;
			if (la != lb) return false;
		}
		return true;
	}
}

bool Wad3_ParseHeader(
	const uint8_t* data,
	size_t size,
	size_t fileSize,
	uint32_t& outNumLumps,
	uint32_t& outDirOffset)
{
	if (!data || size < sizeof(Wad3Header) || fileSize < sizeof(Wad3Header))
	{
		return false;
	}

	Wad3Header header = {};
	std::memcpy(&header, data, sizeof(header));
	if (std::memcmp(header.magic, "WAD3", 4) != 0 || header.numLumps == 0)
	{
		return false;
	}

	const size_t dirBytes = static_cast<size_t>(header.numLumps) * sizeof(Wad3LumpEntry);
	if (static_cast<size_t>(header.dirOffset) > fileSize || dirBytes > fileSize - static_cast<size_t>(header.dirOffset))
	{
		return false;
	}

	outNumLumps = header.numLumps;
	outDirOffset = header.dirOffset;
	return true;
}

bool Wad3_ParseDirectory(
	const uint8_t* data,
	size_t size,
	uint32_t numLumps,
	std::vector<Wad3Lump>& outLumps)
{
	outLumps.clear();
	if (!data || static_cast<size_t>(numLumps) > size / sizeof(Wad3LumpEntry))
	{
		return false;
	}

	outLumps.resize(numLumps);
	for (uint32_t i = 0; i < numLumps; ++i)
	{
		Wad3LumpEntry entry = {};
		std::memcpy(&entry, data + static_cast<size_t>(i) * sizeof(Wad3LumpEntry), sizeof(entry));
		Wad3Lump& lump = outLumps[i];
		lump.offset = entry.offset;
		lump.diskSize = entry.diskSize;
		lump.size = entry.size;
		lump.type = entry.type;
		lump.compression = entry.compression;
		// The name field is only null-terminated when shorter than 16 characters
		std::memcpy(lump.name, entry.name, sizeof(entry.name));
		lump.name[sizeof(entry.name)] = '\0';
	}
	return true;
}

bool Wad3_IsTextureLump(const Wad3Lump& lump, size_t fileSize)
{
	return lump.type == WAD3_TYPE_MIPTEX && lump.compression == 0u &&
		lump.diskSize >= sizeof(MipTexHeader) &&
		static_cast<size_t>(lump.offset) <= fileSize &&
		static_cast<size_t>(lump.diskSize) <= fileSize - static_cast<size_t>(lump.offset);
}

bool Wad3_ParseMipTex(
	const uint8_t* data,
	size_t size,
	const char* textureName,
	IndexedTexture8& outTexture)
{
	if (!data || !textureName || size < sizeof(MipTexHeader))
	{
		return false;
	}

	MipTexHeader mip = {};
	std::memcpy(&mip, data, sizeof(MipTexHeader));

	if (mip.width == 0 || mip.height == 0 || mip.mipOffsets[0] == 0)
	{
		return false;
	}

	const size_t pixelCount = static_cast<size_t>(mip.width) * mip.height;
	const size_t mip0Offset = static_cast<size_t>(mip.mipOffsets[0]);
	if (mip0Offset > size || pixelCount > size - mip0Offset)
	{
		return false;
	}

	// The palette follows mip 3, which is (w/8) x (h/8) like in the mip loop below; pixelCount/64
	// is only the same when both sizes are multiples of 8
	const size_t mip3Offset = static_cast<size_t>(mip.mipOffsets[3]);
	const size_t mip3Size = static_cast<size_t>(std::max<uint32_t>(1u, mip.width >> 3)) * std::max<uint32_t>(1u, mip.height >> 3);
	if (mip3Offset > size || mip3Size > size - mip3Offset)
	{
		return false;
	}

	const size_t palCountOffset = mip3Offset + mip3Size;
	if (palCountOffset + sizeof(uint16_t) > size)
	{
		return false;
	}

	uint16_t paletteCount = 0;
	std::memcpy(&paletteCount, data + palCountOffset, sizeof(uint16_t));

	const size_t palDataOffset = palCountOffset + sizeof(uint16_t);
	const size_t palBytes = static_cast<size_t>(paletteCount) * 3u;
	if (paletteCount == 0 || paletteCount > 256 || palBytes > size - palDataOffset)
	{
		return false;
	}

	outTexture.width = mip.width;
	outTexture.height = mip.height;
	outTexture.transparentMask = (mip.name[0] == '{') || (textureName[0] == '{');
	outTexture.indices.assign(data + mip0Offset, data + mip0Offset + pixelCount);
	outTexture.mipIndices.clear();

	uint32_t mipW = mip.width;
	uint32_t mipH = mip.height;
	for (int m = 1; m < 4; ++m)
	{
		mipW = std::max<uint32_t>(1u, mipW >> 1);
		mipH = std::max<uint32_t>(1u, mipH >> 1);
		const size_t mipPixels = static_cast<size_t>(mipW) * mipH;
		const size_t mipOffset = static_cast<size_t>(mip.mipOffsets[m]);
		if (mip.mipOffsets[m] == 0 || mipOffset > size || mipPixels > size - mipOffset)
		{
			return false;
		}
		outTexture.mipIndices.emplace_back(data + mipOffset, data + mipOffset + mipPixels);
	}

	std::memset(outTexture.palette, 0, sizeof(outTexture.palette));
	std::memcpy(outTexture.palette, data + palDataOffset, palBytes);

	return true;
}

bool Wad3_LoadTextureFromMemory(
	const uint8_t* data,
	size_t size,
	const char* textureName,
	IndexedTexture8& outTexture)
{
	if (!textureName || textureName[0] == '\0')
	{
		return false;
	}

	uint32_t numLumps = 0;
	uint32_t dirOffset = 0;
	if (!Wad3_ParseHeader(data, size, size, numLumps, dirOffset))
	{
		return false;
	}

	std::vector<Wad3Lump> lumps;
	if (!Wad3_ParseDirectory(data + dirOffset, size - dirOffset, numLumps, lumps))
	{
		return false;
	}

	for (const Wad3Lump& lump : lumps)
	{
		if (lump.type == WAD3_TYPE_MIPTEX && lump.compression == 0u && EqualsIgnoreCaseAscii(lump.name, textureName, 16))
		{
			// Like the engine, only the first lump with the name counts
			return Wad3_IsTextureLump(lump, size) &&
				Wad3_ParseMipTex(data + lump.offset, lump.diskSize, textureName, outTexture);
		}
	}
	return false;
}
