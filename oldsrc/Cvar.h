#pragma once

#include <api.h>

#include <cstdio>
#include <functional>
#include <string>

// Console variables: named string values with a cached float/int form, a default, flags
// (CVAR_ARCHIVE etc. from api.h) and an optional change callback. Names are case-insensitive.
// Main thread only, like the console.
struct Cvar
{
	std::string name;
	std::string defaultValue;
	std::string description;
	std::string value;
	u32 flags = 0;

	// Parsed once per change so per-frame reads (fps_max, r_drawfps) cost nothing
	float floatValue = 0.0f;
	int intValue = 0;

	std::function<void(Cvar&)> onChange;

	// Callback registered by game.dll through EngineAPI. Kept apart from onChange so it can be
	// dropped when the game is unloaded (hot reload) without touching engine callbacks.
	CvarChangedFunc_a gameCallback = nullptr;
	void* gameUserData = nullptr;
};

// Registers a cvar, or returns the existing one (keeping its current value) if the name is taken.
Cvar* Cvar_Register(const char* name, const char* defaultValue, u32 flags, const char* description,
	std::function<void(Cvar&)> onChange = nullptr);

Cvar* Cvar_Find(const char* name);

// fromConsole = typed, exec'd or from the command line: READONLY cvars refuse the change and
// CHEAT cvars need sv_cheats 1. Code can always set. Returns false (reason logged) if refused.
bool Cvar_Set(Cvar& cvar, const char* value, bool fromConsole);
bool Cvar_Set(const char* name, const char* value, bool fromConsole);

float Cvar_GetFloat(const char* name, float fallback = 0.0f);
int Cvar_GetInt(const char* name, int fallback = 0);

// Visits every cvar in name order
void Cvar_ForEach(const std::function<void(const Cvar&)>& visit);

// Writes 'name "value"' for every CVAR_ARCHIVE cvar that the console may set (not CHEAT or
// READONLY), for config.cfg
void Cvar_WriteArchived(FILE* file);

// Forgets callbacks into game.dll before it is unloaded, so none points into a freed module
void Cvar_ClearGameCallbacks();

// EngineAPI implementations (plain C types, see api.h)
bool Cvar_RegisterForGame(const char* name, const char* defaultValue, u32 flags, const char* description,
	CvarChangedFunc_a onChange, void* userData);
bool Cvar_SetForGame(const char* name, const char* value);
f32 Cvar_GetFloatForGame(const char* name);
i32 Cvar_GetIntForGame(const char* name);
bool Cvar_GetBoolForGame(const char* name);
u32 Cvar_GetStringForGame(const char* name, char* outBuffer, u32 bufferSize);
