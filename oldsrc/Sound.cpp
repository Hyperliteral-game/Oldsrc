#include "Sound.h"
#include "Console.h"
#include "Cvar.h"
#include "FileSystem.h"
#include "Log.h"
#include "MiniaudioConfig.h"
#include "SoundSpatial.h"
#include "WavGS.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <imgui.h>

namespace
{
	// Upper bound of snd_maxchannels. Channels live in a fixed array because miniaudio's mixer
	// thread holds pointers to each channel's sound and data source while it plays.
	constexpr int kMaxChannels = 64;

	// A channel handle is the channel's index + 1 in the low bits (0 is never valid) and its
	// generation above. 24 generation bits let a handle the game kept after its sound ended
	// match a later sound only after 16 million reuses of that channel, not 65536.
	constexpr u32 kChannelIndexBits = 8;
	constexpr u32 kChannelIndexMask = (1u << kChannelIndexBits) - 1u;
	constexpr u32 kGenerationMask = 0xFFFFFFFFu >> kChannelIndexBits;
	static_assert(kMaxChannels <= static_cast<int>(kChannelIndexMask), "channel index + 1 must fit the handle's index bits");

	struct SoundSample
	{
		std::string name; // as cached: lower case, '/' separators, with extension
		WavSound wav;
	};

	struct Channel
	{
		bool active = false;
		u32 generation = 1; // kGenerationMask bits
		u32 sample = 0;
		bool gameOwned = false;
		bool looping = false;
		u64 loopStart = 0;
		u64 loopEnd = 0;

		Vec3f origin = {};
		float volume = 1.0f;
		float attenuation = ATTN_NONE;
		StereoGains gains;

		// Playback progress, read back from the data source cursor every frame
		u64 lastCursor = 0;
		u64 framesBeforeReopen = 0; // played on an output that was closed since (see OpenOutput)
		u64 framesPlayed = 0;
		u32 loops = 0;

		ma_audio_buffer_ref source = {};
		ma_sound sound = {};
	};

	struct Listener
	{
		Vec3f origin = { 0.0f, 0.0f, 0.0f };
		Vec3f forward = { 1.0f, 0.0f, 0.0f };
		Vec3f right = { 0.0f, -1.0f, 0.0f };
		// Kept with the others like GoldSrc's listener, though panning (as in GoldSrc) only uses right
		Vec3f up = { 0.0f, 0.0f, 1.0f };
	};

	ma_context g_context;
	ma_engine g_engine;
	bool g_outputOpen = false;
	bool g_outputIsNull = false;

	// unique_ptr: channels point into a sample's pcm while miniaudio reads it on its own thread
	std::vector<std::unique_ptr<SoundSample>> g_samples;
	std::unordered_map<std::string, u32> g_sampleByName; // name -> index in g_samples
	// Names that failed to load, so a game asking for a missing sound every frame or for every
	// entity does not read the disk and log a warning each time
	std::unordered_set<std::string> g_failedSamples;

	Channel g_channels[kMaxChannels];
	Listener g_listener;

	Cvar* g_volume = nullptr;
	Cvar* g_show = nullptr;
	Cvar* g_maxChannels = nullptr;

	int MaxChannels()
	{
		return g_maxChannels ? std::clamp(g_maxChannels->intValue, 1, kMaxChannels) : kMaxChannels;
	}

	bool ShowEvents()
	{
		return g_show && g_show->intValue >= 2;
	}

