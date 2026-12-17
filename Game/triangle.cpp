#include "api.h"

#include <cmath>
#include <cstdio>
#include <vector>

void ShutdownTriangle();

namespace
{
	// The engine owns the GPU resources; the game only keeps handles and animation state.
	SpriteHandle g_sprite = INVALID_HANDLE;
	TextureHandle g_fallbackTexture = INVALID_HANDLE;
	u32 g_frameCount = 0;
	u32 g_imageWidth = 0;
	u32 g_imageHeight = 0;
	u32 g_currentFrame = 0;
	float g_frameTimer = 0.0f;

	// Test content picked from the console or command line (+game_sprite x.spr etc.), so every
	// sprite format and WAD texture can be checked without rebuilding the game
	TextureHandle g_backgroundTexture = INVALID_HANDLE;
	TextureHandle g_wadTexture = INVALID_HANDLE;
	SoundChannelHandle g_soundChannel = INVALID_HANDLE;

	// A studio model the game places in the world (game_model) and turns around its up axis
	ModelHandle g_model = INVALID_HANDLE;
	ModelInstanceHandle g_modelInstance = INVALID_HANDLE;
	float g_modelYaw = 0.0f;
	constexpr float kModelTurnSpeed = 45.0f; // degrees per second

	TextureHandle CreateTestTexture()
	{
		const u32 width = 64;
		const u32 height = 64;
		std::vector<u8> indices(static_cast<size_t>(width) * height);
		u8 palette[256 * 3] = {};

		// Index 0 = warm GoldSrc-style stone gray, Index 1 = rust orange
		palette[0 * 3 + 0] = 138; palette[0 * 3 + 1] = 134; palette[0 * 3 + 2] = 126;
		palette[1 * 3 + 0] = 196; palette[1 * 3 + 1] = 112; palette[1 * 3 + 2] = 54;

		for (u32 y = 0; y < height; ++y)
		{
			for (u32 x = 0; x < width; ++x)
			{
				const u8 cell = ((x / 8u) + (y / 8u)) & 1u;
				indices[static_cast<size_t>(y) * width + x] = cell;
			}
		}

		return api->CreateTextureIndexed8_a(width, height, indices.data(), palette, false);
	}

	// Game messages go through the engine logger (log file, debugger, console window, in-game console)
	void GamePrint(const char* msg, SysErrCode code)
	{
		if (api && api->Print_a)
		{
			api->Print_a(msg, code);
		}
	}

	void FreeSprite()
	{
		if (g_sprite != INVALID_HANDLE)
		{
			api->FreeSprite_a(g_sprite);
			g_sprite = INVALID_HANDLE;
		}
		if (g_fallbackTexture != INVALID_HANDLE)
		{
			api->FreeTexture_a(g_fallbackTexture);
			g_fallbackTexture = INVALID_HANDLE;
		}
		g_frameCount = 0;
		g_currentFrame = 0;
		g_frameTimer = 0.0f;
	}

	// Loads the sprite named by game_sprite, or the fallback checker texture if it is missing
	bool LoadSprite()
	{
		FreeSprite();

		char sprPath[260] = {};
		api->GetCvarString_a("game_sprite", sprPath, sizeof(sprPath));

		SpriteInfo info = {};
		g_sprite = api->LoadSprite_a(sprPath);
		if (g_sprite != INVALID_HANDLE && api->GetSpriteInfo_a(g_sprite, &info) && info.frameCount > 0)
		{
			char msg[384];
			std::snprintf(msg, sizeof(msg), "Loaded %s: %u frames, fmt=%u", sprPath, info.frameCount, info.texFormat);
			GamePrint(msg, SYS_OK);

			g_frameCount = info.frameCount;
			g_imageWidth = info.maxWidth;
			g_imageHeight = info.maxHeight;
		}
		else
		{
			char msg[384];
			std::snprintf(msg, sizeof(msg), "%s not loaded, using fallback test texture", sprPath);
			GamePrint(msg, SYS_WARNING);
			g_fallbackTexture = CreateTestTexture();
			if (g_fallbackTexture == INVALID_HANDLE)
			{
				GamePrint("Failed creating fallback texture", SYS_ERROR);
				return false;
			}
			g_frameCount = 1;
			api->GetTextureSize_a(g_fallbackTexture, &g_imageWidth, &g_imageHeight);
		}
		return true;
	}

	// game_wadtexture is "<wad file> <texture name>", just "<texture name>" to search the
	// mounted WADs (wad_add), or empty for none
	void LoadWadTexture()
	{
		if (g_wadTexture != INVALID_HANDLE)
		{
			api->FreeTexture_a(g_wadTexture);
			g_wadTexture = INVALID_HANDLE;
		}

		char value[300] = {};
		api->GetCvarString_a("game_wadtexture", value, sizeof(value));
		char wadPath[260] = {};
		char textureName[32] = {};
		const int fields = sscanf_s(value, "%259s %31s", wadPath, static_cast<unsigned>(sizeof(wadPath)),
			textureName, static_cast<unsigned>(sizeof(textureName)));
		if (fields == 2)
		{
			g_wadTexture = api->LoadWad3TextureByName_a(wadPath, textureName);
		}
		else if (fields == 1)
		{
			// The only word is the texture name
			g_wadTexture = api->LoadWad3TextureByName_a(nullptr, wadPath);
		}
	}

