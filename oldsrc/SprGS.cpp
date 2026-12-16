#include "SprGS.h"

#include <algorithm>
#include <cmath>
#include <cstring>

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

	// Sequential reads from the file's bytes; every read is bounds checked
	struct ByteReader
	{
		const uint8_t* data;
		size_t size;
		size_t pos;
	};

	bool ReadExact(ByteReader& reader, void* dst, size_t bytes)
	{
		if (bytes == 0)
		{
			return true;
		}
		if (reader.pos > reader.size || bytes > reader.size - reader.pos)
		{
			return false;
		}
		std::memcpy(dst, reader.data + reader.pos, bytes);
		reader.pos += bytes;
		return true;
	}

	size_t Remaining(const ByteReader& reader)
	{
		return reader.pos < reader.size ? reader.size - reader.pos : 0;
	}

	// The smallest a frame can be in the file: its header and one pixel
	constexpr size_t kMinFrameBytes = sizeof(SprFrameHeader) + 1;

	bool ParseSingleFrame(
		ByteReader& reader,
		const uint8_t palette[256 * 3],
		bool useAlphaTestMask,
		bool useIndexAlpha,
		float interval,
		SpriteFrameGS& outFrame)
	{
		SprFrameHeader fh = {};
		if (!ReadExact(reader, &fh, sizeof(fh)))
		{
			return false;
		}
		if (fh.width == 0 || fh.height == 0 || fh.width > 4096u || fh.height > 4096u)
		{
			return false;
		}

		const size_t pixelCount = static_cast<size_t>(fh.width) * static_cast<size_t>(fh.height);
		// Checked before allocating: a corrupt header would otherwise cost up to 16 MB per frame
		if (pixelCount > Remaining(reader))
		{
			return false;
		}
		std::vector<uint8_t> indices(pixelCount);
		if (!ReadExact(reader, indices.data(), pixelCount))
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

bool ParseSprGS(const uint8_t* data, size_t size, SpriteGS& outSprite)
{
	if (!data || size < sizeof(SprHeader) + sizeof(uint16_t))
	{
		return false;
	}

	ByteReader reader = { data, size, 0 };
	SprHeader header = {};
	if (!ReadExact(reader, &header, sizeof(header)))
	{
		return false;
	}

	if (std::memcmp(header.magic, "IDSP", 4) != 0 || header.version != 2u || header.numFrames == 0)
	{
		return false;
	}

	uint16_t paletteSize = 0;
	if (!ReadExact(reader, &paletteSize, sizeof(paletteSize)))
	{
		return false;
	}
	if (paletteSize == 0 || paletteSize > 256u)
	{
		return false;
	}

	uint8_t palette[256 * 3] = {};
	const size_t paletteBytes = static_cast<size_t>(paletteSize) * 3u;
	if (!ReadExact(reader, palette, paletteBytes))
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
	// Counts come from the file: never reserve more frames than the remaining bytes can hold,
	// or a corrupt count (up to 4 billion) throws bad_alloc out of the loader
	result.frames.reserve(std::min<size_t>(header.numFrames, Remaining(reader) / (sizeof(uint32_t) + kMinFrameBytes)));

	for (uint32_t i = 0; i < header.numFrames; ++i)
	{
		uint32_t frameType = 0;
		if (!ReadExact(reader, &frameType, sizeof(frameType)))
		{
			return false;
		}

		if (frameType == 0u) // Single frame
		{
			SpriteFrameGS frame;
			if (!ParseSingleFrame(reader, palette, useAlphaTestMask, useIndexAlpha, 0.1f, frame))
			{
				return false;
			}
			result.frames.push_back(std::move(frame));
		}
		else if (frameType == 1u) // Frame group
		{
			SprGroupHeader group = {};
			if (!ReadExact(reader, &group, sizeof(group)) || group.numFrames == 0 ||
				group.numFrames > Remaining(reader) / (sizeof(float) + kMinFrameBytes))
			{
				return false;
			}

			std::vector<float> intervals(group.numFrames, 0.1f);
			if (!ReadExact(reader, intervals.data(), sizeof(float) * group.numFrames))
			{
				return false;
			}

			// The file stores when each frame ends, counted from the start of the group
			// (0.15, 0.30, 0.45 ...); frames keep how long they are shown. A time that does not
			// move forward is invalid (GoldSrc refuses it), so that frame gets the default.
			float groupTime = 0.0f;
			for (uint32_t g = 0; g < group.numFrames; ++g)
			{
				const float endTime = intervals[g];
				const float duration = endTime - groupTime;
				const bool valid = std::isfinite(endTime) && duration > 0.0f;
				if (valid)
				{
					groupTime = endTime;
				}

				SpriteFrameGS frame;
				if (!ParseSingleFrame(reader, palette, useAlphaTestMask, useIndexAlpha, valid ? duration : 0.1f, frame))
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
