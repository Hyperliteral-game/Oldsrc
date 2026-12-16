#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <api.h>

// A loaded game.dll with its exports resolved and its API version checked.
struct GameModule
{
	HMODULE dll = nullptr;
	GameInitFunc init = nullptr;
	GameFrameFunc frame = nullptr;
	GameShutdownFunc shutdown = nullptr;
};

// Loads the dll, resolves every export and compares its GameInfo with this engine.
// On any failure the reason is logged, nothing stays loaded and false is returned.
bool GameModule_Load(GameModule& module, const wchar_t* dllPath);
void GameModule_Unload(GameModule& module);
