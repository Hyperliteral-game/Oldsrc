#include "api.h"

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
}

bool InitTriangle()
{
	g_currentFrame = 0;
	g_frameTimer = 0.0f;

	// Game-side cvar: lives in the engine console and config.cfg like the engine's own
	api->RegisterCvar_a("game_sprite_scale", "0.5", CVAR_ARCHIVE,
		"Sprite height as a fraction of the screen height", nullptr, nullptr);

	SpriteInfo info = {};
	g_sprite = api->LoadSprite_a("fire.spr");
	if (g_sprite != INVALID_HANDLE && api->GetSpriteInfo_a(g_sprite, &info) && info.frameCount > 0)
	{
		char msg[128];
		std::snprintf(msg, sizeof(msg), "Loaded fire.spr: %u frames, fmt=%u", info.frameCount, info.texFormat);
		GamePrint(msg, SYS_OK);

		g_frameCount = info.frameCount;
		g_imageWidth = info.maxWidth;
		g_imageHeight = info.maxHeight;
	}
	else
	{
		GamePrint("fire.spr not loaded, using fallback test texture", SYS_WARNING);
		g_fallbackTexture = CreateTestTexture();
		if (g_fallbackTexture == INVALID_HANDLE)
		{
			GamePrint("Failed creating fallback texture", SYS_ERROR);
			ShutdownTriangle();
			return false;
		}
		g_frameCount = 1;
		api->GetTextureSize_a(g_fallbackTexture, &g_imageWidth, &g_imageHeight);
	}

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

	if (g_sprite != INVALID_HANDLE)
	{
		api->DrawSprite_a(g_sprite, g_currentFrame, x, y, w, h, white);
	}
	else
	{
		api->DrawTexture_a(g_fallbackTexture, x, y, w, h, white);
	}
}

void ShutdownTriangle()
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
