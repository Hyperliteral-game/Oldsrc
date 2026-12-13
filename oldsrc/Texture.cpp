#include "Texture.h"

#include <algorithm>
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

bool CreateTexture2DFromRGBA8(
	ID3D11Device* device,
	uint32_t width,
	uint32_t height,
	const uint8_t* rgbaPixels,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv)
{
	if (!device || !rgbaPixels || !outTexture || !outSrv || width == 0 || height == 0)
	{
		return false;
	}

	*outTexture = nullptr;
	*outSrv = nullptr;

	D3D11_TEXTURE2D_DESC desc = {};
	desc.Width = width;
	desc.Height = height;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	D3D11_SUBRESOURCE_DATA initData = {};
	initData.pSysMem = rgbaPixels;
	initData.SysMemPitch = width * 4u;

	HRESULT hr = device->CreateTexture2D(&desc, &initData, outTexture);
	if (FAILED(hr) || !*outTexture)
	{
		if (*outTexture) { (*outTexture)->Release(); *outTexture = nullptr; }
		return false;
	}

	hr = device->CreateShaderResourceView(*outTexture, nullptr, outSrv);
	if (FAILED(hr) || !*outSrv)
	{
		(*outTexture)->Release();
		*outTexture = nullptr;
		*outSrv = nullptr;
		return false;
	}

	return true;
}

bool CreateTexture2DFromIndexed8(
	ID3D11Device* device,
	const IndexedTexture8& src,
	ID3D11Texture2D** outTexture,
	ID3D11ShaderResourceView** outSrv)
{
	if (src.width == 0 || src.height == 0 || src.indices.size() < static_cast<size_t>(src.width) * src.height)
	{
		return false;
	}

	const size_t pixelCount = static_cast<size_t>(src.width) * src.height;
	std::vector<uint8_t> rgba(pixelCount * 4u);

	for (size_t i = 0; i < pixelCount; ++i)
	{
		const uint8_t idx = src.indices[i];
		const size_t palOffset = static_cast<size_t>(idx) * 3u;
		const size_t outOffset = i * 4u;

		rgba[outOffset + 0] = src.palette[palOffset + 0];
		rgba[outOffset + 1] = src.palette[palOffset + 1];
		rgba[outOffset + 2] = src.palette[palOffset + 2];
		rgba[outOffset + 3] = (src.transparentMask && idx == 255u) ? 0u : 255u;
	}

	return CreateTexture2DFromRGBA8(device, src.width, src.height, rgba.data(), outTexture, outSrv);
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

	std::ifstream file(wadPath, std::ios::binary | std::ios::ate);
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
	std::memset(outTexture.palette, 0, sizeof(outTexture.palette));
	std::memcpy(outTexture.palette, lumpData.data() + palDataOffset, palBytes);

	return true;
}

bool LoadFirstWad3Texture(
	const char* wadPath,
	IndexedTexture8& outTexture)
{
	if (!wadPath)
	{
		return false;
	}

	std::ifstream file(wadPath, std::ios::binary | std::ios::ate);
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
	if (!file.read(reinterpret_cast<char*>(&header), sizeof(header)) ||
		std::memcmp(header.magic, "WAD3", 4) != 0 ||
		header.numLumps == 0)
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

	for (const auto& entry : dir)
	{
		if (entry.type == 0x43u && entry.compression == 0u && entry.name[0] != '\0')
		{
			char nameBuf[17] = {};
			std::memcpy(nameBuf, entry.name, 16);
			return LoadWad3TextureByName(wadPath, nameBuf, outTexture);
		}
	}

	return false;
}