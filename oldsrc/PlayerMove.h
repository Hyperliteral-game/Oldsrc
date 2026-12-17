#pragma once

// Player movement with GoldSrc's rules (pm_shared's PM_PlayerMove for a walking player):
// ground friction with edge friction, ground and air acceleration (air strafing included),
// gravity, jumping, crouching with the hull switch, stair stepping and sliding along up to four
// planes per move. Pure code: everything it knows about the world comes through PlayerMoveWorld,
// so it runs the same in the engine and in Tests/MovementTest.
//
// Not handled yet: water and ladders (swimming, water jumps), moving platforms (base velocity)
// and fall damage.

#include "Collision.h"

#include <cstdint>
#include <functional>

// The movement cvars, with GoldSrc's defaults
struct PlayerMoveVars
{
	float gravity = 800.0f;        // sv_gravity, units/s^2
	float stopSpeed = 100.0f;      // sv_stopspeed: below this, friction stops as if moving this fast
	float maxSpeed = 320.0f;       // sv_maxspeed
	float accelerate = 10.0f;      // sv_accelerate
	float airAccelerate = 10.0f;   // sv_airaccelerate
	float friction = 4.0f;         // sv_friction
	float edgeFriction = 2.0f;     // edgefriction: friction scale near a drop
	float stepSize = 18.0f;        // sv_stepsize: highest step walked up without jumping
	float maxVelocity = 2000.0f;   // sv_maxvelocity, per axis
};

enum PlayerButtons : uint32_t
{
	PLAYER_IN_JUMP = 1 << 0,
	PLAYER_IN_DUCK = 1 << 1,
};

// One movement command (GoldSrc's usercmd_t): what the player asks for during frameTime
struct PlayerCommand
{
	float viewAngles[3] = {};
	float forwardMove = 0.0f; // units per second, positive forward
	float sideMove = 0.0f;    // positive right
	float upMove = 0.0f;
	uint32_t buttons = 0;     // PLAYER_IN_*
	float frameTime = 0.0f;   // seconds
};

// Eye heights above the origin (GoldSrc's VEC_VIEW and VEC_DUCK_VIEW)
constexpr float PLAYER_VIEW_HEIGHT = 28.0f;
constexpr float PLAYER_DUCK_VIEW_HEIGHT = 12.0f;

struct PlayerState
{
	float origin[3] = {};   // centre of the player's box
	float velocity[3] = {};
	float viewHeight = PLAYER_VIEW_HEIGHT; // eye above the origin
	int hull = COLLISION_HULL_STANDING;    // standing or crouching
	bool ducked = false;                   // fully crouched (FL_DUCKING)
	bool inDuck = false;                   // crouching down, not there yet
	float duckTimeMs = 0.0f;               // GoldSrc's flDuckTime, counts down from 1000
	uint32_t oldButtons = 0;               // the last command's buttons: jump needs a new press
	int32_t groundSolid = -1;              // what the player stands on (index in the world's solids), -1 in the air
	float fallVelocity = 0.0f;             // downward speed while in the air
};

// What the movement sees of the world: traces of the player's box (hull 1 or 3) against the
// map and its solid brush entities. hitSolid in the result says what was hit, 0 for the world.
struct PlayerMoveWorld
{
	std::function<void(int hull, const float start[3], const float end[3], CollisionTrace& out)> trace;
	// Optional: told about every solid the move ran into or stands on (GoldSrc's touch list)
	std::function<void(const CollisionTrace& trace)> touched;
};

// Runs one command: crouching, jumping, friction, acceleration and the move itself.
void PlayerMove_Run(PlayerState& state, const PlayerCommand& command, const PlayerMoveVars& vars, const PlayerMoveWorld& world);

// True when the player's current hull fits at origin
bool PlayerMove_TestPosition(const PlayerState& state, const PlayerMoveWorld& world, const float origin[3]);

// Puts a player that is inside solid (after a teleport, or a brush entity moving into it) at
// the nearest free spot within a few units, as GoldSrc's PM_CheckStuck does. False if there is
// none: the player stays where it is and does not move this command.
bool PlayerMove_Unstick(PlayerState& state, const PlayerMoveWorld& world);
