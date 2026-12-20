#include "ConfigFiles.h"
#include "Ai.h"
#include "Monster.h"
#include "weapons.h"

#include <cstdio>
#include <cstring>
#include <vector>

extern EngineAPI* api;

namespace
{
	constexpr u32 kMaxFileBytes = 64 * 1024;        // a config file larger than this is cut and said so
	constexpr double kPollSeconds = 0.5;

	WeaponSet g_weapons;
	GameSettings g_settings;
	u64 g_fileTime[kConfigFileCount] = {};
	bool g_fileSeen[kConfigFileCount] = {};
	double g_nextPoll = 0.0;
	bool g_started = false;

	void LogProblem(void*, const char* message)
	{
		char text[400];
		std::snprintf(text, sizeof(text), "config: %s", message);
		api->Print_a(text, SYS_WARNING);
	}

	GameConfigTargets Targets()
	{
		GameConfigTargets targets;
		targets.weapons = &g_weapons;
		targets.monsters = &Ai_ClassSet();
		targets.relations = &Ai_RelationsForEdit();
		targets.game = &g_settings;
		return targets;
	}

	// Reads and applies one file. Returns false when it does not exist (the defaults stay).
	bool LoadFile(ConfigFile file, const GameConfigTargets& targets)
	{
		const char* name = GameConfig_FileName(file);
		const int index = static_cast<int>(file);
		u64 time = 0;
		g_fileSeen[index] = api->GetFileTime_a(name, &time);
		g_fileTime[index] = g_fileSeen[index] ? time : 0;
		if (!g_fileSeen[index])
			return false;
		std::vector<char> text(kMaxFileBytes + 1);
		const u32 length = api->ReadTextFile_a(name, text.data(), static_cast<u32>(text.size()));
		if (length == 0)
			return true; // an empty file changes nothing
		if (length >= kMaxFileBytes)
		{
			char message[160];
			std::snprintf(message, sizeof(message), "config: %s is longer than %u bytes, the rest is ignored", name, kMaxFileBytes);
			api->Print_a(message, SYS_WARNING);
		}
		const ConfigStats stats = GameConfig_Apply(file, text.data(), length, targets, LogProblem, nullptr);
		char message[200];
		std::snprintf(message, sizeof(message), "config: %s: %d entries, %d rejected", name, stats.entries, stats.rejected);
		api->Print_a(message, stats.rejected > 0 ? SYS_WARNING : SYS_OK);
		return true;
	}

	void ReloadCommand(i32, const char* const*)
	{
		ConfigFiles_Reload();
	}

	// One slider for each number a block can change that makes sense to move while playing
	void RegisterTunables(const GameConfigTargets& targets)
	{
		api->ClearTunables_a();
		static FieldSet fields; // the entries hold only addresses of live objects, so one set is enough per block
		for (int f = 0; f < kConfigFileCount; ++f)
		{
			const ConfigFile file = static_cast<ConfigFile>(f);
			for (int b = 0; b < GameConfig_BlockCount(file); ++b)
			{
				const char* block = GameConfig_BlockName(file, b);
				if (!GameConfig_BuildBlock(file, block, targets, fields))
					continue;
				for (int i = 0; i < fields.Count(); ++i)
				{
					const ConfigField& field = fields.At(i);
					if (!field.tunable)
						continue;
					const bool isDouble = field.type == FieldType::Double;
					if (field.type == FieldType::Float || isDouble)
						api->RegisterTunable_a(block, field.key, isDouble ? TUNABLE_DOUBLE : TUNABLE_FLOAT, field.target, field.minValue, field.maxValue);
				}
			}
		}
	}
}

const GameSettings& Game_Settings() { return g_settings; }
WeaponSet& Game_Weapons() { return g_weapons; }

void ConfigFiles_Reload()
{
	const GameConfigTargets targets = Targets();
	GameConfig_ResetToDefaults(targets);
	int found = 0;
	for (int f = 0; f < kConfigFileCount; ++f)
	{
		if (LoadFile(static_cast<ConfigFile>(f), targets))
			++found;
	}
	if (found < kConfigFileCount)
		api->Print_a("config: a config file is missing, its built-in values are in use (see docs/config.md)", SYS_WARNING);
	Ai_ClassesChanged();
	Weapons_ConfigChanged();
	g_nextPoll = api->GetEntityTime_a() + kPollSeconds;
}

bool ConfigFiles_Init()
{
	g_started = true;
	ConfigFiles_Reload();
	api->RegisterCommand_a("reload_config", ReloadCommand, "Read config/weapons.cfg, monsters.cfg, relationships.cfg and game.cfg again");
	RegisterTunables(Targets());
	return true;
}

void ConfigFiles_Shutdown()
{
	g_started = false;
	api->ClearTunables_a();
}

void ConfigFiles_Update(float)
{
	if (!g_started)
		return;
	const double now = api->GetEntityTime_a();
	if (now < g_nextPoll && now >= g_nextPoll - kPollSeconds)
		return;
	g_nextPoll = now + kPollSeconds;
	for (int f = 0; f < kConfigFileCount; ++f)
	{
		u64 time = 0;
		const bool exists = api->GetFileTime_a(GameConfig_FileName(static_cast<ConfigFile>(f)), &time);
		if (exists != g_fileSeen[f] || (exists && time != g_fileTime[f]))
		{
			api->Print_a("config: a config file changed, reloading", SYS_OK);
			ConfigFiles_Reload();
			return;
		}
	}
}
