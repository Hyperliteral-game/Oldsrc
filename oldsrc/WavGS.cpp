#include "WavGS.h"

#include <cstring>

namespace
{
	uint16_t ReadU16(const uint8_t* p)
	{
		return static_cast<uint16_t>(p[0] | (p[1] << 8));
	}

	uint32_t ReadU32(const uint8_t* p)
	{
		return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
			(static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
	}

	struct Chunk
	{
		const uint8_t* data = nullptr;
		size_t size = 0;
	};

	// Walks the sub-chunks of [begin, end) and returns the first with this id. Chunks are padded
	// to an even size. A chunk that claims more bytes than are left is cut to what is there, so a
	// file truncated in its last chunk (usually "data") still plays what it has.
	bool FindChunk(const uint8_t* begin, const uint8_t* end, const char id[4], Chunk& outChunk)
	{
		const uint8_t* p = begin;
		while (end - p >= 8)
		{
			const uint32_t chunkSize = ReadU32(p + 4);
			const size_t available = static_cast<size_t>(end - p) - 8u;
			const size_t size = chunkSize < available ? chunkSize : available;
			if (std::memcmp(p, id, 4) == 0)
			{
				outChunk.data = p + 8;
				outChunk.size = size;
				return true;
			}
			const size_t step = 8u + size + (size & 1u);
			if (step > static_cast<size_t>(end - p))
			{
				break;
			}
			p += step;
		}
		return false;
	}

	// Length of the "mark" labelled region (LIST adtl ltxt) for cue point cueId, 0 if none
	uint32_t FindMarkLength(const uint8_t* begin, const uint8_t* end, uint32_t cueId)
	{
		const uint8_t* p = begin;
		while (end - p >= 8)
		{
			const uint32_t chunkSize = ReadU32(p + 4);
			const size_t available = static_cast<size_t>(end - p) - 8u;
			const size_t size = chunkSize < available ? chunkSize : available;
			if (std::memcmp(p, "LIST", 4) == 0 && size >= 4 && std::memcmp(p + 8, "adtl", 4) == 0)
			{
				const uint8_t* list = p + 12;
				const uint8_t* listEnd = p + 8 + size;
				Chunk label;
				while (list < listEnd && FindChunk(list, listEnd, "ltxt", label))
				{
					// cue id, sample length, purpose id, then country/language/dialect/code page
					if (label.size >= 12 && ReadU32(label.data) == cueId && std::memcmp(label.data + 8, "mark", 4) == 0)
					{
						return ReadU32(label.data + 4);
					}
					// Checked before stepping: the pad byte of an odd-sized last label would put the
					// pointer past the end of the buffer
					const size_t labelStep = label.size + (label.size & 1u);
					if (labelStep >= static_cast<size_t>(listEnd - label.data))
					{
						break;
					}
					list = label.data + labelStep;
				}
			}
			const size_t step = 8u + size + (size & 1u);
			if (step > static_cast<size_t>(end - p))
			{
				break;
			}
			p += step;
		}
		return 0;
	}
}

bool ParseWavGS(const uint8_t* data, size_t size, WavSound& outSound)
{
	outSound = WavSound{};
	if (!data || size < 12 || std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0)
	{
		return false;
	}
	const uint8_t* begin = data + 12;
	const uint8_t* end = data + size;

	Chunk fmt;
	if (!FindChunk(begin, end, "fmt ", fmt) || fmt.size < 16)
	{
		return false;
	}
	const uint16_t formatTag = ReadU16(fmt.data);
	const uint16_t channels = ReadU16(fmt.data + 2);
	const uint32_t sampleRate = ReadU32(fmt.data + 4);
	const uint16_t blockAlign = ReadU16(fmt.data + 12);
	const uint16_t bits = ReadU16(fmt.data + 14);
	// 1 = PCM. GoldSrc never played compressed formats (its ADPCM files are converted by tools).
	if (formatTag != 1 || (channels != 1 && channels != 2) || (bits != 8 && bits != 16) ||
		sampleRate == 0 || sampleRate > 384000 || blockAlign != channels * (bits / 8))
	{
		return false;
	}

	Chunk pcm;
	if (!FindChunk(begin, end, "data", pcm))
	{
		return false;
	}
	const size_t frames = pcm.size / blockAlign;
	if (frames == 0 || frames > 0xFFFFFFFFu)
	{
		return false;
	}

	outSound.sampleRate = sampleRate;
	outSound.channels = channels;
	outSound.bitsPerSample = bits;
	outSound.frameCount = static_cast<uint32_t>(frames);
	outSound.loopEnd = outSound.frameCount;

	Chunk cue;
	// count, then 24-byte cue points: id, position, chunk id, chunk start, block start, sample offset
	if (FindChunk(begin, end, "cue ", cue) && cue.size >= 4 + 24 && ReadU32(cue.data) >= 1)
	{
		const uint32_t cueId = ReadU32(cue.data + 4);
		const uint32_t sampleOffset = ReadU32(cue.data + 4 + 20);
		// A cue at or past the end has nothing to loop; the sound then just plays once
		if (sampleOffset < outSound.frameCount)
		{
			outSound.loopStart = sampleOffset;
			const uint32_t markLength = FindMarkLength(begin, end, cueId);
			if (markLength > 0 && markLength < outSound.frameCount - sampleOffset)
			{
				outSound.loopEnd = sampleOffset + markLength;
			}
		}
	}

	outSound.pcm.assign(pcm.data, pcm.data + frames * blockAlign);
	return true;
}