	// GoldSrc sound names are relative to sound/; "weapons\Pistol" and "weapons/pistol.wav"
	// are the same file
	std::string NormaliseName(const char* name)
	{
		std::string result = name ? name : "";
		std::replace(result.begin(), result.end(), '\\', '/');
		std::transform(result.begin(), result.end(), result.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (result.rfind("sound/", 0) == 0)
		{
			result.erase(0, 6);
		}
		const size_t slash = result.find_last_of('/');
		const size_t dot = result.find_last_of('.');
		if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
		{
			result += ".wav";
		}
		return result;
	}

	// Index of the cached sample, loading it on first use. -1 if it cannot be loaded. A failed
	// name is only tried again with retryFailed (the console's play commands, typed by someone
	// who may just have added the file) or after game.dll is unloaded.
	int FindOrLoadSample(const char* name, bool retryFailed)
	{
		const std::string key = NormaliseName(name);
		if (key == ".wav")
		{
			return -1;
		}
		auto it = g_sampleByName.find(key);
		if (it != g_sampleByName.end())
		{
			return static_cast<int>(it->second);
		}
		if (!retryFailed && g_failedSamples.count(key) != 0)
		{
			return -1;
		}
		// Added again below if this try fails too
		g_failedSamples.erase(key);

		const std::string path = "sound/" + key;
		std::vector<uint8_t> bytes;
		if (!FS_ReadFile(path.c_str(), bytes))
		{
			Log_Printf(LogLevel::Warning, "Sound %s not found", path.c_str());
			g_failedSamples.insert(key);
			return -1;
		}
		auto sample = std::make_unique<SoundSample>();
		if (!ParseWavGS(bytes.data(), bytes.size(), sample->wav))
		{
			Log_Printf(LogLevel::Warning, "Sound %s is not an 8 or 16-bit PCM mono/stereo WAV", path.c_str());
			g_failedSamples.insert(key);
			return -1;
		}
		sample->name = key;
		g_samples.push_back(std::move(sample));
		const u32 index = static_cast<u32>(g_samples.size() - 1u);
		g_sampleByName.emplace(key, index);
		return static_cast<int>(index);
	}

	u32 MakeChannelHandle(int index, u32 generation)
	{
		return (generation << kChannelIndexBits) | static_cast<u32>(index + 1);
	}

	Channel* LookupChannel(SoundChannelHandle handle)
	{
		const u32 index = handle & kChannelIndexMask;
		if (index == 0u || index > static_cast<u32>(kMaxChannels))
		{
			return nullptr;
		}
		Channel& channel = g_channels[index - 1u];
		if (!channel.active || channel.generation != (handle >> kChannelIndexBits))
		{
			return nullptr;
		}
		return &channel;
	}

	float SampleSeconds(const Channel& channel, u64 frames)
	{
		return static_cast<float>(frames) / static_cast<float>(g_samples[channel.sample]->wav.sampleRate);
	}

	// Updates the channel's playback position, frames played and loop count
	void TrackProgress(Channel& channel)
	{
		ma_uint64 cursor = 0;
		if (ma_sound_get_cursor_in_pcm_frames(&channel.sound, &cursor) == MA_SUCCESS)
		{
			channel.lastCursor = cursor;
		}

		// The cursor cannot tell how many times a short loop wrapped between two frames, so the
		// total comes from the frames the sound has mixed (at the engine rate), converted back to
		// the WAV's rate. The loop count follows from it: the first pass plays up to the loop end,
		// every later one from the loop start to the loop end.
		const WavSound& wav = g_samples[channel.sample]->wav;
		const u64 engineRate = ma_engine_get_sample_rate(&g_engine);
		u64 played = channel.framesBeforeReopen +
			(engineRate != 0 ? ma_sound_get_time_in_pcm_frames(&channel.sound) * wav.sampleRate / engineRate : 0u);
		if (!channel.looping)
		{
			played = (std::min)(played, static_cast<u64>(wav.frameCount));
		}
		channel.framesPlayed = played;

		u32 loops = 0;
		if (channel.looping && channel.loopEnd > channel.loopStart && played >= channel.loopEnd)
		{
			loops = static_cast<u32>(1u + (played - channel.loopEnd) / (channel.loopEnd - channel.loopStart));
		}
		if (loops != channel.loops)
		{
			channel.loops = loops;
			if (ShowEvents())
			{
				Log_Printf(LogLevel::Info, "snd: channel %d %s looped (%u), %.2f s played",
					static_cast<int>(&channel - g_channels), g_samples[channel.sample]->name.c_str(),
					channel.loops, SampleSeconds(channel, channel.framesPlayed));
			}
		}
	}

	void FreeChannel(Channel& channel, const char* reason)
	{
		if (!channel.active)
		{
			return;
		}
		TrackProgress(channel);
		if (ShowEvents())
		{
			Log_Printf(LogLevel::Info, "snd: channel %d %s %s after %llu frames (%.2f s, %u loops)",
				static_cast<int>(&channel - g_channels), g_samples[channel.sample]->name.c_str(), reason,
				channel.framesPlayed, SampleSeconds(channel, channel.framesPlayed), channel.loops);
		}
		ma_sound_uninit(&channel.sound);
		ma_audio_buffer_ref_uninit(&channel.source);
		channel.active = false;
		// Every handle to this use of the channel goes stale
		channel.generation = (channel.generation + 1u) & kGenerationMask;
	}

	void ApplyGains(Channel& channel)
	{
		channel.gains = Sound_ComputeGains(channel.origin, channel.volume, channel.attenuation,
			g_listener.origin, g_listener.right);
		float volume = 0.0f;
		float pan = 0.0f;
		Sound_GainsToVolumePan(channel.gains, volume, pan);
		ma_sound_set_volume(&channel.sound, volume);
		ma_sound_set_pan(&channel.sound, pan);
	}

	float Priority(const StereoGains& gains)
	{
		return (std::max)(gains.left, gains.right);
	}

	// A free channel, or the one to steal for a new sound this loud. The quietest sound is given
	// up first, and between equally quiet ones a sound about to end before a looping one. When
	// every channel is louder than the new sound, the new one is dropped instead.
	// A loop the game started is never given up: the game keeps its handle and does not start it
	// again, so a stolen ambient would stay silent for good. Out of range it plays at gain 0.
	Channel* PickChannel(float newPriority)
	{
		const int count = MaxChannels();
		Channel* victim = nullptr;
		for (int i = 0; i < count; ++i)
		{
			Channel& channel = g_channels[i];
			if (!channel.active)
			{
				return &channel;
			}
			if (channel.gameOwned && channel.looping)
			{
				continue;
			}
			if (!victim)
			{
				victim = &channel;
				continue;
			}
			const float priority = Priority(channel.gains);
			const float victimPriority = Priority(victim->gains);
			if (priority < victimPriority)
			{
				victim = &channel;
			}
			else if (priority == victimPriority)
			{
				// Remaining frames; a loop never ends
				const u64 left = channel.looping ? UINT64_MAX : g_samples[channel.sample]->wav.frameCount - channel.lastCursor;
				const u64 victimLeft = victim->looping ? UINT64_MAX : g_samples[victim->sample]->wav.frameCount - victim->lastCursor;
				if (left < victimLeft)
				{
					victim = &channel;
				}
			}
		}
		if (victim && Priority(victim->gains) <= newPriority)
		{
			return victim;
		}
		return nullptr;
	}

	// Starts sample on a free channel, startFrame frames in. False if miniaudio refuses, which
	// leaves the channel free.
	bool PlayOnChannel(Channel& channel, int sampleIndex, Vec3f origin, float volume, float attenuation, u32 flags,
		bool gameOwned, u64 startFrame)
	{
		const SoundSample& sample = *g_samples[sampleIndex];
		const WavSound& wav = sample.wav;
		const ma_format format = wav.bitsPerSample == 8 ? ma_format_u8 : ma_format_s16;
		if (ma_audio_buffer_ref_init(format, wav.channels, wav.pcm.data(), wav.frameCount, &channel.source) != MA_SUCCESS)
		{
			return false;
		}
		// Not part of ma_audio_buffer_ref_init; the sound resamples from this to the device rate
		channel.source.sampleRate = wav.sampleRate;

		channel.looping = wav.loopStart >= 0 || (flags & SOUND_LOOP) != 0;
		channel.loopStart = wav.loopStart >= 0 ? static_cast<u64>(wav.loopStart) : 0u;
		channel.loopEnd = wav.loopStart >= 0 ? wav.loopEnd : wav.frameCount;
		if (wav.loopStart >= 0)
		{
			// The part before the cue plays once, then the sound loops from the cue on
			ma_data_source_set_loop_point_in_pcm_frames(&channel.source, channel.loopStart, channel.loopEnd);
		}
		if (startFrame != 0)
		{
			// Before the sound exists, so the mixer thread never reads from the start first
			ma_data_source_seek_to_pcm_frame(&channel.source, startFrame);
		}

		// Panning and distance are done here, GoldSrc style, not by miniaudio's 3D spatialiser
		if (ma_sound_init_from_data_source(&g_engine, &channel.source, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &channel.sound) != MA_SUCCESS)
		{
			ma_audio_buffer_ref_uninit(&channel.source);
			Log_Printf(LogLevel::Warning, "Could not start sound %s", sample.name.c_str());
			return false;
		}
		ma_sound_set_looping(&channel.sound, channel.looping ? MA_TRUE : MA_FALSE);
		ma_sound_set_pan_mode(&channel.sound, ma_pan_mode_balance);

		channel.active = true;
		channel.sample = static_cast<u32>(sampleIndex);
		channel.gameOwned = gameOwned;
		channel.origin = origin;
		channel.volume = volume;
		channel.attenuation = attenuation;
		channel.lastCursor = startFrame;
		channel.framesBeforeReopen = 0;
		channel.framesPlayed = 0;
		channel.loops = 0;
		ApplyGains(channel);
		ma_sound_start(&channel.sound);
		return true;
	}

	SoundChannelHandle StartSound(int sampleIndex, Vec3f origin, float volume, float attenuation, u32 flags, bool gameOwned)
	{
		if (!g_outputOpen || sampleIndex < 0 || sampleIndex >= static_cast<int>(g_samples.size()))
		{
			return INVALID_HANDLE;
		}
		const SoundSample& sample = *g_samples[sampleIndex];
		volume = std::isfinite(volume) ? std::clamp(volume, 0.0f, 1.0f) : 0.0f;
		attenuation = std::isfinite(attenuation) ? (std::max)(attenuation, 0.0f) : ATTN_NONE;

		const StereoGains gains = Sound_ComputeGains(origin, volume, attenuation, g_listener.origin, g_listener.right);
		Channel* channel = PickChannel(Priority(gains));
		if (!channel)
		{
			if (ShowEvents())
			{
				Log_Printf(LogLevel::Info, "snd: %s dropped, all %d channels play louder sounds or game loops", sample.name.c_str(), MaxChannels());
			}
			return INVALID_HANDLE;
		}
		FreeChannel(*channel, "stolen");
		const int index = static_cast<int>(channel - g_channels);
		if (!PlayOnChannel(*channel, sampleIndex, origin, volume, attenuation, flags, gameOwned, 0u))
		{
			return INVALID_HANDLE;
		}

		if (ShowEvents())
		{
			Log_Printf(LogLevel::Info, "snd: channel %d %s started, vol %.2f attn %.2f, L %.3f R %.3f%s", index,
				sample.name.c_str(), volume, attenuation, channel->gains.left, channel->gains.right,
				channel->looping ? ", looping" : "");
		}
		return MakeChannelHandle(index, channel->generation);
	}

	void StopAllChannels(const char* reason)
	{
		for (Channel& channel : g_channels)
		{
			FreeChannel(channel, reason);
		}
	}

	void ApplyVolume()
	{
		if (g_outputOpen && g_volume)
		{
			const float volume = std::isfinite(g_volume->floatValue) ? std::clamp(g_volume->floatValue, 0.0f, 1.0f) : 0.0f;
			ma_engine_set_volume(&g_engine, volume);
		}
	}

	void CloseOutput()
	{
		if (!g_outputOpen)
		{
			return;
		}
		StopAllChannels("stopped");
		ma_engine_uninit(&g_engine);
		ma_context_uninit(&g_context);
		g_outputOpen = false;
	}

	bool TryOpenOutput(bool nullBackend)
	{
		const ma_backend nullOnly[] = { ma_backend_null };
		const ma_context_config contextConfig = ma_context_config_init();
		// No backend list = miniaudio's default order (WASAPI first)
		if (ma_context_init(nullBackend ? nullOnly : nullptr, nullBackend ? 1u : 0u, &contextConfig, &g_context) != MA_SUCCESS)
		{
			return false;
		}
		ma_engine_config engineConfig = ma_engine_config_init();
		engineConfig.pContext = &g_context;
		// Stereo mix: panning works on exactly two ears, whatever speakers the device has
		engineConfig.channels = 2;
		if (ma_engine_init(&engineConfig, &g_engine) != MA_SUCCESS)
		{
			ma_context_uninit(&g_context);
			return false;
		}
		g_outputOpen = true;
		g_outputIsNull = nullBackend;
		return true;
	}

	// What a channel was playing when the output closed, to carry it over to the new output
	struct PlayingSound
	{
		int index;
		u32 generation;
		u32 sample;
		bool gameOwned;
		bool looping;
		Vec3f origin;
		float volume;
		float attenuation;
		u64 cursor;
		u64 framesPlayed;
		u32 loops;
	};

	void OpenOutput(bool nullBackend)
	{
		// Every channel's sound belongs to the engine being closed. The playing ones are started
		// again on the new output where they were, under the same handles: the game keeps the
		// handles of its loops and never starts them again, so dropping them would silence them
		// for good.
		std::vector<PlayingSound> playing;
		for (int i = 0; i < kMaxChannels; ++i)
		{
			Channel& channel = g_channels[i];
			if (!channel.active || (!channel.looping && ma_sound_at_end(&channel.sound)))
			{
				continue;
			}
			TrackProgress(channel);
			playing.push_back({ i, channel.generation, channel.sample, channel.gameOwned, channel.looping, channel.origin,
				channel.volume, channel.attenuation, channel.lastCursor, channel.framesPlayed, channel.loops });
		}

		CloseOutput();
		if (!TryOpenOutput(nullBackend))
		{
			if (nullBackend || !TryOpenOutput(true))
			{
				Log_Write(LogLevel::Error, "Sound: could not open any output, sounds are disabled");
				return;
			}
			Log_Write(LogLevel::Warning, "Sound: no audio device could be opened, running without sound output");
		}
		ApplyVolume();
		ma_device* device = ma_engine_get_device(&g_engine);
		Log_Printf(LogLevel::Info, "Sound: %s output \"%s\", %u Hz, %u channels",
			ma_get_backend_name(g_context.backend), device ? device->playback.name : "?",
			ma_engine_get_sample_rate(&g_engine), ma_engine_get_channels(&g_engine));

		u32 restarted = 0;
		for (const PlayingSound& sound : playing)
		{
			Channel& channel = g_channels[sound.index];
			if (!PlayOnChannel(channel, static_cast<int>(sound.sample), sound.origin, sound.volume, sound.attenuation,
				sound.looping ? SOUND_LOOP : SOUND_NONE, sound.gameOwned, sound.cursor))
			{
				continue;
			}
			// FreeChannel moved the generation on when the old output closed; the handles out
			// there still name this use of the channel
			channel.generation = sound.generation;
			channel.framesBeforeReopen = sound.framesPlayed;
			channel.framesPlayed = sound.framesPlayed;
			channel.loops = sound.loops;
			++restarted;
		}
		if (!playing.empty())
		{
			Log_Printf(LogLevel::Info, "Sound: %u of %zu playing sounds carried over to the new output", restarted, playing.size());
		}
	}

	Vec3f YawToForward(float yawDegrees)
	{
		const float yaw = yawDegrees * 3.14159265f / 180.0f;
		return { std::cos(yaw), std::sin(yaw), 0.0f };
	}

	// GoldSrc's right vector for a yaw with no pitch or roll
	Vec3f YawToRight(float yawDegrees)
	{
		const float yaw = yawDegrees * 3.14159265f / 180.0f;
		return { std::sin(yaw), -std::cos(yaw), 0.0f };
	}

	void PrintChannels()
	{
		int playing = 0;
		for (int i = 0; i < kMaxChannels; ++i)
		{
			Channel& channel = g_channels[i];
			if (!channel.active)
			{
				continue;
			}
			TrackProgress(channel);
			const WavSound& wav = g_samples[channel.sample]->wav;
			Log_Printf(LogLevel::Info, "  %2d %-24s L %.3f R %.3f  cursor %llu/%u  played %llu frames (%.2f s)  loops %u%s%s", i,
				g_samples[channel.sample]->name.c_str(), channel.gains.left, channel.gains.right, channel.lastCursor,
				wav.frameCount, channel.framesPlayed, SampleSeconds(channel, channel.framesPlayed), channel.loops,
				channel.looping ? "  looping" : "", channel.gameOwned ? "  game" : "");
			++playing;
		}
		Log_Printf(LogLevel::Info, "%d of %d channels playing", playing, MaxChannels());
	}
}

void Sound_Init(const char* commandLine)
{
	bool noSound = false;
	for (const std::string& token : Console::Tokenize(commandLine ? commandLine : ""))
	{
		if (_stricmp(token.c_str(), "-nosound") == 0)
		{
			noSound = true;
		}
	}

	g_volume = Cvar_Register("volume", "0.7", CVAR_ARCHIVE, "Sound volume, 0 to 1",
		[](Cvar&) { ApplyVolume(); });
	g_show = Cvar_Register("snd_show", "0", CVAR_NONE,
		"1 = list the playing sounds on screen, 2 = also log every start, loop, steal and stop");
	g_maxChannels = Cvar_Register("snd_maxchannels", "32", CVAR_ARCHIVE,
		"Sounds that can play at once (1 to 64); past that the quietest one is stopped",
		[](Cvar&)
		{
			for (int i = MaxChannels(); i < kMaxChannels; ++i)
			{
				FreeChannel(g_channels[i], "stopped (snd_maxchannels)");
			}
		});
	// Not archived: like -nosound it is a per-run choice, and a saved 1 would silently mute
	// every later run
	Cvar* noSoundCvar = Cvar_Register("nosound", "0", CVAR_NONE,
		"1 = sounds still play but go to a null output (nothing is heard), 0 = to the audio device",
		[](Cvar& cvar) { OpenOutput(cvar.intValue != 0); });
	Cvar_Set(*noSoundCvar, noSound ? "1" : "0", false);
	if (!g_outputOpen)
	{
		// Cvar_Set only calls back on a change, and "0" is already the value without -nosound
		OpenOutput(noSound);
	}
}

void Sound_RegisterCommands(Console& console)
{
	console.RegisterCommand("play", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: play <sound> [sound ...]");
				return;
			}
			for (size_t i = 1; i < args.size(); ++i)
			{
				StartSound(FindOrLoadSample(args[i].c_str(), true), g_listener.origin, 1.0f, ATTN_NONE, SOUND_NONE, false);
			}
		}, "Play sounds at full volume: play <sound> [sound ...] (names relative to sound/)");

	console.RegisterCommand("playvol", [](const std::vector<std::string>& args)
		{
			if (args.size() < 3)
			{
				Log_Write(LogLevel::Info, "Usage: playvol <sound> <volume> [<sound> <volume> ...]");
				return;
			}
			for (size_t i = 1; i + 1 < args.size(); i += 2)
			{
				const float volume = static_cast<float>(atof(args[i + 1].c_str()));
				StartSound(FindOrLoadSample(args[i].c_str(), true), g_listener.origin, volume, ATTN_NONE, SOUND_NONE, false);
			}
		}, "Play sounds at a volume (0 to 1): playvol <sound> <volume> [<sound> <volume> ...]");

	console.RegisterCommand("stopsound", [](const std::vector<std::string>&)
		{
			StopAllChannels("stopped");
		}, "Stop every playing sound");

	console.RegisterCommand("soundlist", [](const std::vector<std::string>&)
		{
			size_t bytes = 0;
			for (const auto& sample : g_samples)
			{
				const WavSound& wav = sample->wav;
				char loop[48] = "";
				if (wav.loopStart >= 0)
				{
					snprintf(loop, sizeof(loop), "  loop %lld-%u", wav.loopStart, wav.loopEnd);
				}
				Log_Printf(LogLevel::Info, "  %-28s %5u Hz %2u-bit %s %7u frames %6.2f s%s", sample->name.c_str(),
					wav.sampleRate, wav.bitsPerSample, wav.channels == 2 ? "stereo" : "mono  ", wav.frameCount,
					static_cast<float>(wav.frameCount) / static_cast<float>(wav.sampleRate), loop);
				bytes += wav.pcm.size();
			}
			Log_Printf(LogLevel::Info, "%zu sounds, %.1f KB", g_samples.size(), static_cast<float>(bytes) / 1024.0f);
		}, "List the loaded sounds");

	console.RegisterCommand("soundinfo", [](const std::vector<std::string>&)
		{
			if (!g_outputOpen)
			{
				Log_Write(LogLevel::Info, "Sound output is closed");
				return;
			}
			ma_device* device = ma_engine_get_device(&g_engine);
			Log_Printf(LogLevel::Info, "Sound: %s output \"%s\"%s, %u Hz, %u channels, volume %.2f, %llu frames mixed",
				ma_get_backend_name(g_context.backend), device ? device->playback.name : "?",
				g_outputIsNull ? " (nothing is heard)" : "", ma_engine_get_sample_rate(&g_engine),
				ma_engine_get_channels(&g_engine), ma_engine_get_volume(&g_engine),
				ma_engine_get_time_in_pcm_frames(&g_engine));
			Log_Printf(LogLevel::Info, "Listener at (%.0f %.0f %.0f), forward (%.2f %.2f %.2f), right (%.2f %.2f %.2f), up (%.2f %.2f %.2f)",
				g_listener.origin.x, g_listener.origin.y, g_listener.origin.z,
				g_listener.forward.x, g_listener.forward.y, g_listener.forward.z,
				g_listener.right.x, g_listener.right.y, g_listener.right.z,
				g_listener.up.x, g_listener.up.y, g_listener.up.z);
			PrintChannels();
		}, "Print the sound output, the listener and every playing channel");

	console.RegisterCommand("snd_listener", [](const std::vector<std::string>& args)
		{
			if (args.size() < 4)
			{
				Log_Printf(LogLevel::Info, "Listener at (%.0f %.0f %.0f). Usage: snd_listener <x> <y> <z> [yaw]",
					g_listener.origin.x, g_listener.origin.y, g_listener.origin.z);
				return;
			}
			const Vec3f origin = { static_cast<f32>(atof(args[1].c_str())), static_cast<f32>(atof(args[2].c_str())),
				static_cast<f32>(atof(args[3].c_str())) };
			const float yaw = args.size() > 4 ? static_cast<float>(atof(args[4].c_str())) : 0.0f;
			Sound_SetListener(origin, YawToForward(yaw), YawToRight(yaw), { 0.0f, 0.0f, 1.0f });
		}, "Move the listener until the camera sets it: snd_listener <x> <y> <z> [yaw degrees, 0 = facing +x]");
}

