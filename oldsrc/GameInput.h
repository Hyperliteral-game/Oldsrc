#pragma once

#include <api.h>

class Console;

// The buttons and requests the game reads (EngineAPI GetInputButtons_a, TakeWeaponSelect_a):
//   +attack/-attack, +attack2/-attack2, +reload/-reload, +use/-use  held buttons, like +forward
//   slot1 .. slot5, lastinv                              ask to switch weapons, once each
// Two keys may hold one button; releasing one does not release it while the other is down.
void GameInput_RegisterCommands(Console& console);

u32 GameInput_GetButtons();
i32 GameInput_TakeWeaponSelect();
