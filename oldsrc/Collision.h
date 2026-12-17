#pragma once

// Box and point traces through a map's clip hulls, the way GoldSrc's server and player
// movement code do them (SV_RecursiveHullCheck). Pure code on a parsed BspFile: no renderer,
// console or engine state, so the movement tests can use it as it ships.
//
// A trace moves a box from start to end. GoldSrc does not sweep arbitrary boxes: maps are
// compiled with one clip hull per player size, in which every brush is already grown by that
// box, so tracing the box is tracing the box's origin as a point through the grown brushes.
//   hull 0: a point (the render tree's nodes and leaves)
//   hull 1: standing player, (-16,-16,-36) to (16,16,36)
//   hull 2: large monsters, (-32,-32,-32) to (32,32,32)
//   hull 3: crouching player, (-16,-16,-18) to (16,16,18)

#include "BspGS.h"

#include <cstddef>
#include <cstdint>

constexpr int COLLISION_HULL_POINT = 0;
constexpr int COLLISION_HULL_STANDING = 1;
constexpr int COLLISION_HULL_LARGE = 2;
constexpr int COLLISION_HULL_CROUCHING = 3;

// The box of each hull around the traced origin
extern const float kCollisionHullMins[BSP_MAX_HULLS][3];
extern const float kCollisionHullMaxs[BSP_MAX_HULLS][3];

// Traces stop this far in front of the plane they hit, so the next trace from the end
// position does not start on (or, after float rounding, behind) that plane
constexpr float COLLISION_DIST_EPSILON = 0.03125f;

struct CollisionTrace
{
	bool allSolid = false;   // the whole move was inside solid
	bool startSolid = false; // it started inside solid
	bool inOpen = false;     // it passed through empty space
	bool inWater = false;    // it passed through water, slime or lava
	float fraction = 1.0f;   // part of the move done before hitting something (1 = nothing hit)
	float endPos[3] = {};
	// The plane that was hit, facing the side the move came from (world space)
	float planeNormal[3] = {};
	float planeDist = 0.0f;
	// What was hit: -1 nothing, else the index of the solid in the list traced (0 = the world)
	int32_t hitSolid = -1;
};

// A brush model to collide with, placed in the world. The world itself is model 0 at the
// origin; brush entities (doors, walls ...) are their model at their origin and angles.
struct CollisionSolid
{
	size_t model = 0;
	float origin[3] = {};
	float angles[3] = {}; // pitch, yaw, roll in degrees, as brush entities are drawn
	// Whatever the caller placed it for (the entity system puts the entity's handle here), so
	// a hit can be traced back to it; the traces do not read it
	uint32_t owner = 0;
};

// GoldSrc's AngleVectors: unit forward, right and up vectors for pitch/yaw/roll in degrees
void Collision_AngleVectors(const float angles[3], float forward[3], float right[3], float up[3]);

// Contents (BSP_CONTENTS_*) at a point of one hull of a brush model, in the model's own space
int32_t Collision_HullPointContents(const BspFile& bsp, size_t model, int hull, const float point[3]);

// Moves the hull's box from start to end through one placed brush model. Fills every field of
// the trace; hitSolid is left at -1 (the caller knows which solid it traced).
void Collision_TraceSolid(const BspFile& bsp, const CollisionSolid& solid, int hull, const float start[3], const float end[3], CollisionTrace& out);

// Traces through several solids and keeps the nearest hit, as GoldSrc's player trace does with
// its list of physics entities. hitSolid is the index in solids of what was hit.
void Collision_Trace(const BspFile& bsp, const CollisionSolid* solids, size_t solidCount, int hull,
	const float start[3], const float end[3], CollisionTrace& out);

// Contents at a point over several solids: solid if inside any, else the world's (solids[0])
int32_t Collision_PointContents(const BspFile& bsp, const CollisionSolid* solids, size_t solidCount, int hull, const float point[3]);

// The hull for a box of any size and the offset that moves the box's origin onto that hull's
// origin, as GoldSrc's SV_HullForBsp picks it: up to 8 units wide is a point (offset 0), up to
// 36 wide the standing hull or, 36 tall or less, the crouching one, wider the large hull.
// Traces then run from start + offset to end + offset and their end positions move back by it.
int Collision_HullForBox(const float mins[3], const float maxs[3], float outOffset[3]);
