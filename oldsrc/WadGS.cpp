#include "WadGS.h"
#include "FileSystem.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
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

bool LoadWad3TextureByName(
	const char* wadPath,
	const char* textureName,
	IndexedTexture8& outTexture)
{
	if (!wadPath || !textureName || textureName[0] == '\0')
	{
		return false;
	}

	// Relative paths are looked up in the game folders, see FileSystem.h
	const std::filesystem::path fullPath = FS_FindFile(wadPath);
	if (fullPath.empty())
	{
		return false;
	}

	std::ifstream file(fullPath, std::ios::binary | std::ios::ate);
	if (!file)
	{
		return false;
	}

	const std::streamsize fileSizeSigned = file.tellg();
	if (fileSizeSigned < static_cast<std::streamsize>(sizeof(Wad3Header)))
	{
		return false;
	}
	const size_t fileSize = static_cast<size_t>(fileSizeSigned);

	file.seekg(0, std::ios::beg);
	Wad3Header header = {};
	if (!file.read(reinterpret_cast<char*>(&header), sizeof(header)))
	{
		return false;
	}

	if (std::memcmp(header.magic, "WAD3", 4) != 0 || header.numLumps == 0)
	{
		return false;
	}

	const size_t dirBytes = static_cast<size_t>(header.numLumps) * sizeof(Wad3LumpEntry);
	if (static_cast<size_t>(header.dirOffset) > fileSize || dirBytes > fileSize - static_cast<size_t>(header.dirOffset))
	{
		return false;
	}

	std::vector<Wad3LumpEntry> dir(header.numLumps);
	file.seekg(static_cast<std::streamoff>(header.dirOffset), std::ios::beg);
	if (!file.read(reinterpret_cast<char*>(dir.data()), static_cast<std::streamsize>(dirBytes)))
	{
		return false;
	}

	const Wad3LumpEntry* matched = nullptr;
	for (const auto& entry : dir)
	{
		if (entry.type == 0x43u && entry.compression == 0u && EqualsIgnoreCaseAscii(entry.name, textureName, 16))
		{
			matched = &entry;
			break;
		}
	}

	if (!matched || matched->diskSize < sizeof(MipTexHeader))
	{
		return false;
	}

	if (static_cast<size_t>(matched->offset) > fileSize ||
		static_cast<size_t>(matched->diskSize) > fileSize - static_cast<size_t>(matched->offset))
	{
		return false;
	}

	std::vector<uint8_t> lumpData(matched->diskSize);
	file.seekg(static_cast<std::streamoff>(matched->offset), std::ios::beg);
	if (!file.read(reinterpret_cast<char*>(lumpData.data()), static_cast<std::streamsize>(lumpData.size())))
	{
		return false;
	}

	MipTexHeader mip = {};
	std::memcpy(&mip, lumpData.data(), sizeof(MipTexHeader));

	if (mip.width == 0 || mip.height == 0 || mip.mipOffsets[0] == 0)
	{
		return false;
	}

	const size_t pixelCount = static_cast<size_t>(mip.width) * mip.height;
	const size_t mip0Offset = static_cast<size_t>(mip.mipOffsets[0]);
	if (mip0Offset > lumpData.size() || pixelCount > lumpData.size() - mip0Offset)
	{
		return false;
	}

	const size_t mip3Offset = static_cast<size_t>(mip.mipOffsets[3]);
	const size_t mip3Size = std::max<size_t>(1, pixelCount / 64u);
	if (mip3Offset > lumpData.size() || mip3Size > lumpData.size() - mip3Offset)
	{
		return false;
	}

	const size_t palCountOffset = mip3Offset + mip3Size;
	if (palCountOffset + sizeof(uint16_t) > lumpData.size())
	{
		return false;
	}

	uint16_t paletteCount = 0;
	std::memcpy(&paletteCount, lumpData.data() + palCountOffset, sizeof(uint16_t));

	const size_t palDataOffset = palCountOffset + sizeof(uint16_t);
	const size_t palBytes = static_cast<size_t>(paletteCount) * 3u;
	if (paletteCount == 0 || paletteCount > 256 || palBytes > lumpData.size() - palDataOffset)
	{
		return false;
	}

	outTexture.width = mip.width;
	outTexture.height = mip.height;
	outTexture.transparentMask = (mip.name[0] == '{') || (textureName[0] == '{');
	outTexture.indices.assign(lumpData.begin() + mip0Offset, lumpData.begin() + mip0Offset + pixelCount);
	outTexture.mipIndices.clear();

	uint32_t mipW = mip.width;
	uint32_t mipH = mip.height;
	for (int m = 1; m < 4; ++m)
	{
		mipW = std::max<uint32_t>(1u, mipW >> 1);
		mipH = std::max<uint32_t>(1u, mipH >> 1);
		const size_t mipPixels = static_cast<size_t>(mipW) * mipH;
		const size_t mipOffset = static_cast<size_t>(mip.mipOffsets[m]);
		if (mip.mipOffsets[m] == 0 || mipOffset > lumpData.size() || mipPixels > lumpData.size() - mipOffset)
		{
			return false;
		}
		outTexture.mipIndices.emplace_back(lumpData.begin() + mipOffset, lumpData.begin() + mipOffset + mipPixels);
	}

	std::memset(outTexture.palette, 0, sizeof(outTexture.palette));
	std::memcpy(outTexture.palette, lumpData.data() + palDataOffset, palBytes);

	return true;
}