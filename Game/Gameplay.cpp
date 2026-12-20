#include "Gameplay.h"
#include "ConfigFiles.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern EngineAPI* api;

namespace
{
	constexpr u32 kPlayerIndex = 1;

	bool g_noTarget = false;
	bool g_godApplied = false;
	EntityHandle g_player = INVALID_HANDLE;
	bool g_wasDead = false;
	double g_deathTime = 0.0;
	bool g_restartRequested = false;
	bool g_restartFlag = false;
	double g_restartAt = 0.0;

	float PlayerHealth(EntityHandle player)
	{
		char text[32] = {};
		return api->GetEntityKeyValue_a(player, "health", text, sizeof(text)) ? static_cast<float>(std::atof(text)) : 0.0f;
	}

	void SetGod(EntityHandle player, bool on)
	{
		api->SetEntityKeyValue_a(player, "godmode", on ? "1" : "0");
		g_godApplied = on;
	}
}

bool Gameplay_Init()
{
	// god and notarget are cheats like give: the console needs sv_cheats 1, the debug panel sets them directly
	api->RegisterCvar_a("god", "0", CVAR_CHEAT, "The player takes no damage", [](const char*, const char*, void*) {}, nullptr);
	api->RegisterCvar_a("notarget", "0", CVAR_CHEAT, "Monsters neither see nor hear the player", [](const char*, const char*, void*) {}, nullptr);
	return true;
}

bool Gameplay_NoTarget()
{
	return g_noTarget;
}

float Gameplay_RestartCountdown()
{
	if (!g_wasDead || g_restartRequested || !Game_Settings().restartOnDeath)
		return 0.0f;
	return static_cast<float>(std::max(0.0, g_restartAt - api->GetEntityTime_a()));
}

bool Gameplay_TakeRestartFlag()
{
	const bool flag = g_restartFlag;
	g_restartFlag = false;
	return flag;
}

bool Gameplay_GiveHealth(float amount)
{
	const EntityHandle player = api->GetEntityByIndex_a(kPlayerIndex);
	if (player == INVALID_HANDLE || !(amount > 0.0f))
		return false;
	const float health = PlayerHealth(player);
	const float maxHealth = Game_Settings().maxHealth;
	if (health <= 0.0f || health >= maxHealth)
		return false;
	char text[32];
	std::snprintf(text, sizeof(text), "%g", std::min(maxHealth, health + amount));
	api->SetEntityKeyValue_a(player, "health", text);
	return true;
}

void Gameplay_LevelChanged(const char* previousMap, const char* map)
{
	g_player = INVALID_HANDLE;
	g_wasDead = false;
	g_godApplied = false;
	if (g_restartRequested && map && std::strcmp(previousMap, map) == 0)
		g_restartFlag = true;
	g_restartRequested = false;
}

void Gameplay_Update(float)
{
	g_noTarget = api->GetCvarInt_a("notarget") != 0;
	const EntityHandle player = api->GetEntityByIndex_a(kPlayerIndex);
	if (player == INVALID_HANDLE)
	{
		g_player = INVALID_HANDLE;
		return;
	}
	const double now = api->GetEntityTime_a();
	if (player != g_player)
	{
		// A new map, so a new player entity: nothing it did before counts, but the switches stay
		g_player = player;
		g_wasDead = false;
		g_godApplied = false;
	}
	const bool god = api->GetCvarInt_a("god") != 0;
	if (god != g_godApplied)
		SetGod(player, god);

	char deadFlag[16] = {};
	const bool dead = api->GetEntityKeyValue_a(player, "deadflag", deadFlag, sizeof(deadFlag)) && std::atoi(deadFlag) != 0;
	if (dead && !g_wasDead)
	{
		g_wasDead = true;
		g_deathTime = now;
		g_restartAt = now + Game_Settings().restartDelaySeconds;
		g_restartRequested = false;
	}
	else if (!dead)
	{
		g_wasDead = false;
	}
	if (!dead || g_restartRequested || !Game_Settings().restartOnDeath || now < g_restartAt)
		return;

	// The map starts over, as a game with no save does after a death: a level change to the same
	// map without a landmark puts the player at the start again
	char map[96] = {};
	if (api->GetMapName_a(map, sizeof(map)) == 0)
		return;
	if (api->ChangeLevel_a(map, ""))
	{
		g_restartRequested = true;
		char text[160];
		std::snprintf(text, sizeof(text), "The player died %.1f s ago: restarting %s", now - g_deathTime, map);
		api->Print_a(text, SYS_OK);
	}
}
