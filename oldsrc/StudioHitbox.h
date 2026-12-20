#pragma once

// Ray tests against the hit boxes of a posed studio model. Pure code (no renderer, no engine
// state), so the combat test can run it on its own.
//
// A hit box is an axis-aligned box in the space of one bone. Posing the model moves the bones, so
// the boxes follow the animation. A ray is carried into each bone's space (through the inverse of
// the bone's world matrix) where the test is a plain slab test; the hit normal comes back through
// the inverse transpose.

#include "MdlGS.h"

#include <vector>

struct HitboxHit
{
	int hitbox = -1; // index in StudioModelGS::hitboxes
	int group = 0;   // that box's group number
	float fraction = 1.0f; // of start..end where the ray enters the box (0 when it starts inside)
	float point[3] = {};
	float normal[3] = {}; // unit, facing back against the ray
};

// World-space bone matrices from the model-space bones StudioSetupBonesGS gives, for a model
// placed at origin and angles (pitch yaw roll in degrees; a positive pitch raises the model's
// nose) and scaled by scale. Same convention as the renderer's.
void Hitbox_PlaceBones(const std::vector<StudioMatrix3x4>& modelBones, const float origin[3], const float angles[3], float scale,
	std::vector<StudioMatrix3x4>& outWorldBones);

// The nearest hit box the segment start..end enters, if any. worldBones from Hitbox_PlaceBones.
bool Hitbox_Trace(const StudioModelGS& model, const std::vector<StudioMatrix3x4>& worldBones,
	const float start[3], const float end[3], HitboxHit& out);

// The segment against a plain world-space box, for entities without hit boxes (the player, models
// that have none). group is 0.
bool Hitbox_TraceBox(const float mins[3], const float maxs[3], const float start[3], const float end[3], HitboxHit& out);
