#pragma once

// Collision against the loaded map: the world plus the solid brush entities, for the player's
// movement and the game's traces (EngineAPI TraceLine_a, TraceHull_a, TraceBox_a and
// PointContents_a).
//
// Hook points for the entity system. Until it exists the engine fills them in from the map:
//
//   World_SetSolidsProvider: which brush models besides the world (model 0) block movement and
//     traces, each with its model index, origin and angles. Default: the map's brush entities
//     (MapData::brushEntities, so no trigger_*) except the non-solid classes func_illusionary,
//     func_water and func_ladder, where the map placed them. The entity system replaces it
//     with its live list (doors where they have moved to, walls toggled off left out ...).
//     It is asked again for every trace, so it can change at any time.
//
//   World_SetTouchTriggers: called after every player movement command with the player's box
//     in world space (absolute mins and maxs), to touch the triggers it overlaps. Default:
//     none, as there are no trigger entities yet.
//
// Results name what was hit by its index in that list: 0 is the world, n the n-th solid the
// provider returned (1-based), so the entity system can map it back to its entity.

#include "Collision.h"

#include <api.h>

#include <functional>
#include <vector>

using WorldSolidsProvider = std::function<void(std::vector<CollisionSolid>& outSolids)>;
using WorldTouchTriggersFunc = std::function<void(const float absMins[3], const float absMaxs[3])>;

// An empty function restores the default
void World_SetSolidsProvider(WorldSolidsProvider provider);
void World_SetTouchTriggers(WorldTouchTriggersFunc touchTriggers);

// Calls the touch triggers hook, if there is one
void World_TouchTriggers(const float absMins[3], const float absMaxs[3]);

// Traces a hull (COLLISION_HULL_*) through the world and the solids. Without a map nothing is
// hit: fraction 1 at end, and false is returned.
bool World_Trace(int hull, const float start[3], const float end[3], CollisionTrace& out);

// Contents at a point for a hull, over the world and the solids. BSP_CONTENTS_EMPTY without a map.
int32_t World_PointContents(int hull, const float point[3]);

// EngineAPI entry points (see api.h)
i32 World_PointContentsForGame(Vec3f point);
bool World_TraceLineForGame(Vec3f start, Vec3f end, TraceInfo* out);
bool World_TraceHullForGame(Vec3f start, Vec3f end, i32 hull, TraceInfo* out);
bool World_TraceBoxForGame(Vec3f start, Vec3f end, Vec3f mins, Vec3f maxs, TraceInfo* out);
