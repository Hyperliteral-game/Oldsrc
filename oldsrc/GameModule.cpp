#include "GameModule.h"
#include "Log.h"

bool GameModule_Load(GameModule& module, const wchar_t* dllPath)
{
	module = GameModule{};

	HMODULE dll = LoadLibraryW(dllPath);
	if (!dll)
	{
		Log_Printf(LogLevel::Error, "Failed to load %ls (error %lu)", dllPath, GetLastError());
		return false;
	}

	// Check the version before touching anything else: a game built against another
	// EngineAPI layout would read the wrong function pointers and crash later.
	auto getInfo = reinterpret_cast<GetGameInfoFunc>(GetProcAddress(dll, "GetGameInfo"));
	if (!getInfo)
	{
		Log_Printf(LogLevel::Error, "%ls has no GetGameInfo export; it was built for an older engine, rebuild Game", dllPath);
		FreeLibrary(dll);
		return false;
	}

	GameInfo info = {};
	getInfo(&info);
	if (info.apiVersion != ENGINE_API_VERSION || info.engineApiSize != sizeof(EngineAPI))
	{
		Log_Printf(LogLevel::Error,
			"%ls was built against engine API version %u (EngineAPI %u bytes), this engine is version %u (%u bytes); rebuild Game",
			dllPath, info.apiVersion, info.engineApiSize,
			ENGINE_API_VERSION, static_cast<u32>(sizeof(EngineAPI)));
		FreeLibrary(dll);
		return false;
	}

	module.init = reinterpret_cast<GameInitFunc>(GetProcAddress(dll, "Game_Init"));
	module.frame = reinterpret_cast<GameFrameFunc>(GetProcAddress(dll, "Game_Frame"));
	module.shutdown = reinterpret_cast<GameShutdownFunc>(GetProcAddress(dll, "Game_Shutdown"));
	if (!module.init || !module.frame || !module.shutdown)
	{
		Log_Printf(LogLevel::Error, "%ls is missing Game_Init, Game_Frame or Game_Shutdown", dllPath);
		FreeLibrary(dll);
		module = GameModule{};
		return false;
	}

	module.dll = dll;
	return true;
}

void GameModule_Unload(GameModule& module)
{
	if (module.dll)
	{
		FreeLibrary(module.dll);
	}
	module = GameModule{};
}