	void FreeModel()
	{
		if (g_modelInstance != INVALID_HANDLE)
		{
			api->FreeModelInstance_a(g_modelInstance);
			g_modelInstance = INVALID_HANDLE;
		}
		if (g_model != INVALID_HANDLE)
		{
			api->FreeModel_a(g_model);
			g_model = INVALID_HANDLE;
		}
	}

	// Plays game_model_sequence from its first frame, if the model has it
	void ApplyModelSequence()
	{
		ModelInfo info = {};
		if (g_modelInstance == INVALID_HANDLE || !api->GetModelInfo_a(g_model, &info))
		{
			return;
		}
		const i32 sequence = api->GetCvarInt_a("game_model_sequence");
		ModelSequenceInfo sequenceInfo = {};
		if (sequence < 0 || !api->GetModelSequenceInfo_a(g_model, static_cast<u32>(sequence), &sequenceInfo))
		{
			char msg[128];
			std::snprintf(msg, sizeof(msg), "game_model_sequence: the model has sequences 0 to %u", info.sequenceCount - 1);
			GamePrint(msg, SYS_WARNING);
			return;
		}
		api->SetModelInstanceSequence_a(g_modelInstance, sequence, 0.0f, 1.0f);
	}

	// Loads game_model and puts it at game_model_origin, or removes it when the cvar is empty
	void LoadModel()
	{
		FreeModel();
		char path[260] = {};
		api->GetCvarString_a("game_model", path, sizeof(path));
		if (path[0] == '\0')
		{
			return;
		}
		g_model = api->LoadModel_a(path);
		if (g_model == INVALID_HANDLE)
		{
			return; // The engine logged why
		}
		const f32 origin[3] = {};
		const f32 angles[3] = { 0.0f, g_modelYaw, 0.0f };
		g_modelInstance = api->SpawnModelInstance_a(g_model, origin, angles);
		ApplyModelSequence();
	}

	void OnModelChanged(const char*, const char*, void*)
	{
		LoadModel();
	}

	void OnModelSequenceChanged(const char*, const char*, void*)
	{
		ApplyModelSequence();
	}

	void StopGameSound()
	{
		if (g_soundChannel != INVALID_HANDLE)
		{
			api->StopSound_a(g_soundChannel);
			g_soundChannel = INVALID_HANDLE;
		}
	}

	// game_sound is "<sound> [x y z]": that sound loops at that world position (default: at the
	// listener), with normal attenuation, through the same EngineAPI calls entities will use
	void PlayGameSound()
	{
		StopGameSound();

		char value[300] = {};
		api->GetCvarString_a("game_sound", value, sizeof(value));
		char name[260] = {};
		Vec3f origin = { 0.0f, 0.0f, 0.0f };
		if (sscanf_s(value, "%259s %f %f %f", name, static_cast<unsigned>(sizeof(name)), &origin.x, &origin.y, &origin.z) < 1)
		{
			return;
		}
		const SoundHandle sound = api->PrecacheSound_a(name);
		if (sound == INVALID_HANDLE)
		{
			return;
		}
		g_soundChannel = api->EmitSound_a(sound, origin, 1.0f, ATTN_NORM, SOUND_LOOP);
		char msg[384];
		std::snprintf(msg, sizeof(msg), "game_sound: %s at (%.0f %.0f %.0f)%s", name, origin.x, origin.y, origin.z,
			g_soundChannel != INVALID_HANDLE ? "" : " not started, no free channel");
		GamePrint(msg, g_soundChannel != INVALID_HANDLE ? SYS_OK : SYS_WARNING);
	}

	void OnSoundChanged(const char*, const char*, void*)
	{
		PlayGameSound();
	}

	void OnSpriteChanged(const char*, const char*, void*)
	{
		LoadSprite();
	}

	void OnWadTextureChanged(const char*, const char*, void*)
	{
		LoadWadTexture();
	}
}

