#pragma once

#include "api.h"

// The player's weapons: inventory, view models, attacks and the pickup classes. The rules of
// each weapon are in WeaponLogic.h; this file connects them to the engine.

enum WeaponSlot : int
{
	WEAPON_CROWBAR = 0,
	WEAPON_PISTOL = 1,
	WEAPON_COUNT
};

bool Weapons_Init();
void Weapons_Shutdown();
// Fixed rate game logic
void Weapons_Update(float dt);
// Once per frame: the HUD
void Weapons_Render();
// The map changed: the weapons stay, what the view model drew and played is started again
void Weapons_LevelChanged();
// The map started over after a death: every weapon is gone again
void Weapons_Reset();
// A config reload changed the numbers: what is loaded is cut to the new sizes
void Weapons_ConfigChanged();

// Pickups. They return whether anything was taken.
bool Weapons_Give(WeaponSlot slot);
bool Weapons_GiveAmmo(WeaponSlot slot, int rounds);

// The entity classes weapon_*, ammo_* and the test target
bool RegisterWeaponEntities();
