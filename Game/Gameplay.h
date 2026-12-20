#pragma once

#include "api.h"

// The player's side of the rules that are not a weapon or a monster: the debug switches god and
// notarget, death and the restart of the map, and health kits. The numbers come from game.cfg
// ([player], [healthkit]).

bool Gameplay_Init();
// Fixed rate game logic
void Gameplay_Update(float dt);
// The level changed: previousMap == map when it was the restart this file asked for
void Gameplay_LevelChanged(const char* previousMap, const char* map);
// True when the last level change was this file's restart after the player died, once; the weapons
// use it to start empty-handed as a new game does
bool Gameplay_TakeRestartFlag();

// Debug switch: monsters see and hear nothing of the player
bool Gameplay_NoTarget();
// Heals the player by amount up to the maximum health. Returns whether anything was added (false at
// full health or when dead).
bool Gameplay_GiveHealth(float amount);
// Seconds left before the restart, 0 when the player is alive or no restart is planned
float Gameplay_RestartCountdown();