bool InitTriangle()
{
	g_currentFrame = 0;
	g_frameTimer = 0.0f;

	// Game-side cvar: lives in the engine console and config.cfg like the engine's own
	api->RegisterCvar_a("game_sprite_scale", "0.5", CVAR_ARCHIVE,
		"Sprite height as a fraction of the screen height", nullptr, nullptr);
	api->RegisterCvar_a("game_sprite", "fire.spr", CVAR_NONE,
		"Sprite file drawn in the middle of the screen", OnSpriteChanged, nullptr);
	api->RegisterCvar_a("game_background", "0", CVAR_NONE,
		"1 = draw a checkerboard behind the sprite, to see how it blends", nullptr, nullptr);
	api->RegisterCvar_a("game_wadtexture", "", CVAR_NONE,
		"\"<wad file> <texture>\" (or just \"<texture>\" from the mounted WADs) drawn at full, 1/2, 1/4 and 1/8 size (mip 0 to 3)",
		OnWadTextureChanged, nullptr);
	api->RegisterCvar_a("game_model", "", CVAR_NONE,
		"Studio model the game places at game_model_origin and turns, e.g. models/oldsrc_test.mdl (empty = none)",
		OnModelChanged, nullptr);
	api->RegisterCvar_a("game_model_origin", "0 0 0", CVAR_NONE, "Where game_model stands: \"x y z\"", nullptr, nullptr);
	api->RegisterCvar_a("game_model_sequence", "0", CVAR_NONE, "Sequence game_model plays", OnModelSequenceChanged, nullptr);
	api->RegisterCvar_a("game_sound", "", CVAR_NONE,
		"\"<sound> [x y z]\": loop that sound at that position (default 0 0 0), empty = none",
		OnSoundChanged, nullptr);

	if (!LoadSprite())
	{
		ShutdownTriangle();
		return false;
	}
	LoadWadTexture();
	LoadModel();
	// After a hot reload the cvar still holds the sound the old game.dll was playing
	PlayGameSound();

	return true;
}

// Fixed-rate game tick from the engine
void UpdateTriangle(float dt)
{
	if (g_sprite != INVALID_HANDLE && g_frameCount > 1u)
	{
		g_frameTimer += dt;
		float interval = api->GetSpriteFrameInterval_a(g_sprite, g_currentFrame);
		while (interval > 0.0f && g_frameTimer >= interval)
		{
			g_frameTimer -= interval;
			g_currentFrame = (g_currentFrame + 1u) % g_frameCount;
			interval = api->GetSpriteFrameInterval_a(g_sprite, g_currentFrame);
		}
	}

	if (g_modelInstance != INVALID_HANDLE)
	{
		g_modelYaw = std::fmod(g_modelYaw + kModelTurnSpeed * dt, 360.0f);
		char value[128] = {};
		api->GetCvarString_a("game_model_origin", value, sizeof(value));
		f32 origin[3] = {};
		sscanf_s(value, "%f %f %f", &origin[0], &origin[1], &origin[2]);
		const f32 angles[3] = { 0.0f, g_modelYaw, 0.0f };
		api->SetModelInstanceTransform_a(g_modelInstance, origin, angles, 1.0f);
	}
}

void RenderTriangle(float alpha)
{
	(void)alpha; // Sprite frames switch discretely, nothing to interpolate

	// Centered, game_sprite_scale of the screen tall, keeping the image's aspect ratio
	i32 screenWidth = 0;
	i32 screenHeight = 0;
	api->GetScreenSize_a(&screenWidth, &screenHeight);
	if (screenWidth <= 0 || screenHeight <= 0 || g_imageWidth == 0 || g_imageHeight == 0)
	{
		return;
	}

	const float h = screenHeight * api->GetCvarFloat_a("game_sprite_scale");
	const float w = h * static_cast<float>(g_imageWidth) / static_cast<float>(g_imageHeight);
	const float x = (screenWidth - w) * 0.5f;
	const float y = (screenHeight - h) * 0.5f;
	const Color4f white = { 1.0f, 1.0f, 1.0f, 1.0f };

	if (api->GetCvarBool_a("game_background"))
	{
		if (g_backgroundTexture == INVALID_HANDLE)
		{
			g_backgroundTexture = CreateTestTexture();
		}
		api->DrawTexture_a(g_backgroundTexture, 0.0f, 0.0f, static_cast<f32>(screenWidth), static_cast<f32>(screenHeight), white);
	}

	if (g_sprite != INVALID_HANDLE)
	{
		api->DrawSprite_a(g_sprite, g_currentFrame, x, y, w, h, white);
	}
	else
	{
		api->DrawTexture_a(g_fallbackTexture, x, y, w, h, white);
	}

	// Along the bottom-left, each half the size of the previous one so the GPU picks mip 0..3
	u32 wadWidth = 0;
	u32 wadHeight = 0;
	if (g_wadTexture != INVALID_HANDLE && api->GetTextureSize_a(g_wadTexture, &wadWidth, &wadHeight))
	{
		float wadX = 8.0f;
		for (u32 level = 0; level < 4u; ++level)
		{
			const float scale = 1.0f / static_cast<float>(1u << level);
			const float tw = wadWidth * scale;
			const float th = wadHeight * scale;
			api->DrawTexture_a(g_wadTexture, wadX, screenHeight - th - 8.0f, tw, th, white);
			wadX += tw + 8.0f;
		}
	}
}

void ShutdownTriangle()
{
	StopGameSound();
	FreeSprite();
	FreeModel();
	if (g_backgroundTexture != INVALID_HANDLE)
	{
		api->FreeTexture_a(g_backgroundTexture);
		g_backgroundTexture = INVALID_HANDLE;
	}
	if (g_wadTexture != INVALID_HANDLE)
	{
		api->FreeTexture_a(g_wadTexture);
		g_wadTexture = INVALID_HANDLE;
	}
}