void Sound_Update()
{
	if (!g_outputOpen)
	{
		return;
	}
	for (Channel& channel : g_channels)
	{
		if (!channel.active)
		{
			continue;
		}
		if (!channel.looping && ma_sound_at_end(&channel.sound))
		{
			FreeChannel(channel, "ended");
			continue;
		}
		TrackProgress(channel);
		ApplyGains(channel);
	}
}

void Sound_DrawOverlay()
{
	if (!g_show || g_show->intValue == 0)
	{
		return;
	}
	// Behind every ImGui window, so the console covers it when open, as in GoldSrc
	ImDrawList* drawList = ImGui::GetBackgroundDrawList();
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImVec2 position(viewport->WorkPos.x + 8.0f, viewport->WorkPos.y + 8.0f);
	const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
	char text[256];

	snprintf(text, sizeof(text), "%s, %llu frames mixed", g_outputOpen ? ma_get_backend_name(g_context.backend) : "no output",
		g_outputOpen ? ma_engine_get_time_in_pcm_frames(&g_engine) : 0ull);
	drawList->AddText(position, IM_COL32(255, 255, 0, 255), text);
	position.y += lineHeight;
	for (int i = 0; i < kMaxChannels; ++i)
	{
		const Channel& channel = g_channels[i];
		if (!channel.active)
		{
			continue;
		}
		const WavSound& wav = g_samples[channel.sample]->wav;
		snprintf(text, sizeof(text), "%2d %-20s L %.2f R %.2f  %6llu/%u  %.2f s%s", i, g_samples[channel.sample]->name.c_str(),
			channel.gains.left, channel.gains.right, channel.lastCursor, wav.frameCount,
			SampleSeconds(channel, channel.framesPlayed), channel.looping ? "  loop" : "");
		drawList->AddText(position, IM_COL32(255, 255, 255, 255), text);
		position.y += lineHeight;
	}
}

