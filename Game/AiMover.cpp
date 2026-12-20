#include "AiMover.h"

#include <algorithm>
#include <cmath>

namespace
{
	void Box(const AiWorld& world, const MoverConfig& config, const float a[3], const float b[3], AiTrace& out)
	{
		world.traceBox(world.user, a, b, config.mins, config.maxs, out);
	}

	// Moves the box along delta horizontally. Where a wall stops it, tries once to step up onto it
	// (up to the step height, then across, then down) and otherwise slides along the wall.
	// Returns the horizontal distance covered.
	float MoveHorizontal(MoverState& state, const MoverConfig& config, const AiWorld& world, const float delta[3])
	{
		const float start[2] = { state.position[0], state.position[1] };
		float remaining[3] = { delta[0], delta[1], 0.0f };
		for (int attempt = 0; attempt < 2; ++attempt)
		{
			if (std::fabs(remaining[0]) + std::fabs(remaining[1]) < 1e-4f)
				break;
			const float target[3] = { state.position[0] + remaining[0], state.position[1] + remaining[1], state.position[2] };
			AiTrace trace;
			Box(world, config, state.position, target, trace);
			if (!trace.allSolid && !trace.startSolid)
			{
				state.position[0] = trace.endPos[0];
				state.position[1] = trace.endPos[1];
				state.position[2] = trace.endPos[2];
			}
			if (trace.fraction >= 1.0f && !trace.allSolid && !trace.startSolid)
				break;
			if (trace.startSolid || trace.allSolid)
				break;

			// Blocked: a step up onto what is in the way. The lift is a little higher than the step
			// so the first trace across does not graze the top of the ledge.
			const float left = 1.0f - trace.fraction;
			const float rest[3] = { remaining[0] * left, remaining[1] * left, 0.0f };
			bool stepped = false;
			if (config.stepHeight > 0.0f)
			{
				const float lifted[3] = { state.position[0], state.position[1], state.position[2] + config.stepHeight };
				AiTrace up;
				Box(world, config, state.position, lifted, up);
				if (!up.allSolid && !up.startSolid)
				{
					// Push a little further than what is left: touching the ledge is not on top of it
					const float across[3] = { up.endPos[0] + rest[0] + (rest[0] > 0 ? 0.5f : (rest[0] < 0 ? -0.5f : 0.0f)),
						up.endPos[1] + rest[1] + (rest[1] > 0 ? 0.5f : (rest[1] < 0 ? -0.5f : 0.0f)), up.endPos[2] };
					AiTrace over;
					Box(world, config, up.endPos, across, over);
					if (!over.allSolid && !over.startSolid && over.fraction > 0.0f && over.fraction * AiMath::Length2D(rest) > 0.4f)
					{
						const float down[3] = { over.endPos[0], over.endPos[1], over.endPos[2] - config.stepHeight - 1.0f };
						AiTrace land;
						Box(world, config, over.endPos, down, land);
						if (!land.allSolid && !land.startSolid && land.fraction < 1.0f && land.normal[2] >= config.minFloorNormalZ &&
							land.endPos[2] > state.position[2] + 0.01f)
						{
							AiMath::Copy(state.position, land.endPos);
							stepped = true;
						}
					}
				}
			}
			if (stepped)
				break;
			// Slide: keep the part of the rest that runs along the surface
			const float into = rest[0] * trace.normal[0] + rest[1] * trace.normal[1];
			remaining[0] = rest[0] - trace.normal[0] * into;
			remaining[1] = rest[1] - trace.normal[1] * into;
		}
		return AiMath::Distance2D(start, state.position) ;
	}

	// Keeps the box on the floor: walks down small drops (stairs) and falls under gravity
	void SettleOnGround(MoverState& state, const MoverConfig& config, const AiWorld& world, float dt)
	{
		// A short look down: close enough to the floor counts as standing, and is snapped onto it
		const float below[3] = { state.position[0], state.position[1], state.position[2] - (state.onGround ? config.stepHeight : 0.5f) };
		AiTrace trace;
		Box(world, config, state.position, below, trace);
		if (trace.allSolid || trace.startSolid)
			return;
		if (trace.fraction < 1.0f && trace.normal[2] >= config.minFloorNormalZ)
		{
			AiMath::Copy(state.position, trace.endPos);
			state.onGround = true;
			state.fallSpeed = 0.0f;
			return;
		}
		// In the air: fall. A steep surface counts as air, the box slides down it.
		state.onGround = false;
		state.fallSpeed = std::min(config.maxFallSpeed, state.fallSpeed + config.gravity * dt);
		const float drop = state.fallSpeed * dt;
		const float target[3] = { state.position[0], state.position[1], state.position[2] - drop };
		Box(world, config, state.position, target, trace);
		if (trace.allSolid || trace.startSolid)
			return;
		AiMath::Copy(state.position, trace.endPos);
		if (trace.fraction < 1.0f && trace.normal[2] >= config.minFloorNormalZ)
		{
			state.onGround = true;
			state.fallSpeed = 0.0f;
		}
	}
}

