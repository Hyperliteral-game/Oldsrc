#include "SprGS.h"

#include <cstring>
#include <fstream>

namespace
{
#pragma pack(push, 1)
	struct SprHeader
	{
		char magic[4];         // "IDSP"
		uint32_t version;      // 2 for GoldSrc
		uint32_t type;         // SprType
		uint32_t texFormat;    // SprTexFormat
		float boundingRadius;
		uint32_t maxWidth;
		uint32_t maxHeight;
		uint32_t numFrames;
		float beamLength;
		uint32_t syncType;     // SprSyncType
	};

	struct SprFrameHeader
	{
		int32_t origin[2];
		uint32_t width;
		uint32_t height;
	};

	struct SprGroupHeader
	{
		uint32_t numFrames;
	};
#pragma pack(pop)

	bool ReadExact(std::ifstream& file, void* dst, size_t bytes, size_t fileSize)
	{
		if (bytes == 0)
		{
			return true;
		}
		const std::streampos cur = file.tellg();
		if (cur < 0)
		{
			return false;
		}
		const size_t pos = static_cast<size_t>(cur);
		if (pos > fileSize || bytes > fileSize - pos)
		{
			return false;
		}
		return static_cast<bool>(file.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(bytes)));
	}

	bool ParseSingleFrame(
		std::ifstream& file,
		size_t fileSize,
		const uint8_t palette[256 * 3],
		bool useAlphaTestMask,
		bool useIndexAlpha,
		float interval,
		SpriteFrameGS& outFrame)
	{
		SprFrameHeader fh = {};
		if (!ReadExact(file, &fh, sizeof(fh), fileSize))
		{
			return false;
		}
		if (fh.width == 0 || fh.height == 0 || fh.width > 4096u || fh.height > 4096u)
		{
			return false;
		}

		const size_t pixelCount = static_cast<size_t>(fh.width) * static_cast<size_t>(fh.height);
		std::vector<uint8_t> indices(pixelCount);
		if (!ReadExact(file, indices.data(), pixelCount, fileSize))
		{
			return false;
		}

		outFrame.originX = fh.origin[0];
		outFrame.originY = fh.origin[1];
		outFrame.interval = interval;
		outFrame.texture.width = fh.width;
		outFrame.texture.height = fh.height;
		outFrame.texture.transparentMask = useAlphaTestMask;
		outFrame.texture.indexAlpha = useIndexAlpha;
		outFrame.texture.indices = std::move(indices);
		outFrame.texture.mipIndices.clear();
		std::memcpy(outFrame.texture.palette, palette, sizeof(outFrame.texture.palette));
		return true;
	}
}

