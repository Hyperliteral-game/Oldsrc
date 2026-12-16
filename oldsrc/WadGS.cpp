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

std::string Wad3_LumpKey(const char* name)
{
	std::string key;
	for (size_t i = 0; i < 16 && name[i] != '\0'; ++i)
	{
		const char c = name[i];
		key += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
	}
	return key;
}

bool Wad3_ReadDirectory(const Wad3ReadFunc& read, size_t fileSize, Wad3LumpIndex& outIndex, uint32_t& outTextureCount)
{
	outIndex.clear();
	outTextureCount = 0;

	std::vector<uint8_t> header;
	uint32_t numLumps = 0;
	uint32_t dirOffset = 0;
	if (fileSize < WAD3_HEADER_SIZE || !read(0, WAD3_HEADER_SIZE, header) ||
		!Wad3_ParseHeader(header.data(), header.size(), fileSize, numLumps, dirOffset))
	{
		return false;
	}

	// Wad3_ParseHeader checked that the directory fits in the file
	std::vector<uint8_t> directory;
	std::vector<Wad3Lump> lumps;
	if (!read(dirOffset, static_cast<size_t>(numLumps) * WAD3_LUMP_ENTRY_SIZE, directory) ||
		!Wad3_ParseDirectory(directory.data(), directory.size(), numLumps, lumps))
	{
		return false;
	}

	outIndex.reserve(lumps.size());
	for (const Wad3Lump& lump : lumps)
	{
		const bool isTexture = Wad3_IsTextureLump(lump, fileSize);
		auto [it, inserted] = outIndex.emplace(Wad3_LumpKey(lump.name), lump);
		if (!inserted && isTexture && !Wad3_IsTextureLump(it->second, fileSize))
		{
			it->second = lump;
		}
		if (isTexture)
		{
			++outTextureCount;
		}
	}
	return true;
}

bool Wad3_ReadTexture(
	const Wad3ReadFunc& read,
	size_t fileSize,
	const Wad3LumpIndex& index,
	const char* textureName,
	IndexedTexture8& outTexture)
{
	if (!textureName || textureName[0] == '\0')
	{
		return false;
	}
	const auto it = index.find(Wad3_LumpKey(textureName));
	if (it == index.end() || !Wad3_IsTextureLump(it->second, fileSize))
	{
		return false;
	}

	std::vector<uint8_t> data;
	return read(it->second.offset, it->second.diskSize, data) &&
		Wad3_ParseMipTex(data.data(), data.size(), textureName, outTexture);
}

bool Wad3_LoadTextureFromMemory(
	const uint8_t* data,
	size_t size,
	const char* textureName,
	IndexedTexture8& outTexture)
{
	if (!data)
	{
		return false;
	}

	// Each read gets a buffer of exactly the requested size, as from a file, so a parser that
	// reads past what it asked for is caught by AddressSanitizer in the fuzz test
	const Wad3ReadFunc read = [data, size](size_t offset, size_t count, std::vector<uint8_t>& out)
		{
			if (offset > size || count > size - offset)
			{
				return false;
			}
			out.assign(data + offset, data + offset + count);
			return true;
		};

	Wad3LumpIndex index;
	uint32_t textureCount = 0;
	return Wad3_ReadDirectory(read, size, index, textureCount) &&
		Wad3_ReadTexture(read, size, index, textureName, outTexture);
}
