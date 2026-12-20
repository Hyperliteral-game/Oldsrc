#pragma once

// The local player: walks the loaded map with GoldSrc's movement (PlayerMove.h) against the
// world and its solid brush entities (WorldCollision.h), and carries the camera at its eye.
//
// It appears where the camera is put (map start at info_player_start, setpos): the eye there,
// the player's box under it. noclip switches back to the free-flying camera and out again,
// where the camera then is. Movement runs at a fixed 100 commands per second, as a GoldSrc
// client running at 100 frames per second sends them; the eye is interpolated between commands,
// so it moves smoothly at any frame rate.
//
// The player is entity 1 of the entity system: after every command that entity takes the
// player's position, velocity and box and touches the triggers the box is in, and the solid
// entities the move ran into or stands on are touched (EntityWorld_MovePlayer and
// EntityWorld_PlayerImpact).
//
// Cvars: sv_gravity, sv_stopspeed, sv_maxspeed, sv_accelerate, sv_airaccelerate, sv_friction,
// edgefriction, sv_stepsize, sv_maxvelocity (movement), cl_forwardspeed, cl_backspeed,
// cl_sidespeed, cl_upspeed, cl_movespeedkey (how fast the buttons ask to move).

#include <cstdint>

class Console;
struct CollisionSolid;

void Player_RegisterCommands(Console& console);

// Call once per frame after Camera_Update. Runs the commands due, then moves the camera to the
// player's eye. Does nothing without a map or in noclip.
void Player_Update(float deltaTime);
// Moves the camera to the player's eye again: after the entity ticks, so a mover that pushed or
// carried the player this frame shows in this frame's view rather than the next one's
void Player_UpdateEye();

// True while a map is loaded and noclip is off: the camera then belongs to the player
bool Player_IsWalking();
// Whether the walking player stands on something
bool Player_IsOnGround();
// A push from outside (damage knockback), added to the walking player's velocity. Movement then
// carries it, so a push upwards lifts the player off the ground.
void Player_AddVelocity(const float impulse[3]);

// A level change (ChangeLevel.cpp) carries the player over, as GoldSrc's landmark transition
// does. Before the old map goes: remembers the player's state (velocity, crouching, view angles;
// in noclip only the view) and gives the centre of its box (in noclip, where the box would be
// under the eye). After the new map loaded: the player goes on from that state at origin.
void Player_SaveForLevelChange(float outOrigin[3]);
void Player_RestoreAfterLevelChange(const float origin[3]);

// A brush entity (solid, where it is now, owner its entity handle) has just moved by move and
// turned by amove about its origin: a walking player standing on it rides along, one it moved
// into is pushed out, both carried round by the turn as well (and the view turned by its yaw).
// False when the player is in the mover's way and cannot be moved there (a wall behind it): the
// mover has to stay where it was.
bool Player_PushedBy(const CollisionSolid& solid, const float move[3], const float amove[3]);
