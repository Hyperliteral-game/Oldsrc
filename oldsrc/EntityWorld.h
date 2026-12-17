#pragma once

#include <api.h>

#include <cstddef>

class Console;
struct MapData;

// The entity system (Entity.h) inside the engine: spawns a map's entities, gives them the
// renderer (brush, studio and sprite models), the file system (FGD files, sprites), light
// styles and collision (the solid brush entities), keeps the player entity where player
// movement (Player.cpp) put the player, and implements the entity part of the EngineAPI and
// the console commands.

// After FS_Init: hooks the entity system up and loads every .fgd in the game folders
void EntityWorld_Init();
void EntityWorld_Shutdown();

// ent_list, ent_info, ent_fire, ent_create, ent_remove, fgd_load, fgd_classes and the developer cvar
void EntityWorld_RegisterCommands(Console& console);

// Spawns every entity of the map's entities lump (map.bsp is parsed already). map has to
// stay alive until EntityWorld_UnloadMap: its brush and sprite lists are filled every frame.
// Returns the number of entities spawned.
size_t EntityWorld_LoadMap(MapData& map);
void EntityWorld_UnloadMap();

// Where info_player_start (or else the first info_player_deathmatch) stands; false if neither exists
bool EntityWorld_GetSpawnPoint(float outOrigin[3], float outAngles[3]);

// One fixed game tick: every entity moves and thinks
void EntityWorld_Tick(float dt);

// Before drawing: the map's brush entity and sprite lists, and the studio model instances,
// from where the entities are now
void EntityWorld_SyncRender();

// The player entity (entity 1) takes the player's box centre, view angles, velocity and box,
// and moves as MOVETYPE_NOCLIP while noclip flies the camera, else MOVETYPE_WALK. Then it
// touches every trigger its box overlaps, as GoldSrc does after each move. Nothing without a map.
void EntityWorld_MovePlayer(const float origin[3], const float angles[3], const float velocity[3],
	const float mins[3], const float maxs[3], bool noclip);
// The player ran into or stands on the entity solid (a WorldCollision owner): both are touched,
// so a func_door without a name opens
void EntityWorld_PlayerImpact(EntityHandle solid);

// EngineAPI implementations (see api.h)
bool EntityApi_RegisterClass(const char* classname, EntitySpawnFunc_a spawn);
u32 EntityApi_GetCount();
EntityHandle EntityApi_GetByIndex(u32 index);
EntityHandle EntityApi_FindByClassname(EntityHandle after, const char* classname);
EntityHandle EntityApi_FindByTargetname(EntityHandle after, const char* targetname);
EntityHandle EntityApi_FindInSphere(EntityHandle after, Vec3f origin, f32 radius);
bool EntityApi_IsValid(EntityHandle handle);
bool EntityApi_GetKeyValue(EntityHandle handle, const char* key, char* outValue, u32 valueSize);
bool EntityApi_SetKeyValue(EntityHandle handle, const char* key, const char* value);
u32 EntityApi_GetKeyCount(EntityHandle handle);
bool EntityApi_GetKeyByIndex(EntityHandle handle, u32 index, char* outKey, u32 keySize, char* outValue, u32 valueSize);
bool EntityApi_GetOrigin(EntityHandle handle, Vec3f* outValue);
void EntityApi_SetOrigin(EntityHandle handle, Vec3f value);
bool EntityApi_GetAngles(EntityHandle handle, Vec3f* outValue);
void EntityApi_SetAngles(EntityHandle handle, Vec3f value);
bool EntityApi_SetModel(EntityHandle handle, const char* model);
EntityHandle EntityApi_Spawn(const char* classname, const char* const* keyValuePairs, u32 pairCount);
void EntityApi_Remove(EntityHandle handle);
void EntityApi_SetThink(EntityHandle handle, EntityThinkFunc_a think, f64 nextThink);
void EntityApi_SetTouch(EntityHandle handle, EntityTouchFunc_a touch);
void EntityApi_SetUse(EntityHandle handle, EntityUseFunc_a use);
void EntityApi_Use(EntityHandle target, EntityHandle activator, EntityHandle caller, i32 useType, f32 value);
void EntityApi_UseTargets(EntityHandle self, EntityHandle activator, i32 useType, f32 value);
void EntityApi_FireTargets(const char* targetname, EntityHandle activator, EntityHandle caller, i32 useType, f32 value);
f64 EntityApi_GetTime();
bool EntityApi_SetClassDefaults(const char* classname, const EntityClassDefaults* defaults);
bool EntityApi_GetClassDefaults(const char* classname, EntityClassDefaults* outDefaults);
