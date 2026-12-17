#pragma once

#include <api.h>

class Console;

// Sound system: WAV files from sound/ through the engine file system, played by miniaudio on a
// fixed set of channels, spatialised like GoldSrc (see SoundSpatial.h) from a single listener.
// Main thread only; miniaudio mixes on its own thread.
//
// -nosound on the command line, or "nosound 1", sends the output to miniaudio's null backend:
// everything plays and advances in real time, but nothing reaches the speakers.

// Registers the sound cvars and opens the output. Call after FS_Init. A missing or broken audio
// device is not fatal: the engine then runs on the null backend.
void Sound_Init(const char* commandLine);
void Sound_RegisterCommands(Console& console);

// Once per frame: re-spatialises every channel for the current listener and frees the channels
// whose sound ended.
void Sound_Update();

// The snd_show overlay; call inside the ImGui frame
void Sound_DrawOverlay();

// Where sounds are heard from (normally the camera): position and unit forward/right/up vectors.
// While a map is loaded the engine sets it from the camera every frame, before the game's tick.
void Sound_SetListener(Vec3f origin, Vec3f forward, Vec3f right, Vec3f up);

// Stops the channels started through EngineAPI, before game.dll is unloaded: a looping sound
// would otherwise play forever with nobody left to stop it. Returns how many were playing.
// Also forgets which sound names failed to load, so the next game.dll tries them again.
u32 Sound_StopGameChannels();

void Sound_Shutdown();

// EngineAPI implementations (plain C types, see api.h)
SoundHandle Sound_PrecacheForGame(const char* name);
SoundChannelHandle Sound_EmitForGame(SoundHandle sound, Vec3f origin, f32 volume, f32 attenuation, u32 flags);
void Sound_StopForGame(SoundChannelHandle channel);
void Sound_SetListenerForGame(Vec3f origin, Vec3f forward, Vec3f right);