void Mover_SetPath(MoverState& state, const NavPath& path)
{
	state.path = path;
	state.pathIndex = 0;
	state.hasPath = path.count > 0;
	state.stuckTime = 0.0f;
	state.stuck = false;
}

void Mover_ClearPath(MoverState& state)
{
	state.path.count = 0;
	state.pathIndex = 0;
	state.hasPath = false;
	state.stuckTime = 0.0f;
	state.stuck = false;
}

bool Mover_HasTarget(const MoverState& state)
{
	return state.hasPath && state.pathIndex < state.path.count;
}

bool Mover_Turn(MoverState& state, const MoverConfig& config, float dt, float yaw)
{
	state.yaw = AiMath::ApproachAngle(state.yaw, yaw, config.turnSpeed * dt);
	return std::fabs(AiMath::NormalizeAngle(yaw - state.yaw)) < 1.0f;
}

MoveResult Mover_Step(MoverState& state, const MoverConfig& config, const AiWorld& world, float dt, float speed,
	const MoverNeighbour* neighbours, int neighbourCount, float faceYaw)
{
	MoveResult result;
	if (!world.traceBox || !(dt > 0.0f))
		return result;

	if (Mover_HasTarget(state))
	{
		const float* point = state.path.points[state.pathIndex];
		// Reached when close horizontally and at about the same height
		if (AiMath::Distance2D(state.position, point) <= config.arriveRadius && std::fabs(state.position[2] - point[2]) <= config.stepHeight * 2.0f)
		{
			++state.pathIndex;
			if (state.pathIndex >= state.path.count)
			{
				result.arrived = true;
				state.hasPath = false;
				state.stuckTime = 0.0f;
			}
		}
	}

	if (Mover_HasTarget(state))
	{
		const float* point = state.path.points[state.pathIndex];
		float desired = AiMath::YawTo(state.position, point);
		// Steer around monsters in the way: for each one ahead and close to the line of walking,
		// lean towards the side it is not on. Pushing straight away from it would only brake the
		// walk when it stands dead ahead, so the push is sideways, across the direction of walking.
		float steer[2] = { 0.0f, 0.0f };
		float toward[3];
		AiMath::YawVector(desired, toward);
		const float right[2] = { toward[1], -toward[0] };
		for (int i = 0; i < neighbourCount; ++i)
		{
			const MoverNeighbour& other = neighbours[i];
			const float dx = other.position[0] - state.position[0];
			const float dy = other.position[1] - state.position[1];
			if (std::fabs(other.position[2] - state.position[2]) > config.maxs[2])
				continue;
			const float distance = std::sqrt(dx * dx + dy * dy);
			const float reach = config.avoidRadius + other.radius;
			if (distance >= reach || distance < 1e-3f)
				continue;
			const float ahead = dx * toward[0] + dy * toward[1];
			if (ahead < 0.0f)
				continue; // behind it: nothing to walk into
			const float lateral = dx * right[0] + dy * right[1];
			const float clearance = other.radius + config.maxs[0] + 8.0f;
			if (std::fabs(lateral) >= clearance)
				continue; // the line of walking passes it with room to spare
			const float weight = (reach - distance) / reach;
			const float side = lateral >= 0.0f ? -1.0f : 1.0f;
			steer[0] += right[0] * side * weight;
			steer[1] += right[1] * side * weight;
		}
		if (steer[0] != 0.0f || steer[1] != 0.0f)
		{
			const float vx = toward[0] + steer[0] * 2.0f;
			const float vy = toward[1] + steer[1] * 2.0f;
			desired = std::atan2(vy, vx) * 180.0f / AiMath::kPi;
		}
		state.yaw = AiMath::ApproachAngle(state.yaw, desired, config.turnSpeed * dt);
		const float error = std::fabs(AiMath::NormalizeAngle(desired - state.yaw));
		// Turn on the spot when it points too far from where it wants to go; walk slower in a turn
		const float factor = error > 75.0f ? 0.0f : std::cos(error * AiMath::kPi / 180.0f);
		const float distance = speed * factor * dt;
		if (distance > 0.0f)
		{
			float forward[3];
			AiMath::YawVector(state.yaw, forward);
			const float delta[3] = { forward[0] * distance, forward[1] * distance, 0.0f };
			result.distance = MoveHorizontal(state, config, world, delta);
			result.moved = result.distance > 0.01f;
		}
		// No progress while it tries to move is stuck. Turning on the spot is not.
		if (distance > 0.0f && result.distance < distance * 0.25f)
			state.stuckTime += dt;
		else if (distance > 0.0f)
			state.stuckTime = 0.0f;
		state.stuck = state.stuckTime >= config.stuckSeconds;
		result.stuck = state.stuck;
	}
	else if (std::isfinite(faceYaw))
	{
		state.yaw = AiMath::ApproachAngle(state.yaw, faceYaw, config.turnSpeed * dt);
	}

	SettleOnGround(state, config, world, dt);
	return result;
}
