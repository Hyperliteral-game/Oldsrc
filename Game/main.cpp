#include "api.h"
#include <defines.h>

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
	return InitTriangle();
}

// Game logic: called at a fixed rate (dt is always the same), possibly several times per frame
extern "C" DLL_EXPORT void Game_Update(float dt)
{
	UpdateTriangle(dt);
}

// Drawing: once per rendered frame. alpha (0..1) is how far real time is past the last update,
// for interpolating moving things between their previous and current state.
extern "C" DLL_EXPORT void Game_Render(float alpha)
{
	RenderTriangle(alpha);
}

extern "C" DLL_EXPORT void Game_Shutdown()
{
	ShutdownTriangle();
}
