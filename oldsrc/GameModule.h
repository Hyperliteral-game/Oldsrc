#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <api.h>

// Runs game.dll with hot reload. The engine never loads Game.dll itself but a copy
// (Game_loaded_<n>.dll next to it), so the original stays unlocked and can be rebuilt while
// the engine runs. Its write time is polled; when it changes the new copy is loaded and its
// API version checked first, and only then is the old game shut down and the new one started.
// A dll that cannot be loaded yet (half written, wrong version) is retried on the next poll
// while the old game keeps running.

// Loads and initialises the game. False means there is no usable game.dll (reason is logged).
bool GameHost_Start(EngineAPI* engineApi);

// Checks Game.dll for changes at most every half second and reloads it when needed.
void GameHost_Poll(double now);

// Run Game_Update / Game_Render when a game is loaded (none can be after a failed reload).
void GameHost_Update(float fixedDt);
void GameHost_Render(float alpha);

// Shuts down and unloads the game and deletes its copy.
void GameHost_Stop();

// Tells the game a level change happened (its Game_LevelChanged export, if it has one).
void GameHost_LevelChanged(const char* previousMap, const char* map, const char* landmark);
