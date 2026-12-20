#pragma once

#include "Entity.h"

// Health, damage and death for entities (the engine side of DamageEntity_a). It only needs the
// entity system, so the combat test can run it on its own.
//
// An entity with takeDamage set loses health when it is hurt. When health reaches 0 it is dead
// (deadFlag 1) and the killed handler runs once; a dead entity is not hurt again. Handlers belong
// to game.dll and are dropped when it unloads (Entity_GameUnloading).

// Hurts the entity by info.amount (already scaled by whatever the caller applies, such as a hit
// group). Returns the damage taken: 0 for an entity that cannot be hurt, is dead, is being
// removed, or an amount that is not a positive number.
float Damage_Apply(Entity& target, const DamageInfo& info);

// Pushes an entity that can move by impulse (units per second along direction * knockback).
// The player's velocity belongs to player movement, so it can take over the push.
using KnockbackHook = void (*)(Entity& target, const float impulse[3]);
void Damage_SetKnockbackHook(KnockbackHook hook);

// Health at which a living entity is dead
constexpr float kDeadHealth = 0.0f;
// Knockback is not applied to what the map holds in place
bool Damage_CanBePushed(const Entity& entity);
