#include "AppContext.h"
#include "api.h"
#include <defines.h>

extern "C" {
DLL_EXPORT bool InitTriangle(AppContext& app);
DLL_EXPORT void RenderTriangle(AppContext& app);
DLL_EXPORT void ShutdownTriangle(void);
}

EngineAPI* api = nullptr;

extern "C" __declspec(dllexport) void SetEngineAPI(EngineAPI* engineApi)
{
    api = engineApi;
}

extern "C" __declspec(dllexport) int WINAPI EntryGame(
	HINSTANCE hInstance,
	HINSTANCE hPrevInstance,
	LPSTR lpCmdLine,
	int nShowCmd,
	EngineAPI* engineApi)
{
	(void)hInstance;
	(void)hPrevInstance;
	(void)lpCmdLine;
	(void)nShowCmd;

	api = engineApi;

	if (!api || !api->appcontext_s || !api->appcontext_s->device)
	{
		return -1;
	}

	AppContext& app = *api->appcontext_s;

	if (!InitTriangle(app))
	{
		ShutdownTriangle();
		if (api->ShutdownApp_a)
		{
			api->ShutdownApp_a(app);
		}
		return -1;
	}

	ShutdownTriangle();
	return 0;
}