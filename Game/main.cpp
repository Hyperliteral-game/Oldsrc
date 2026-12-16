#include "api.h"
#include <defines.h>

EngineAPI* api = nullptr;

// The sprite demo in triangle.cpp is the current game content.
bool InitTriangle();
void RenderTriangle(float dt);
void ShutdownTriangle();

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
	return InitTriangle();
}

extern "C" DLL_EXPORT void Game_Frame(float dt)
{
	RenderTriangle(dt);
}

extern "C" DLL_EXPORT void Game_Shutdown()
{
	ShutdownTriangle();
}
