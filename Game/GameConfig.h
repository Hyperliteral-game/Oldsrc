#pragma once

#include "Config.h"
#include "MonsterClasses.h"
#include "WeaponLogic.h"

#include <string>

// What the four config files set, and where each key goes. No engine calls: the config test runs
// the same code on the same tables as the game. Loading the files from disk and watching them for
// changes is in ConfigFiles.cpp.
//
//   config/weapons.cfg        [weapon_crowbar] [weapon_9mmhandgun]
//   config/monsters.cfg       [monster_headcrab] [monster_zombie] [monster_barney] ...
//   config/relationships.cfg  [guard] player ally hostile
//   config/game.cfg           [player] [healthkit] [noise]
//
// Everything has a compiled-in default, so a missing file or a missing key changes nothing.

// Numbers that belong to no weapon or monster
struct GameSettings
{
	float maxHealth = 100.0f;           // health kits stop here; the HUD shows it as the full bar
	bool restartOnDeath = true;         // the map starts over after the player dies
	float restartDelaySeconds = 3.0f;   // from the death to the restart
	float healthKitAmount = 15.0f;      // what an item_healthkit heals
	float footstepRadius = kFootstepRadius;  // how far a full speed step is heard
	float gunshotRadius = kGunshotRadius;
	float combatRadius = kCombatRadius;
	float explosionRadius = kExplosionRadius;
	float crowbarSwingRadius = 240.0f;  // how far a swing of the crowbar is heard
	float footstepMinSpeed = 130.0f;    // slower than this (creeping) makes no noise
	float footstepFullSpeed = 320.0f;   // at this speed a step is as loud as footstepRadius
	float footstepInterval = 0.35f;     // seconds between steps
};

struct WeaponSet
{
	CrowbarSettings crowbar;
	PistolSettings pistol;
};

enum class ConfigFile
{
	Weapons,
	Monsters,
	Relationships,
	Game,
	Count,
};
constexpr int kConfigFileCount = static_cast<int>(ConfigFile::Count);

// The live objects the files write into
struct GameConfigTargets
{
	WeaponSet* weapons = nullptr;
	MonsterClassSet* monsters = nullptr;
	RelationTable* relations = nullptr;
	GameSettings* game = nullptr;
};

// "config/weapons.cfg" and so on
const char* GameConfig_FileName(ConfigFile file);

// Puts the compiled-in defaults back into every target (weapons, monsters, the game's numbers
// and the relationship table), as a reload starts from them so a removed line goes back to its default
void GameConfig_ResetToDefaults(const GameConfigTargets& targets);

// Applies the text of one file onto the targets (without resetting them first)
ConfigStats GameConfig_Apply(ConfigFile file, const char* text, size_t size, const GameConfigTargets& targets, ConfigLogFn log, void* logUser);

// The blocks of a file and their keys. Relationships have blocks but no fields.
int GameConfig_BlockCount(ConfigFile file);
const char* GameConfig_BlockName(ConfigFile file, int index);
// Fills out with the keys of the block, bound to the targets' fields. False for an unknown block
// (or for a file with no fields).
bool GameConfig_BuildBlock(ConfigFile file, const char* block, const GameConfigTargets& targets, FieldSet& out);

// The current value of a field as text, the way the files write it
void GameConfig_FormatValue(const ConfigField& field, char* out, size_t size);

// A complete file with the targets' present values, with its comments. Used to write the shipped
// files, and by the test that checks the shipped files equal the defaults.
void GameConfig_Dump(ConfigFile file, const GameConfigTargets& targets, std::string& out);
