#pragma once

#include "GameConfig.h"

// The config files on disk: loading them at start, reloading on the reload_config command or when a
// file's write time changes, and offering the numbers to the debug panel as sliders. The parsing and
// the key tables are in Config.h and GameConfig.h; this file is the part that talks to the engine.

// Loads the four files over the compiled-in defaults, adds the reload_config command and registers
// the tunable numbers. Call after Ai_Init, before the monster classes are registered.
bool ConfigFiles_Init();
void ConfigFiles_Shutdown();
// Fixed rate: looks at the files' write times about twice a second and reloads when one changed
void ConfigFiles_Update(float dt);
// Defaults first, then every file again; a file that is missing leaves its defaults
void ConfigFiles_Reload();

// The live numbers: what the weapons, the AI and the player code read
const GameSettings& Game_Settings();
WeaponSet& Game_Weapons();
