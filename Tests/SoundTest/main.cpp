// Test for the sound code that does not need an audio device: the WAV parser
// (oldsrc/WavGS.cpp), GoldSrc's distance and panning math (oldsrc/SoundSpatial.h), and the way
// the engine hands those gains and cue loops to miniaudio, checked by mixing offline with
// miniaudio's engine (no device, so nothing is ever heard) and reading the output samples back.
//
// Builds the same WAVs as tools/make_test_assets.py in memory and checks them, then feeds the
// parser every truncation, random byte changes (fixed seed) and hand-made hostile headers: it may
// reject any of those but must never crash or return a sound whose sizes disagree with its data.
// The Debug build runs with AddressSanitizer.
//
// Usage: SoundTest [folder written by make_test_assets.py]
//   With a folder, the in-memory WAVs are also compared byte for byte with the Python output.
// Exit code 0 = every check passed.

#include "MiniaudioConfig.h"
#include "SoundSpatial.h"
#include "WavGS.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace
{
	using Bytes = std::vector<uint8_t>;

	int g_failures = 0;

	void Fail(const std::string& message)
	{
		if (g_failures < 50)
		{
			printf("FAIL: %s\n", message.c_str());
		}
		++g_failures;
	}

	void Check(bool condition, const std::string& message)
	{
		if (!condition)
		{
			Fail(message);
		}
	}

	bool Near(float a, float b, float tolerance = 1e-4f)
	{
		return std::fabs(a - b) <= tolerance;
	}

	// ---------------------------------------------------------------------------------------
	// WAV builders, a port of write_wav in tools/make_test_assets.py
	// ---------------------------------------------------------------------------------------

	template <typename T>
	void Put(Bytes& out, T value)
	{
		const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&value);
		out.insert(out.end(), bytes, bytes + sizeof(T));
	}

	void PutId(Bytes& out, const char id[4])
	{
		out.insert(out.end(), id, id + 4);
	}

	Bytes Chunk(const char id[4], const Bytes& payload)
	{
		Bytes data;
		PutId(data, id);
		Put<uint32_t>(data, static_cast<uint32_t>(payload.size()));
		data.insert(data.end(), payload.begin(), payload.end());
		if (payload.size() % 2)
		{
			data.push_back(0);
		}
		return data;
	}

	// Python's round() rounds halves to even, like nearbyint in the default rounding mode
	int RoundLikePython(double value)
	{
		return static_cast<int>(std::nearbyint(value));
	}

	struct Loop
	{
		uint32_t start;
		uint32_t length;
	};

	// frames: per-channel samples in -1..1, interleaved
	Bytes BuildWav(uint32_t sampleRate, uint16_t bits, uint16_t channels, const std::vector<double>& samples, const Loop* loop)
	{
		Bytes pcm;
		for (double value : samples)
		{
			value = std::fmax(-1.0, std::fmin(1.0, value));
			if (bits == 8)
				pcm.push_back(static_cast<uint8_t>(RoundLikePython(128 + value * 127)));
			else
				Put<int16_t>(pcm, static_cast<int16_t>(RoundLikePython(value * 32767)));
		}
		const uint16_t blockAlign = static_cast<uint16_t>(channels * bits / 8);
		Bytes fmt;
		Put<uint16_t>(fmt, 1);
		Put<uint16_t>(fmt, channels);
		Put<uint32_t>(fmt, sampleRate);
		Put<uint32_t>(fmt, sampleRate * blockAlign);
		Put<uint16_t>(fmt, blockAlign);
		Put<uint16_t>(fmt, bits);

		Bytes body = Chunk("fmt ", fmt);
		const Bytes data = Chunk("data", pcm);
		body.insert(body.end(), data.begin(), data.end());
		if (loop)
		{
			Bytes cue;
			Put<uint32_t>(cue, 1);           // count
			Put<uint32_t>(cue, 1);           // id
			Put<uint32_t>(cue, loop->start); // position
			PutId(cue, "data");
			Put<uint32_t>(cue, 0);
			Put<uint32_t>(cue, 0);
			Put<uint32_t>(cue, loop->start); // sample offset
			const Bytes cueChunk = Chunk("cue ", cue);
			body.insert(body.end(), cueChunk.begin(), cueChunk.end());

			Bytes label;
			Put<uint32_t>(label, 1);            // cue id
			Put<uint32_t>(label, loop->length); // sample length
			PutId(label, "mark");
			Put<uint64_t>(label, 0);            // country, language, dialect, code page
			Bytes list;
			PutId(list, "adtl");
			const Bytes labelChunk = Chunk("ltxt", label);
			list.insert(list.end(), labelChunk.begin(), labelChunk.end());
			const Bytes listChunk = Chunk("LIST", list);
			body.insert(body.end(), listChunk.begin(), listChunk.end());
		}

		Bytes file;
		PutId(file, "RIFF");
		Put<uint32_t>(file, static_cast<uint32_t>(4 + body.size()));
		PutId(file, "WAVE");
		file.insert(file.end(), body.begin(), body.end());
		return file;
	}

	std::vector<double> Sine(double frequency, double seconds, uint32_t sampleRate, double amplitude = 0.5)
	{
		const int count = RoundLikePython(seconds * sampleRate);
		std::vector<double> samples(static_cast<size_t>(count));
		for (int i = 0; i < count; ++i)
		{
			samples[i] = amplitude * std::sin(2.0 * 3.141592653589793 * frequency * i / sampleRate);
		}
		return samples;
	}

	struct TestWav
	{
		const char* name;
		Bytes data;
		uint32_t sampleRate;
		uint16_t bits;
		uint16_t channels;
		uint32_t frames;
		int64_t loopStart;
		uint32_t loopEnd;
	};

	std::vector<TestWav> BuildTestWavs()
	{
		std::vector<TestWav> wavs;
		wavs.push_back({ "test_tone.wav", BuildWav(22050, 16, 1, Sine(440, 0.5, 22050), nullptr), 22050, 16, 1, 11025, -1, 11025 });
		wavs.push_back({ "test_tone8.wav", BuildWav(11025, 8, 1, Sine(660, 0.5, 11025), nullptr), 11025, 8, 1, 5512, -1, 5512 });

		const std::vector<double> left = Sine(330, 0.5, 44100);
		const std::vector<double> right = Sine(550, 0.5, 44100);
		std::vector<double> stereo;
		for (size_t i = 0; i < left.size(); ++i)
		{
			stereo.push_back(left[i]);
			stereo.push_back(right[i]);
		}
		wavs.push_back({ "test_stereo.wav", BuildWav(44100, 16, 2, stereo, nullptr), 44100, 16, 2, 22050, -1, 22050 });

		std::vector<double> looped = Sine(220, 0.25, 22050);
		const uint32_t introFrames = static_cast<uint32_t>(looped.size());
		const std::vector<double> loopPart = Sine(440, 0.25, 22050);
		looped.insert(looped.end(), loopPart.begin(), loopPart.end());
		looped.insert(looped.end(), static_cast<size_t>(0.1 * 22050), 0.0);
		const Loop loop = { introFrames, static_cast<uint32_t>(loopPart.size()) };
		wavs.push_back({ "test_loop.wav", BuildWav(22050, 16, 1, looped, &loop), 22050, 16, 1,
			static_cast<uint32_t>(looped.size()), introFrames, introFrames + loop.length });
		return wavs;
	}

	// ---------------------------------------------------------------------------------------
	// Parser checks
	// ---------------------------------------------------------------------------------------

	// Whatever the parser accepts must be self-consistent, or the mixer would read past pcm
	void CheckConsistent(const WavSound& wav, const std::string& what)
	{
		const size_t expected = static_cast<size_t>(wav.frameCount) * wav.channels * (wav.bitsPerSample / 8u);
		Check(wav.channels == 1 || wav.channels == 2, what + ": channel count");
		Check(wav.bitsPerSample == 8 || wav.bitsPerSample == 16, what + ": bits");
		Check(wav.sampleRate > 0, what + ": sample rate");
		Check(wav.frameCount > 0 && wav.pcm.size() == expected, what + ": pcm size does not match the frame count");
		Check(wav.loopEnd <= wav.frameCount, what + ": loop end past the end");
		Check(wav.loopStart < 0 || (wav.loopStart < static_cast<int64_t>(wav.loopEnd)), what + ": empty loop");
	}

	void CheckValid(const std::vector<TestWav>& wavs)
	{
		for (const TestWav& test : wavs)
		{
			WavSound wav;
			if (!ParseWavGS(test.data.data(), test.data.size(), wav))
			{
				Fail(std::string(test.name) + ": not parsed");
				continue;
			}
			CheckConsistent(wav, test.name);
			Check(wav.sampleRate == test.sampleRate && wav.bitsPerSample == test.bits && wav.channels == test.channels,
				std::string(test.name) + ": wrong format");
			Check(wav.frameCount == test.frames, std::string(test.name) + ": wrong frame count");
			Check(wav.loopStart == test.loopStart && wav.loopEnd == test.loopEnd, std::string(test.name) + ": wrong loop points");
		}

		// The same loop without its "mark" label loops to the end, as in GoldSrc
		{
			const std::vector<double> samples(1000, 0.25);
			Bytes noMark = BuildWav(22050, 16, 1, samples, nullptr);
			Bytes cue;
			Put<uint32_t>(cue, 1);
			Put<uint32_t>(cue, 7);
			Put<uint32_t>(cue, 0);
			PutId(cue, "data");
			Put<uint32_t>(cue, 0);
			Put<uint32_t>(cue, 0);
			Put<uint32_t>(cue, 300);
			const Bytes cueChunk = Chunk("cue ", cue);
			noMark.insert(noMark.end(), cueChunk.begin(), cueChunk.end());
			const uint32_t riffSize = static_cast<uint32_t>(noMark.size() - 8);
			std::memcpy(noMark.data() + 4, &riffSize, 4);
			WavSound wav;
			Check(ParseWavGS(noMark.data(), noMark.size(), wav) && wav.loopStart == 300 && wav.loopEnd == 1000,
				"cue without a mark label should loop from the cue to the end");
		}

		// A cue at the very end has nothing to loop: the sound plays once
		{
			const std::vector<double> samples(100, 0.25);
			const Loop loop = { 100, 10 };
			const Bytes data = BuildWav(22050, 16, 1, samples, &loop);
			WavSound wav;
			Check(ParseWavGS(data.data(), data.size(), wav) && wav.loopStart == -1, "cue at the end should not loop");
		}

		// Formats GoldSrc never played are refused
		{
			const std::vector<double> samples(100, 0.25);
			Bytes data = BuildWav(22050, 16, 1, samples, nullptr);
			Bytes changed = data;
			changed[20] = 3; // formatTag: IEEE float
			WavSound wav;
			Check(!ParseWavGS(changed.data(), changed.size(), wav), "float WAV accepted");
			changed = data;
			changed[34] = 24; // bitsPerSample
			Check(!ParseWavGS(changed.data(), changed.size(), wav), "24-bit WAV accepted");
			changed = data;
			changed[22] = 6; // channels
			Check(!ParseWavGS(changed.data(), changed.size(), wav), "6-channel WAV accepted");
			changed = data;
			changed[32] = 4; // blockAlign disagreeing with the format
			Check(!ParseWavGS(changed.data(), changed.size(), wav), "wrong block align accepted");
		}
	}

	void CompareWithPythonOutput(const std::vector<TestWav>& wavs, const std::string& folder)
	{
		for (const TestWav& test : wavs)
		{
			const std::string path = folder + "/sound/" + test.name;
			std::ifstream file(path, std::ios::binary);
			if (!file)
			{
				Fail("cannot open " + path);
				continue;
			}
			const Bytes onDisk((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
			Check(onDisk == test.data, path + " differs from the in-memory file");
		}
	}

	void Robustness(const std::vector<TestWav>& wavs)
	{
		size_t truncations = 0;
		for (const TestWav& test : wavs)
		{
			for (size_t length = 0; length < test.data.size(); ++length)
			{
				// An exactly sized copy, so AddressSanitizer catches a read past the end
				const Bytes cut(test.data.begin(), test.data.begin() + static_cast<std::ptrdiff_t>(length));
				WavSound wav;
				if (ParseWavGS(cut.data(), cut.size(), wav))
				{
					CheckConsistent(wav, std::string(test.name) + " cut to " + std::to_string(length));
				}
				++truncations;
			}
		}
		printf("Truncations: %zu, failures so far: %d\n", truncations, g_failures);

		constexpr uint32_t kSeed = 20261216u;
		std::mt19937 rng(kSeed);
		size_t changes = 0;
		size_t accepted = 0;
		for (const TestWav& test : wavs)
		{
			for (int run = 0; run < 3000; ++run)
			{
				Bytes changed = test.data;
				const int count = 1 + static_cast<int>(rng() % 8u);
				for (int i = 0; i < count; ++i)
				{
					// Mostly in the headers and chunk tables, where sizes and offsets live
					const size_t limit = (rng() % 4u) ? (std::min)(changed.size(), static_cast<size_t>(64)) : changed.size();
					const size_t at = (rng() % 3u) ? rng() % limit : changed.size() - 1 - rng() % (std::min)(changed.size(), static_cast<size_t>(80));
					changed[at] = static_cast<uint8_t>(rng());
				}
				WavSound wav;
				if (ParseWavGS(changed.data(), changed.size(), wav))
				{
					CheckConsistent(wav, std::string(test.name) + " changed, run " + std::to_string(run));
					++accepted;
				}
				++changes;
			}
		}
		printf("Byte changes: %zu (seed %u), %zu still parsed, failures so far: %d\n", changes, kSeed, accepted, g_failures);

		// Chunk sizes near 4 GB must not wrap the chunk walk around
		const uint32_t hostileSizes[] = { 0xFFFFFFFFu, 0xFFFFFFF8u, 0x80000000u, 0x7FFFFFFFu };
		for (uint32_t size : hostileSizes)
		{
			for (size_t at : { size_t(16), size_t(40), size_t(4) })
			{
				Bytes changed = wavs[3].data;
				std::memcpy(changed.data() + at, &size, 4);
				WavSound wav;
				if (ParseWavGS(changed.data(), changed.size(), wav))
				{
					CheckConsistent(wav, "hostile chunk size");
				}
			}
		}
		WavSound wav;
		Check(!ParseWavGS(nullptr, 0, wav), "null buffer accepted");
		const uint8_t header[12] = { 'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'A', 'V', 'E' };
		Check(!ParseWavGS(header, sizeof(header), wav), "WAV without chunks accepted");
	}

	// ---------------------------------------------------------------------------------------
	// Spatialisation math
	// ---------------------------------------------------------------------------------------

	void CheckGains(const char* what, Vec3f origin, float volume, float attenuation, Vec3f listener, Vec3f right,
		float expectedLeft, float expectedRight)
	{
		const StereoGains gains = Sound_ComputeGains(origin, volume, attenuation, listener, right);
		printf("  %-40s L %.4f R %.4f\n", what, gains.left, gains.right);
		Check(Near(gains.left, expectedLeft) && Near(gains.right, expectedRight),
			std::string(what) + ": expected L " + std::to_string(expectedLeft) + " R " + std::to_string(expectedRight));
	}

	void SpatialMath()
	{
		printf("Gains (listener facing +x, right = -y; GoldSrc: fade 1 - dist * attn / 1000, ear (1 -/+ dot))\n");
		const Vec3f zero = { 0, 0, 0 };
		const Vec3f right = { 0, -1, 0 };
		CheckGains("ATTN_NONE far away", { 5000, 0, 0 }, 0.7f, ATTN_NONE, zero, right, 0.7f, 0.7f);
		CheckGains("ATTN_NORM ahead at 500", { 500, 0, 0 }, 1.0f, ATTN_NORM, zero, right, 0.6f, 0.6f);
		CheckGains("ATTN_NORM behind at 500", { -500, 0, 0 }, 1.0f, ATTN_NORM, zero, right, 0.6f, 0.6f);
		CheckGains("ATTN_NORM right at 500", { 0, -500, 0 }, 1.0f, ATTN_NORM, zero, right, 0.0f, 1.0f);
		CheckGains("ATTN_NORM left at 1000 vol 0.5", { 0, 1000, 0 }, 0.5f, ATTN_NORM, zero, right, 0.2f, 0.0f);
		CheckGains("ATTN_NORM 45 deg right at 250", { 176.7767f, -176.7767f, 0 }, 0.5f, ATTN_NORM, zero, right,
			0.5f * 0.8f * (1.0f - 0.70710678f), 0.5f * 0.8f * (1.0f + 0.70710678f));
		CheckGains("ATTN_NORM silent at 1250", { 1250, 0, 0 }, 1.0f, ATTN_NORM, zero, right, 0.0f, 0.0f);
		CheckGains("ATTN_NORM past the clip distance", { 3000, 0, 0 }, 1.0f, ATTN_NORM, zero, right, 0.0f, 0.0f);
		CheckGains("ATTN_IDLE silent at 500", { 0, 0, 500 }, 1.0f, ATTN_IDLE, zero, right, 0.0f, 0.0f);
		CheckGains("ATTN_STATIC above at 400", { 0, 0, 400 }, 1.0f, ATTN_STATIC, zero, right, 0.5f, 0.5f);
		CheckGains("on the listener", { 10, 20, 30 }, 0.9f, ATTN_NORM, { 10, 20, 30 }, right, 0.9f, 0.9f);
		CheckGains("listener moved and turned", { 0, 300, 0 }, 1.0f, ATTN_NORM, { 0, 600, 0 }, { 0, 1, 0 }, 1.0f, 0.0f);

		// Volume and balance pan must give back exactly the two ear gains (see SoundSpatial.h)
		const StereoGains cases[] = { { 1.0f, 1.0f }, { 0.3f, 0.9f }, { 0.9f, 0.3f }, { 0.0f, 0.4f }, { 0.4f, 0.0f }, { 0.0f, 0.0f } };
		for (const StereoGains& gains : cases)
		{
			float volume = 0.0f;
			float pan = 0.0f;
			Sound_GainsToVolumePan(gains, volume, pan);
			const float left = volume * (pan > 0.0f ? 1.0f - pan : 1.0f);
			const float right = volume * (pan < 0.0f ? 1.0f + pan : 1.0f);
			Check(Near(left, gains.left) && Near(right, gains.right) && pan >= -1.0f && pan <= 1.0f,
				"volume/pan round trip for L " + std::to_string(gains.left) + " R " + std::to_string(gains.right));
		}
	}

	// ---------------------------------------------------------------------------------------
	// Offline mix through miniaudio, set up the way Sound.cpp does it
	// ---------------------------------------------------------------------------------------

	constexpr uint32_t kMixRate = 22050;

	struct OfflineSound
	{
		ma_audio_buffer_ref source;
		ma_sound sound;
	};

	bool StartOffline(ma_engine& engine, OfflineSound& out, const int16_t* pcm, uint32_t frames, bool loop, uint32_t loopStart, uint32_t loopEnd)
	{
		if (ma_audio_buffer_ref_init(ma_format_s16, 1, pcm, frames, &out.source) != MA_SUCCESS)
		{
			return false;
		}
		out.source.sampleRate = kMixRate;
		if (loop)
		{
			ma_data_source_set_loop_point_in_pcm_frames(&out.source, loopStart, loopEnd);
		}
		if (ma_sound_init_from_data_source(&engine, &out.source, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &out.sound) != MA_SUCCESS)
		{
			return false;
		}
		ma_sound_set_looping(&out.sound, loop ? MA_TRUE : MA_FALSE);
		ma_sound_set_pan_mode(&out.sound, ma_pan_mode_balance);
		ma_sound_start(&out.sound);
		return true;
	}

	void StopOffline(OfflineSound& sound)
	{
		ma_sound_uninit(&sound.sound);
		ma_audio_buffer_ref_uninit(&sound.source);
	}

	void OfflineMix()
	{
		ma_engine_config config = ma_engine_config_init();
		config.noDevice = MA_TRUE; // frames are only produced by ma_engine_read_pcm_frames
		config.channels = 2;
		config.sampleRate = kMixRate;
		ma_engine engine;
		if (ma_engine_init(&config, &engine) != MA_SUCCESS)
		{
			Fail("offline miniaudio engine did not start");
			return;
		}

		// A constant signal through the gain path: each output ear must be signal * ear gain
		printf("Offline mix: gains applied by miniaudio\n");
		const std::vector<int16_t> constant(4096, 16384); // 0.5
		const Vec3f zero = { 0, 0, 0 };
		const Vec3f right = { 0, -1, 0 };
		const Vec3f origins[] = { { 500, 0, 0 }, { 0, -500, 0 }, { 176.7767f, 176.7767f, 0 }, { 0, 1000, 0 } };
		for (const Vec3f& origin : origins)
		{
			OfflineSound sound;
			if (!StartOffline(engine, sound, constant.data(), static_cast<uint32_t>(constant.size()), false, 0, 0))
			{
				Fail("offline sound did not start");
				continue;
			}
			const StereoGains gains = Sound_ComputeGains(origin, 1.0f, ATTN_NORM, zero, right);
			float volume = 0.0f;
			float pan = 0.0f;
			Sound_GainsToVolumePan(gains, volume, pan);
			ma_sound_set_volume(&sound.sound, volume);
			ma_sound_set_pan(&sound.sound, pan);

			float out[256 * 2] = {};
			ma_engine_read_pcm_frames(&engine, out, 256, nullptr);
			// The middle of the block, away from any start-up ramp
			const float left = out[128 * 2 + 0];
			const float rightEar = out[128 * 2 + 1];
			printf("  origin (%5.0f %5.0f): expected L %.4f R %.4f, mixed L %.4f R %.4f\n", origin.x, origin.y,
				0.5f * gains.left, 0.5f * gains.right, left, rightEar);
			Check(Near(left, 0.5f * gains.left, 1e-3f) && Near(rightEar, 0.5f * gains.right, 1e-3f),
				"mixed ear levels differ from the computed gains");
			StopOffline(sound);
		}

		// A ramp whose sample value is its own frame index shows exactly which frames were played:
		// the intro once, then only the cue loop, never the tail after the loop end
		printf("Offline mix: cue loop\n");
		constexpr uint32_t kIntro = 10;
		constexpr uint32_t kLoopEnd = 20;
		constexpr uint32_t kFrames = 25;
		std::vector<int16_t> ramp(kFrames);
		for (uint32_t i = 0; i < kFrames; ++i)
		{
			ramp[i] = static_cast<int16_t>(i * 1000);
		}
		OfflineSound looped;
		if (StartOffline(engine, looped, ramp.data(), kFrames, true, kIntro, kLoopEnd))
		{
			constexpr uint32_t kRead = 60;
			float out[kRead * 2] = {};
			ma_engine_read_pcm_frames(&engine, out, kRead, nullptr);
			std::vector<int> frames(kRead);
			std::string played;
			for (uint32_t i = 0; i < kRead; ++i)
			{
				frames[i] = static_cast<int>(std::lround(out[i * 2] * 32768.0f / 1000.0f));
				played += std::to_string(frames[i]) + (i + 1 < kRead ? " " : "");
			}
			printf("  frames played: %s\n", played.c_str());
			// The sound's resampler (there for pitch) starts a frame or two late, which shows up
			// as extra leading zeros; frame 0 itself is also 0
			uint32_t delay = 0;
			while (delay + 1 < kRead && frames[delay + 1] == 0)
			{
				++delay;
			}
			bool orderRight = delay <= 2;
			for (uint32_t i = delay; i < kRead; ++i)
			{
				const uint32_t source = i - delay;
				const uint32_t expected = source < kIntro ? source : kIntro + (source - kIntro) % (kLoopEnd - kIntro);
				orderRight = orderRight && frames[i] == static_cast<int>(expected);
			}
			Check(orderRight, "looped playback should be 0..19 then 10..19 repeated");
			ma_uint64 cursor = 0;
			ma_sound_get_cursor_in_pcm_frames(&looped.sound, &cursor);
			printf("  start delay %u frames, data source cursor %llu\n", delay, cursor);
			Check(cursor >= kIntro && cursor < kLoopEnd, "loop cursor should stay inside the loop");
			Check(!ma_sound_at_end(&looped.sound), "a looping sound never ends");
			StopOffline(looped);
		}
		else
		{
			Fail("looping offline sound did not start");
		}

		// Without looping the sound ends and reports it, which is how channels are freed
		OfflineSound once;
		if (StartOffline(engine, once, ramp.data(), kFrames, false, 0, 0))
		{
			float out[64 * 2] = {};
			ma_engine_read_pcm_frames(&engine, out, 64, nullptr);
			Check(ma_sound_at_end(&once.sound), "a one-shot sound should be at its end after its length");
			Check(out[40 * 2] == 0.0f, "nothing should play after a one-shot sound's end");
			StopOffline(once);
		}

		ma_engine_uninit(&engine);
	}
}

int main(int argc, char** argv)
{
#ifdef _DEBUG
	printf("SoundTest (Debug");
#if defined(__SANITIZE_ADDRESS__)
	printf(", AddressSanitizer");
#endif
	printf(")\n");
#else
	printf("SoundTest (Release)\n");
#endif

	const std::vector<TestWav> wavs = BuildTestWavs();
	printf("Valid files\n");
	CheckValid(wavs);
	if (argc > 1)
	{
		CompareWithPythonOutput(wavs, argv[1]);
	}
	printf("  %zu files checked, failures so far: %d\n", wavs.size(), g_failures);

	Robustness(wavs);
	SpatialMath();
	OfflineMix();

	printf("%s: %d failures\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures);
	return g_failures == 0 ? 0 : 1;
}