bool LoadSprGSFromFile(const char* sprPath, SpriteGS& outSprite)
{
	if (!sprPath || sprPath[0] == '\0')
	{
		return false;
	}

	std::ifstream file(sprPath, std::ios::binary | std::ios::ate);
	if (!file)
	{
		return false;
	}

	const std::streamsize fileSizeSigned = file.tellg();
	if (fileSizeSigned < static_cast<std::streamsize>(sizeof(SprHeader) + sizeof(uint16_t)))
	{
		return false;
	}
	const size_t fileSize = static_cast<size_t>(fileSizeSigned);

	file.seekg(0, std::ios::beg);
	SprHeader header = {};
	if (!ReadExact(file, &header, sizeof(header), fileSize))
	{
		return false;
	}

	if (std::memcmp(header.magic, "IDSP", 4) != 0 || header.version != 2u || header.numFrames == 0)
	{
		return false;
	}

	uint16_t paletteSize = 0;
	if (!ReadExact(file, &paletteSize, sizeof(paletteSize), fileSize))
	{
		return false;
	}
	if (paletteSize == 0 || paletteSize > 256u)
	{
		return false;
	}

	uint8_t palette[256 * 3] = {};
	const size_t paletteBytes = static_cast<size_t>(paletteSize) * 3u;
	if (!ReadExact(file, palette, paletteBytes, fileSize))
	{
		return false;
	}

	const bool useAlphaTestMask = (static_cast<SprTexFormat>(header.texFormat) == SprTexFormat::AlphaTest);
	const bool useIndexAlpha = (static_cast<SprTexFormat>(header.texFormat) == SprTexFormat::IndexAlpha);

	SpriteGS result;
	result.type = static_cast<SprType>(header.type);
	result.texFormat = static_cast<SprTexFormat>(header.texFormat);
	result.boundingRadius = header.boundingRadius;
	result.maxWidth = header.maxWidth;
	result.maxHeight = header.maxHeight;
	result.beamLength = header.beamLength;
	result.syncType = static_cast<SprSyncType>(header.syncType);
	result.frames.reserve(header.numFrames);

	for (uint32_t i = 0; i < header.numFrames; ++i)
	{
		uint32_t frameType = 0;
		if (!ReadExact(file, &frameType, sizeof(frameType), fileSize))
		{
			return false;
		}

		if (frameType == 0u) // Single frame
		{
			SpriteFrameGS frame;
			if (!ParseSingleFrame(file, fileSize, palette, useAlphaTestMask, useIndexAlpha, 0.1f, frame))
			{
				return false;
			}
			result.frames.push_back(std::move(frame));
		}
		else if (frameType == 1u) // Frame group
		{
			SprGroupHeader group = {};
			if (!ReadExact(file, &group, sizeof(group), fileSize) || group.numFrames == 0)
			{
				return false;
			}

			std::vector<float> intervals(group.numFrames, 0.1f);
			if (!ReadExact(file, intervals.data(), sizeof(float) * group.numFrames, fileSize))
			{
				return false;
			}

			for (uint32_t g = 0; g < group.numFrames; ++g)
			{
				SpriteFrameGS frame;
				if (!ParseSingleFrame(file, fileSize, palette, useAlphaTestMask, useIndexAlpha, intervals[g], frame))
				{
					return false;
				}
				result.frames.push_back(std::move(frame));
			}
		}
		else
		{
			return false;
		}
	}

	outSprite = std::move(result);
	return true;
}

bool LoadSprGSFromFile(const std::string& sprPath, SpriteGS& outSprite)
{
	return LoadSprGSFromFile(sprPath.c_str(), outSprite);
}

bool CreateSprGSBlendState(
	ID3D11Device* device,
	SprTexFormat texFormat,
	ID3D11BlendState** outBlendState)
{
	if (!device || !outBlendState)
	{
		return false;
	}

	*outBlendState = nullptr;

	D3D11_BLEND_DESC desc = {};
	desc.AlphaToCoverageEnable = FALSE;
	desc.IndependentBlendEnable = FALSE;

	D3D11_RENDER_TARGET_BLEND_DESC& rt = desc.RenderTarget[0];
	rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	switch (texFormat)
	{
	case SprTexFormat::Additive:
		// src * 1 + dst: GoldSrc adds the full palette colour, alpha plays no part (black adds nothing)
		rt.BlendEnable = TRUE;
		rt.SrcBlend = D3D11_BLEND_ONE;
		rt.DestBlend = D3D11_BLEND_ONE;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_ONE;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;

	case SprTexFormat::IndexAlpha:
		// Alpha is the palette index (see ExpandIndexedMipToRGBA), blended over the background
		rt.BlendEnable = TRUE;
		rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
		rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;

	case SprTexFormat::AlphaTest:
		// Binary cutout (alpha = 0 for index 255, 255 otherwise): the pixel shader discards the
		// holes, the rest is written opaque
		rt.BlendEnable = FALSE;
		rt.SrcBlend = D3D11_BLEND_ONE;
		rt.DestBlend = D3D11_BLEND_ZERO;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_ZERO;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;

	case SprTexFormat::Normal:
	default:
		rt.BlendEnable = FALSE;
		rt.SrcBlend = D3D11_BLEND_ONE;
		rt.DestBlend = D3D11_BLEND_ZERO;
		rt.BlendOp = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;
		rt.DestBlendAlpha = D3D11_BLEND_ZERO;
		rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		break;
	}

	const HRESULT hr = device->CreateBlendState(&desc, outBlendState);
	if (FAILED(hr) || !*outBlendState)
	{
		if (*outBlendState)
		{
			(*outBlendState)->Release();
			*outBlendState = nullptr;
		}
		return false;
	}

	return true;
}