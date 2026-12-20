#pragma once

#include <api.h>

class Console;

// The engine side of the combat part of EngineAPI (see api.h): bullet traces against the map and
// the entities' hit boxes, damage, the player's view, and the console commands to test them.

// hurtme, sethealth and ent_damage
void Combat_RegisterCommands(Console& console);

// Hooks damage knockback up to the player's movement (the player's velocity belongs to Player.cpp)
void Combat_Init();

// EngineAPI implementations
bool Combat_TraceBullet(Vec3f start, Vec3f end, EntityHandle ignore, BulletTraceInfo* out);
f32 Combat_DamageEntity(EntityHandle target, const DamageInfo* info);
void Combat_SetEntityDamageHandlers(EntityHandle entity, EntityDamagedFunc_a damaged, EntityKilledFunc_a killed);
bool Combat_GetView(ViewInfo* out);
void Combat_AddDecal(i32 kind, Vec3f position, Vec3f normal, f32 size);
void Combat_AddMuzzleFlash(ModelInstanceHandle instance, i32 attachment, f32 size, f32 seconds);
void Combat_DrawDebugLine(Vec3f from, Vec3f to, Color4f color);