void Sound_SetListener(Vec3f origin, Vec3f forward, Vec3f right, Vec3f up)
{
	// Applied to every channel on the next Sound_Update, once per frame
	g_listener.origin = origin;
	g_listener.forward = forward;
	g_listener.right = right;
	g_listener.up = up;
}

void Sound_SetListenerForGame(Vec3f origin, Vec3f forward, Vec3f right)
{
	// EngineAPI has no up vector; for GoldSrc's right-handed axes it is right x forward
	const Vec3f up = {
		right.y * forward.z - right.z * forward.y,
		right.z * forward.x - right.x * forward.z,
		right.x * forward.y - right.y * forward.x };
	Sound_SetListener(origin, forward, right, up);
}

u32 Sound_StopGameChannels()
{
	// The next game.dll (often a hot reload) may come with the files this one was missing
	g_failedSamples.clear();
	u32 count = 0;
	for (Channel& channel : g_channels)
	{
		if (channel.active && channel.gameOwned)
		{
			FreeChannel(channel, "stopped (game unloaded)");
			++count;
		}
	}
	return count;
}

void Sound_Shutdown()
{
	CloseOutput();
	g_sampleByName.clear();
	g_failedSamples.clear();
	g_samples.clear();
}

SoundHandle Sound_PrecacheForGame(const char* name)
{
	const int index = FindOrLoadSample(name, false);
	return index >= 0 ? static_cast<SoundHandle>(index + 1) : INVALID_HANDLE;
}

SoundChannelHandle Sound_EmitForGame(SoundHandle sound, Vec3f origin, f32 volume, f32 attenuation, u32 flags)
{
	if (sound == INVALID_HANDLE || sound > g_samples.size())
	{
		return INVALID_HANDLE;
	}
	return StartSound(static_cast<int>(sound - 1u), origin, volume, attenuation, flags, true);
}

void Sound_StopForGame(SoundChannelHandle handle)
{
	if (Channel* channel = LookupChannel(handle))
	{
		FreeChannel(*channel, "stopped");
	}
}
