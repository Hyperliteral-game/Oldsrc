#pragma once

#include "AiWorld.h"

// Being told to follow: who the player is addressing when the use key is pressed, and the
// follow/wait toggle a monster keeps. No engine calls.

struct FollowState
{
	bool active = false;
	unsigned leader = 0; // the entity being followed
};

// Someone used the monster: it follows that someone, or, if it already follows them, waits where it
// is. Returns true when it follows afterwards.
bool Follow_Use(FollowState& state, unsigned user);
// The leader is gone or dead: it stops following
void Follow_Drop(FollowState& state);

struct UseCandidate
{
	unsigned id = 0;
	float center[3] = {}; // the middle of its body
	bool usable = false;  // answers to the use key (a friendly person, not a creature or a corpse)
};

constexpr float kUseReach = 96.0f;     // how far the use key reaches from the eye
constexpr float kUseConeDegrees = 60.0f; // whole angle of the cone around the view direction

// The usable candidate the viewer is looking at: inside the reach and the cone and not hidden
// behind the map, the one closest to the centre of the view. Returns its index, -1 for none.
// forward is a unit vector.
int Follow_PickUseTarget(const AiWorld& world, const float eye[3], const float forward[3], const UseCandidate* candidates, int count,
	float reach = kUseReach, float coneDegrees = kUseConeDegrees);
