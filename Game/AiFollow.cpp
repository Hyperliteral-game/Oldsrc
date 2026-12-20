#include "AiFollow.h"
#include "AiPerception.h"

#include <cmath>

bool Follow_Use(FollowState& state, unsigned user)
{
	if (user == 0)
		return state.active;
	if (state.active && state.leader == user)
	{
		state.active = false;
		return false;
	}
	state.active = true;
	state.leader = user;
	return true;
}

void Follow_Drop(FollowState& state)
{
	state.active = false;
	state.leader = 0;
}

int Follow_PickUseTarget(const AiWorld& world, const float eye[3], const float forward[3], const UseCandidate* candidates, int count,
	float reach, float coneDegrees)
{
	const float minimumCosine = std::cos(coneDegrees * 0.5f * AiMath::kPi / 180.0f);
	int best = -1;
	float bestCosine = -2.0f;
	for (int i = 0; i < count; ++i)
	{
		const UseCandidate& c = candidates[i];
		if (!c.usable)
			continue;
		const float to[3] = { c.center[0] - eye[0], c.center[1] - eye[1], c.center[2] - eye[2] };
		const float distance = AiMath::Length(to);
		if (distance > reach)
			continue;
		// Standing right against it: any direction is fine
		const float cosine = distance < 1e-3f ? 1.0f : (to[0] * forward[0] + to[1] * forward[1] + to[2] * forward[2]) / distance;
		if (cosine < minimumCosine || cosine <= bestCosine)
			continue;
		if (!Perception_LineClear(world, eye, c.center))
			continue;
		best = i;
		bestCosine = cosine;
	}
	return best;
}
