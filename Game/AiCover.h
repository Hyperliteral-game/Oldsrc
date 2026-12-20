#pragma once

#include "AiNav.h"
#include "AiPerception.h"
#include "AiWorld.h"

// Finding a place to hide from an enemy: a spot on the floor around the monster that the enemy
// cannot see (the map blocks the line from its eye to the spot) and that the monster can walk
// to. Used by the armed to take cover when hurt and by the unarmed to find a safe spot to run to.
// Pure code over AiWorld and the walking graph.

enum class CoverPreference
{
	Near, // the closest hiding place, so a hurt fighter is behind something quickly
	Far,  // as far from the enemy as it gets, for one that only wants to get away
};

struct CoverQuery
{
	float position[3] = {};        // where the monster stands (its origin)
	float enemyFeet[3] = {};       // where the enemy stands
	float enemyEyeHeight = 64.0f;  // above the enemy's feet: the line of sight starts there
	float spotEyeHeight = 48.0f;   // above a spot: the height of a monster that crouches or stands there, for the line back
	float minDistance = 96.0f;     // spots closer than this to the monster are not worth the trip
	float maxDistance = 640.0f;    // ... and none further than this are tried
	int directions = 16;           // spots tried per ring of distances
	CoverPreference preference = CoverPreference::Near;
	// Without a hiding place the farthest open spot is returned when this is set (and the result is not hidden)
	bool allowOpenSpot = false;
};

struct CoverResult
{
	bool found = false;
	bool hidden = false;       // the enemy has no line to the spot
	float spot[3] = {};
	NavPath path;              // how to get there (a single point when no graph was given)
	int candidatesTried = 0;
};

// grid and query may be null: then a spot only has to be reachable in a straight walk. The monster
// box is the NavConfig of the grid, or the default one.
CoverResult Cover_Find(const AiWorld& world, const NavGrid* grid, NavQuery* query, const CoverQuery& request);
