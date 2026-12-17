#include "ChangeLevel.h"
#include "Console.h"
#include "Entity.h"
#include "FileSystem.h"
#include "GameModule.h"
#include "Log.h"
#include "Map.h"
#include "Player.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	struct PendingChange
	{
		std::string fromMap; // the map the request was made on
		unsigned fromMapChange = 0; // Map_GetChangeCount() then: a reload of the same map is another map
		std::string map;
		std::string landmark;
		std::string changeTarget;
		float changeDelay = 0.0f;
	};

	bool g_hasPending = false;
	PendingChange g_pending;

	// GoldSrc's FindLandmark: the first entity of that name that is an info_landmark
	bool FindLandmark(const std::string& name, float outOrigin[3])
	{
		if (name.empty())
			return false;
		for (Entity* entity = Entity_FindByTargetname(nullptr, name.c_str()); entity; entity = Entity_FindByTargetname(entity, name.c_str()))
		{
			if (_stricmp(entity->classname.c_str(), "info_landmark") == 0)
			{
				for (int i = 0; i < 3; ++i)
					outOrigin[i] = entity->origin[i];
				return true;
			}
		}
		return false;
	}
}

bool ChangeLevel_Request(const char* map, const char* landmark, const char* changeTarget, float changeDelay)
{
	const MapData* current = Map_GetCurrent();
	if (!current)
	{
		Log_Write(LogLevel::Warning, "changelevel: no map is loaded (use map)");
		return false;
	}
	const std::string name = Map_BaseName(map);
	if (name.empty())
	{
		Log_Write(LogLevel::Warning, "changelevel: no map name given");
		return false;
	}
	if (g_hasPending)
	{
		// The first one wins (two triggers touched in one frame)
		Log_Printf(LogLevel::Warning, "changelevel: a change to %s is already waiting", g_pending.map.c_str());
		return false;
	}
	const std::string path = "maps/" + name + ".bsp";
	if (!FS_Exists(path.c_str()))
	{
		Log_Printf(LogLevel::Error, "changelevel: %s not found (\"maps\" lists the maps)", path.c_str());
		return false;
	}
	g_pending = PendingChange();
	g_pending.fromMap = current->name;
	g_pending.fromMapChange = Map_GetChangeCount();
	g_pending.map = name;
	g_pending.landmark = landmark ? landmark : "";
	g_pending.changeTarget = changeTarget ? changeTarget : "";
	g_pending.changeDelay = changeDelay;
	g_hasPending = true;
	return true;
}

bool ChangeLevel_IsPending()
{
	return g_hasPending;
}

bool ChangeLevelApi_Request(const char* map, const char* landmark)
{
	return ChangeLevel_Request(map, landmark, "", 0.0f);
}

void ChangeLevel_RunPending()
{
	if (!g_hasPending)
		return;
	const PendingChange change = g_pending;
	g_hasPending = false;
	g_pending = PendingChange();

	// A map command since the request made it meaningless: its landmark and the player's place
	// were on the other map, even when that was the same map loaded again
	if (!Map_GetCurrent() || Map_GetChangeCount() != change.fromMapChange)
		return;

	float playerOrigin[3] = {};
	Player_SaveForLevelChange(playerOrigin);
	float oldLandmark[3] = {};
	const bool hasOldLandmark = FindLandmark(change.landmark, oldLandmark);
	if (!change.landmark.empty() && !hasOldLandmark)
	{
		Log_Printf(LogLevel::Warning, "changelevel: %s has no info_landmark named \"%s\"", change.fromMap.c_str(), change.landmark.c_str());
	}

	Log_Printf(LogLevel::Info, "Changing level: %s -> %s", change.fromMap.c_str(), change.map.c_str());
	if (!Map_Load(change.map.c_str()))
	{
		// Map_Load logged why. A map that did not parse leaves the old one running, but one whose
		// renderer data could not be built fails after the old map was unloaded: the game has to
		// hear that its map and every entity handle are gone.
		if (!Map_GetCurrent())
		{
			Log_Printf(LogLevel::Error, "changelevel: %s was unloaded and %s could not be loaded; no map is loaded", change.fromMap.c_str(), change.map.c_str());
			GameHost_LevelChanged(change.fromMap.c_str(), "", "");
		}
		return;
	}

	float newLandmark[3] = {};
	std::string arrivedBy;
	if (hasOldLandmark && FindLandmark(change.landmark, newLandmark))
	{
		float origin[3];
		for (int i = 0; i < 3; ++i)
			origin[i] = newLandmark[i] + (playerOrigin[i] - oldLandmark[i]);
		Player_RestoreAfterLevelChange(origin);
		arrivedBy = change.landmark;
		Log_Printf(LogLevel::Info, "Arrived on %s by landmark \"%s\": player %.2f %.2f %.2f (was %.2f %.2f %.2f on %s)",
			change.map.c_str(), change.landmark.c_str(), origin[0], origin[1], origin[2],
			playerOrigin[0], playerOrigin[1], playerOrigin[2], change.fromMap.c_str());
	}
	else
	{
		if (hasOldLandmark)
		{
			Log_Printf(LogLevel::Warning, "changelevel: %s has no info_landmark named \"%s\"", change.map.c_str(), change.landmark.c_str());
		}
		Log_Printf(LogLevel::Info, "Arrived on %s at info_player_start", change.map.c_str());
	}

	GameHost_LevelChanged(change.fromMap.c_str(), change.map.c_str(), arrivedBy.c_str());

	if (!change.changeTarget.empty())
	{
		// GoldSrc's CFireAndDie: its think fires the target on the new map's first tick, through
		// "delay" like any target, so a changedelay waits after that
		char delay[32];
		std::snprintf(delay, sizeof(delay), "%g", change.changeDelay);
		Entity_SpawnFromKeys({ { "classname", "fireanddie" }, { "target", change.changeTarget }, { "delay", delay } });
	}
}

void ChangeLevel_RegisterCommands(Console& console)
{
	console.RegisterCommand("changelevel", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: changelevel <map> [landmark] (keeps the player's place relative to the info_landmark of that name)");
				return;
			}
			ChangeLevel_Request(args[1].c_str(), args.size() > 2 ? args[2].c_str() : "", "", 0.0f);
		}, "Go to another map keeping the player's state: changelevel <map> [landmark]");
}
