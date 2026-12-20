#pragma once

#include "AiNav.h"
#include "AiWorld.h"

// Walking a monster along a path: turn towards the next point at a limited speed, move forward
// along its facing, step up small ledges, fall under gravity, stay on the floor, and keep clear of
// other monsters. Pure code over AiWorld; the monster glue copies the result to the entity.

struct MoverConfig
{
	float mins[3] = { -16.0f, -16.0f, 0.0f };
	float maxs[3] = { 16.0f, 16.0f, 72.0f };
	float turnSpeed = 240.0f;     // degrees per second
	float stepHeight = 18.0f;
	float gravity = 800.0f;       // units per second squared
	float maxFallSpeed = 2000.0f;
	float arriveRadius = 12.0f;   // a path point counts as reached this close (horizontally)
	float avoidRadius = 48.0f;    // other monsters closer than this are steered around
	float minFloorNormalZ = 0.7f;
	float stuckSeconds = 1.0f;    // no progress for this long while trying to move is "stuck"
};

struct MoverNeighbour
{
	float position[3] = {};
	float radius = 16.0f;
};

struct MoverState
{
	float position[3] = {};
	float yaw = 0.0f;
	float fallSpeed = 0.0f;
	bool onGround = false;

	NavPath path;
	int pathIndex = 0;     // next point of the path to walk to
	bool hasPath = false;
	bool hasGoal = false;  // walking straight to goal (no path), used for the last stretch and tests
	float goal[3] = {};

	float stuckTime = 0.0f;
	bool stuck = false;
};

struct MoveResult
{
	bool arrived = false;   // the last point of the path was reached this step
	bool stuck = false;     // blocked for MoverConfig::stuckSeconds
	bool moved = false;
	float distance = 0.0f;  // travelled horizontally this step
};

// Sets the path to follow (copied). The next point is the first of the path.
void Mover_SetPath(MoverState& state, const NavPath& path);
void Mover_ClearPath(MoverState& state);
// Whether there is still somewhere to walk to
bool Mover_HasTarget(const MoverState& state);
// One step of dt seconds at speed units per second along the path. With no path it only turns
// towards faceYaw (when given, a finite value) and settles on the floor.
MoveResult Mover_Step(MoverState& state, const MoverConfig& config, const AiWorld& world, float dt, float speed,
	const MoverNeighbour* neighbours, int neighbourCount, float faceYaw);
// Turns to face yaw without moving, at the configured turn speed. Returns whether it faces it.
bool Mover_Turn(MoverState& state, const MoverConfig& config, float dt, float yaw);

// ---- Leaping ----
//
// A jump at a target: the box is thrown along an arc and falls under gravity until it lands on a
// floor. Nothing steers it in the air. It ends when the box stands on something flat, when it
// starts inside solid, or when it has been in the air for too long.

struct LeapState
{
	bool active = false;
	float velocity[3] = {};
	float airTime = 0.0f;
	bool hitWall = false; // it ran into a wall on the way (the horizontal speed was lost)
};

constexpr float kLeapMaxAirSeconds = 2.0f;

// The launch velocity that carries the box from "from" to "to" in a straight line seen from above at
// horizontalSpeed units per second, under gravity. False when the target is at the same spot.
bool Leap_Velocity(const float from[3], const float to[3], float horizontalSpeed, float gravity, float outVelocity[3]);
// Starts a leap with the given launch velocity
void Leap_Start(LeapState& leap, MoverState& state, const float velocity[3]);
// One step of dt seconds. Returns true while it is still in the air; false once it landed (state.onGround is then true).
bool Leap_Step(LeapState& leap, MoverState& state, const MoverConfig& config, const AiWorld& world, float dt);
