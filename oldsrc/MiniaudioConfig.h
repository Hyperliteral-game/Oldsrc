#pragma once

// Every file that uses miniaudio includes it through here, so the options below are the same
// everywhere: they change the size of miniaudio's structs.
// Sounds are decoded by the engine's own WAV loader (GoldSrc cue points, engine file system),
// so miniaudio's decoders, encoders, generators and resource manager are left out. Only the
// Windows backends are kept, plus the null backend that -nosound uses.
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#define MA_ENABLE_DSOUND
#define MA_ENABLE_WINMM
#define MA_ENABLE_NULL

#include "vendor/miniaudio/miniaudio.h"
