#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// RIFF WAVE parsing on bytes in memory, with no file access, so tests can feed it any buffer.
// Only what GoldSrc plays is accepted: uncompressed PCM, 8-bit (unsigned) or 16-bit (signed),
// mono or stereo, any sample rate. Every chunk size read from the data is bounds checked:
// corrupt input returns false, it never reads outside the buffer.

struct WavSound
{
	uint32_t sampleRate = 0;
	uint16_t channels = 0;      // 1 or 2
	uint16_t bitsPerSample = 0; // 8 or 16
	uint32_t frameCount = 0;    // samples per channel in pcm

	// GoldSrc looping: a sound with a "cue " chunk loops from the first cue point's sample
	// to loopEnd forever once it gets there (the part before the cue plays once, as an intro).
	// loopEnd is the end of the sound, or cue + the length of a "mark" label in a LIST adtl
	// chunk for that cue, like the GoldSrc tools write. loopStart is -1 without a cue.
	int64_t loopStart = -1;
	uint32_t loopEnd = 0;

	// Interleaved frames exactly as stored: u8 for 8-bit, little-endian s16 for 16-bit
	std::vector<uint8_t> pcm;
};

bool ParseWavGS(const uint8_t* data, size_t size, WavSound& outSound);
