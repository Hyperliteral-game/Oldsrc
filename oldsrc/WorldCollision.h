#pragma once

// Collision against the loaded map: the world plus the solid brush entities, for the player's
// movement and the game's traces (EngineAPI TraceLine_a, TraceHull_a, TraceBox_a and
// PointContents_a).
//
// Hook points for the entity system:
//
//   World_SetSolidsProvider: which brush models besides the world (model 0) block movement and
//     traces, each with its model index, origin, angles and owner. The entity system gives its
//     live list: every SOLID_BSP entity where it is now (a door where it has moved to, a
//     func_wall_toggle only while it is on), with the entity's handle as the owner, and sets
//     the world's owner to worldspawn's handle. It is asked again for every trace, so it can
//     change at any time. Without a provider only the world blocks.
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

// world arrives as model 0 at the origin with owner 0; outSolids arrives empty
using WorldSolidsProvider = std::function<void(CollisionSolid& world, std::vector<CollisionSolid>& outSolids)>;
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

// The owner of solid hitSolid of the last trace (CollisionTrace::hitSolid, PlayerState's
// groundSolid), 0 for -1 or an index the last trace did not have
uint32_t World_SolidOwner(int32_t hitSolid);

// EngineAPI entry points (see api.h)
i32 World_PointContentsForGame(Vec3f point);
bool World_TraceLineForGame(Vec3f start, Vec3f end, TraceInfo* out);
bool World_TraceHullForGame(Vec3f start, Vec3f end, i32 hull, TraceInfo* out);
bool World_TraceBoxForGame(Vec3f start, Vec3f end, Vec3f mins, Vec3f maxs, TraceInfo* out);
