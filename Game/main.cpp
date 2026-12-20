#include "api.h"
#include "Ai.h"
#include "ConfigFiles.h"
#include "Gameplay.h"
#include "weapons.h"
#include <defines.h>

#include <cstdio>

EngineAPI* api = nullptr;

// The sprite demo in triangle.cpp is the current game content.
bool InitTriangle();
void UpdateTriangle(float dt);
void RenderTriangle(float alpha);
void ShutdownTriangle();
// The game's entity classes, in entities.cpp
bool RegisterGameEntities();

extern "C" DLL_EXPORT void GetGameInfo(GameInfo* outInfo)
{
	outInfo->apiVersion = ENGINE_API_VERSION;
	outInfo->engineApiSize = sizeof(EngineAPI);
}

extern "C" DLL_EXPORT bool Game_Init(EngineAPI* engineApi)
{
	api = engineApi;
	if (!api)
	{
		return false;
	}
	if (!RegisterGameEntities())
	{
		api->Print_a("Could not register the game's entity classes", SYS_ERROR);
		return false;
	}
	if (!Weapons_Init())
	{
		api->Print_a("Could not set up the weapons", SYS_ERROR);
		return false;
	}
	// The AI first (its tables are what the config files change), then the files, then the monster
	// classes: they are registered with the numbers the files gave
	if (!Ai_Init() || !ConfigFiles_Init() || !Ai_RegisterMonsterClasses())
	{
		api->Print_a("Could not set up the monster AI", SYS_ERROR);
		return false;
	}
	if (!Gameplay_Init())
	{
		api->Print_a("Could not set up the player rules", SYS_ERROR);
		return false;
	}
	return InitTriangle();
}

// Game logic: called at a fixed rate (dt is always the same), possibly several times per frame
extern "C" DLL_EXPORT void Game_Update(float dt)
{
	UpdateTriangle(dt);
	ConfigFiles_Update(dt);
	Gameplay_Update(dt);
	Weapons_Update(dt);
	Ai_Update(dt);
}

// Drawing: once per rendered frame. alpha (0..1) is how far real time is past the last update,
// for interpolating moving things between their previous and current state.
extern "C" DLL_EXPORT void Game_Render(float alpha)
{
	RenderTriangle(alpha);
	Weapons_Render();
	Ai_Render();
}

extern "C" DLL_EXPORT void Game_Shutdown()
{
	ConfigFiles_Shutdown();
	Ai_Shutdown();
	Weapons_Shutdown();
	ShutdownTriangle();
}

// Optional: the engine calls it after a level change placed the player on the new map. Entity
// handles kept from the old map are stale now; this demo game keeps none, it only reports it.
extern "C" DLL_EXPORT void Game_LevelChanged(const char* previousMap, const char* map, const char* landmark)
{
	Gameplay_LevelChanged(previousMap, map);
	Weapons_LevelChanged();
	if (Gameplay_TakeRestartFlag())
		Weapons_Reset();
	Ai_LevelChanged();
	char text[256];
	if (map[0] == '\0')
		std::snprintf(text, sizeof(text), "Game: left %s, but the next map could not be loaded", previousMap);
	else if (landmark[0] != '\0')
		std::snprintf(text, sizeof(text), "Game: level changed from %s to %s by landmark %s", previousMap, map, landmark);
	else
		std::snprintf(text, sizeof(text), "Game: level changed from %s to %s, started at info_player_start", previousMap, map);
	api->Print_a(text, SYS_OK);
}
