#include "AppContext.h"
#include "api.h"
#include <defines.h>

EngineAPI* api = nullptr;

// The sprite demo in triangle.cpp is the current game content.
bool InitTriangle(AppContext& app);
void RenderTriangle(AppContext& app, float dt);
void ShutdownTriangle();

extern "C" DLL_EXPORT void GetGameInfo(GameInfo* outInfo)
{
	outInfo->apiVersion = ENGINE_API_VERSION;
	outInfo->engineApiSize = sizeof(EngineAPI);
}

extern "C" DLL_EXPORT bool Game_Init(EngineAPI* engineApi)
{
	api = engineApi;
	if (!api || !api->appcontext_s)
	{
		return false;
	}
	return InitTriangle(*api->appcontext_s);
}

extern "C" DLL_EXPORT void Game_Frame(float dt)
{
	RenderTriangle(*api->appcontext_s, dt);
}

extern "C" DLL_EXPORT void Game_Shutdown()
{
	ShutdownTriangle();
}
