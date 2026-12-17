#include "PlayerMove.h"

#include <algorithm>
#include <cmath>

namespace
{
	// Velocity components this close to 0 after clipping become 0, so sliding along a wall
	// does not creep into it
	constexpr float kStopEpsilon = 0.1f;
	constexpr int kMaxClipPlanes = 5;
	// Moves per command in PM_FlyMove: each hit uses one, so up to four planes are slid along
	constexpr int kNumBumps = 4;
	// Steeper than this (normal z below it) is a wall: the player slides off instead of standing
	constexpr float kGroundNormalZ = 0.7f;
	// Going up faster than this, the player is not stuck to the ground below
	constexpr float kLeaveGroundSpeed = 180.0f;
	// Crouched movement speed, and the time from pressing duck to the hull switch on the ground
	constexpr float kDuckSpeedScale = 0.333f;
	constexpr float kTimeToDuck = 0.4f;
	// GoldSrc's jump: 45 units high under its default 800 gravity. The game DLL hard-codes 800
	// here rather than reading sv_gravity, so the jump speed does not follow the cvar.
	const float kJumpSpeed = std::sqrt(2.0f * 800.0f * 45.0f);
	// Jumping faster than this times maxspeed slows the player down (against bunny hopping)
	constexpr float kBunnyJumpMaxSpeedFactor = 1.7f;
	// How far the edge friction probe looks ahead and down
	constexpr float kEdgeProbeAhead = 16.0f;
	constexpr float kEdgeProbeDown = 34.0f;

	float Dot(const float a[3], const float b[3])
	{
		return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
	}

	float Length(const float v[3])
	{
		return std::sqrt(Dot(v, v));
	}

	float Normalize(float v[3])
	{
		const float length = Length(v);
		if (length > 0.0f)
		{
			for (int i = 0; i < 3; ++i)
				v[i] /= length;
		}
		return length;
	}

	void Copy(const float in[3], float out[3])
	{
		for (int i = 0; i < 3; ++i)
			out[i] = in[i];
	}

	// The command being run, with the state it changes
	struct Move
	{
		PlayerState& state;
		PlayerCommand cmd; // a copy: crouching scales its movement
		const PlayerMoveVars& vars;
		const PlayerMoveWorld& world;
		float forward[3] = {};
		float right[3] = {};
		float up[3] = {};
		float frameTime = 0.0f;
	};

	void Trace(const Move& m, const float start[3], const float end[3], CollisionTrace& out)
	{
		if (m.world.trace)
		{
			m.world.trace(m.state.hull, start, end, out);
			return;
		}
		out = CollisionTrace();
		Copy(end, out.endPos);
	}

	void Touched(const Move& m, const CollisionTrace& trace)
	{
		// The world (solid 0) has nothing to be told
		if (trace.hitSolid > 0 && m.world.touched)
			m.world.touched(trace);
	}

	bool TestPosition(const Move& m, const float origin[3])
	{
		CollisionTrace trace;
		Trace(m, origin, origin, trace);
		return !trace.startSolid;
	}

	void CheckVelocity(Move& m)
	{
		for (float& component : m.state.velocity)
		{
			if (!std::isfinite(component))
				component = 0.0f;
			else if (component > m.vars.maxVelocity)
				component = m.vars.maxVelocity;
			else if (component < -m.vars.maxVelocity)
				component = -m.vars.maxVelocity;
		}
	}

	// PM_ClipVelocity: removes the part of in going into the plane (overbounce 1 slides along it)
	int ClipVelocity(const float in[3], const float normal[3], float out[3], float overbounce)
	{
		int blocked = 0;
		if (normal[2] > 0.0f)
			blocked |= 1; // floor
		if (normal[2] == 0.0f)
			blocked |= 2; // step or wall
		const float backoff = Dot(in, normal) * overbounce;
		for (int i = 0; i < 3; ++i)
		{
			out[i] = in[i] - normal[i] * backoff;
			if (out[i] > -kStopEpsilon && out[i] < kStopEpsilon)
				out[i] = 0.0f;
		}
		return blocked;
	}

	// PM_CatagorizePosition without water: on the ground when a short trace down hits a
	// surface flat enough to stand on, and then snapped onto it
	void CategorizePosition(Move& m)
	{
		PlayerState& s = m.state;
		if (s.velocity[2] > kLeaveGroundSpeed)
		{
			s.groundSolid = -1;
			return;
		}
		const float point[3] = { s.origin[0], s.origin[1], s.origin[2] - 2.0f };
		CollisionTrace trace;
		Trace(m, s.origin, point, trace);
		if (trace.planeNormal[2] < kGroundNormalZ)
		{
			s.groundSolid = -1;
		}
		else
		{
			s.groundSolid = trace.hitSolid;
			if (!trace.startSolid && !trace.allSolid)
				Copy(trace.endPos, s.origin);
		}
		Touched(m, trace);
	}

	// PM_FlyMove: moves by velocity * frameTime, sliding along whatever is hit. Returns the
	// GoldSrc blocked flags (1 floor, 2 wall or step).
	int FlyMove(Move& m)
	{
		PlayerState& s = m.state;
		int blocked = 0;
		int numPlanes = 0;
		float planes[kMaxClipPlanes][3];
		float originalVelocity[3], primalVelocity[3], newVelocity[3];
		Copy(s.velocity, originalVelocity);
		Copy(s.velocity, primalVelocity);
		float allFraction = 0.0f;
		float timeLeft = m.frameTime;

		for (int bump = 0; bump < kNumBumps; ++bump)
		{
			if (s.velocity[0] == 0.0f && s.velocity[1] == 0.0f && s.velocity[2] == 0.0f)
				break;

			float end[3];
			for (int i = 0; i < 3; ++i)
				end[i] = s.origin[i] + timeLeft * s.velocity[i];
			CollisionTrace trace;
			Trace(m, s.origin, end, trace);
			allFraction += trace.fraction;

			if (trace.allSolid)
			{
				// Entirely inside solid (can happen with a bad map): don't build up velocity
				s.velocity[0] = s.velocity[1] = s.velocity[2] = 0.0f;
				return 4;
			}
			if (trace.fraction > 0.0f)
			{
				// Covered some distance: the planes hit before no longer limit this one
				Copy(trace.endPos, s.origin);
				Copy(s.velocity, originalVelocity);
				numPlanes = 0;
			}
			if (trace.fraction == 1.0f)
				break; // moved the whole way

			Touched(m, trace);
			if (trace.planeNormal[2] > kGroundNormalZ)
				blocked |= 1;
			if (trace.planeNormal[2] == 0.0f)
				blocked |= 2;

			timeLeft -= timeLeft * trace.fraction;

			if (numPlanes >= kMaxClipPlanes)
			{
				// Wedged between more planes than can be handled: stop
				s.velocity[0] = s.velocity[1] = s.velocity[2] = 0.0f;
				break;
			}
			Copy(trace.planeNormal, planes[numPlanes]);
			++numPlanes;

			if (s.groundSolid == -1)
			{
				// In the air the velocity is clipped by every plane hit in turn. GoldSrc's
				// overbounce here is 1 + sv_bounce * (1 - the player's friction), and a player's
				// friction is 1, so it slides along walls without bouncing.
				for (int i = 0; i < numPlanes; ++i)
				{
					ClipVelocity(originalVelocity, planes[i], newVelocity, 1.0f);
					if (planes[i][2] > kGroundNormalZ)
						Copy(newVelocity, originalVelocity);
				}
				Copy(newVelocity, s.velocity);
				Copy(newVelocity, originalVelocity);
			}
			else
			{
				// On the ground: find a plane whose clipped velocity does not go into any of the
				// others; with none, follow the crease between two planes, or stop in a corner
				int i = 0;
				for (; i < numPlanes; ++i)
				{
					ClipVelocity(originalVelocity, planes[i], s.velocity, 1.0f);
					int j = 0;
					for (; j < numPlanes; ++j)
					{
						if (j != i && Dot(s.velocity, planes[j]) < 0.0f)
							break;
					}
					if (j == numPlanes)
						break;
				}
				if (i == numPlanes)
				{
					if (numPlanes != 2)
					{
						s.velocity[0] = s.velocity[1] = s.velocity[2] = 0.0f;
						break;
					}
					const float dir[3] =
					{
						planes[0][1] * planes[1][2] - planes[0][2] * planes[1][1],
						planes[0][2] * planes[1][0] - planes[0][0] * planes[1][2],
						planes[0][0] * planes[1][1] - planes[0][1] * planes[1][0],
					};
					const float d = Dot(dir, s.velocity);
					for (int k = 0; k < 3; ++k)
						s.velocity[k] = dir[k] * d;
				}
			}

			// Turned back against the way the move started: stop dead to avoid jittering in corners
			if (Dot(s.velocity, primalVelocity) <= 0.0f)
			{
				s.velocity[0] = s.velocity[1] = s.velocity[2] = 0.0f;
				break;
			}
		}

		if (allFraction == 0.0f)
			s.velocity[0] = s.velocity[1] = s.velocity[2] = 0.0f;
		return blocked;
	}

	void Accelerate(Move& m, const float wishDir[3], float wishSpeed, float accel)
	{
		const float currentSpeed = Dot(m.state.velocity, wishDir);
		const float addSpeed = wishSpeed - currentSpeed;
		if (addSpeed <= 0.0f)
			return;
		float accelSpeed = accel * m.frameTime * wishSpeed;
		if (accelSpeed > addSpeed)
			accelSpeed = addSpeed;
		for (int i = 0; i < 3; ++i)
			m.state.velocity[i] += accelSpeed * wishDir[i];
	}

	// PM_AirAccelerate: the speed gained along wishDir is capped at 30, but the acceleration
	// still scales with the full wish speed. Turning while strafing keeps the velocity's part
	// along wishDir under 30, so the player gains speed: air strafing.
	void AirAccelerate(Move& m, const float wishDir[3], float wishSpeed, float accel)
	{
		const float cappedSpeed = wishSpeed > 30.0f ? 30.0f : wishSpeed;
		const float currentSpeed = Dot(m.state.velocity, wishDir);
		const float addSpeed = cappedSpeed - currentSpeed;
		if (addSpeed <= 0.0f)
			return;
		float accelSpeed = accel * wishSpeed * m.frameTime;
		if (accelSpeed > addSpeed)
			accelSpeed = addSpeed;
		for (int i = 0; i < 3; ++i)
			m.state.velocity[i] += accelSpeed * wishDir[i];
	}

	// The horizontal direction and speed the command asks for, at most maxspeed
	float WishDirection(Move& m, float wishDir[3])
	{
		float forward[3] = { m.forward[0], m.forward[1], 0.0f };
		float right[3] = { m.right[0], m.right[1], 0.0f };
		Normalize(forward);
		Normalize(right);
		for (int i = 0; i < 2; ++i)
			wishDir[i] = forward[i] * m.cmd.forwardMove + right[i] * m.cmd.sideMove;
		wishDir[2] = 0.0f;
		float wishSpeed = Normalize(wishDir);
		if (wishSpeed > m.vars.maxSpeed)
			wishSpeed = m.vars.maxSpeed;
		return wishSpeed;
	}

	void Friction(Move& m)
	{
		PlayerState& s = m.state;
		const float speed = Length(s.velocity);
		if (speed < 0.1f)
			return;

		float drop = 0.0f;
		if (s.groundSolid != -1)
		{
			// Edge friction: with nothing under the box a little ahead (a drop), friction is
			// stronger so the player does not slide off ledges as easily
			const float start[3] =
			{
				s.origin[0] + s.velocity[0] / speed * kEdgeProbeAhead,
				s.origin[1] + s.velocity[1] / speed * kEdgeProbeAhead,
				s.origin[2] + kCollisionHullMins[s.hull][2],
			};
			const float stop[3] = { start[0], start[1], start[2] - kEdgeProbeDown };
			CollisionTrace trace;
			Trace(m, start, stop, trace);
			const float friction = trace.fraction == 1.0f ? m.vars.friction * m.vars.edgeFriction : m.vars.friction;
			// Slow movement stops as if at stopspeed, so the player comes to rest quickly
			const float control = speed < m.vars.stopSpeed ? m.vars.stopSpeed : speed;
			drop += control * friction * m.frameTime;
		}

		float newSpeed = speed - drop;
		if (newSpeed < 0.0f)
			newSpeed = 0.0f;
		newSpeed /= speed;
		for (float& component : s.velocity)
			component *= newSpeed;
	}

	// PM_WalkMove: accelerate along the ground, then move; when blocked, also try the move
	// stepped up by stepsize and back down, and keep whichever went further
	void WalkMove(Move& m)
	{
		PlayerState& s = m.state;
		float wishDir[3];
		const float wishSpeed = WishDirection(m, wishDir);

		s.velocity[2] = 0.0f;
		Accelerate(m, wishDir, wishSpeed, m.vars.accelerate);
		s.velocity[2] = 0.0f;

		if (Length(s.velocity) < 1.0f)
		{
			s.velocity[0] = s.velocity[1] = s.velocity[2] = 0.0f;
			return;
		}

		const int32_t oldGround = s.groundSolid;
		const float dest[3] = { s.origin[0] + s.velocity[0] * m.frameTime, s.origin[1] + s.velocity[1] * m.frameTime, s.origin[2] };
		CollisionTrace trace;
		Trace(m, s.origin, dest, trace);
		if (trace.fraction == 1.0f)
		{
			Copy(trace.endPos, s.origin);
			return;
		}
		if (oldGround == -1)
			return; // stairs are not climbed from the air

		float original[3], originalVelocity[3];
		Copy(s.origin, original);
		Copy(s.velocity, originalVelocity);

		// Slide along the floor
		FlyMove(m);
		float down[3], downVelocity[3];
		Copy(s.origin, down);
		Copy(s.velocity, downVelocity);

		// And the same move from stepsize higher, then back down onto whatever is there
		Copy(original, s.origin);
		Copy(originalVelocity, s.velocity);
		float upDest[3] = { s.origin[0], s.origin[1], s.origin[2] + m.vars.stepSize };
		Trace(m, s.origin, upDest, trace);
		if (!trace.startSolid && !trace.allSolid)
			Copy(trace.endPos, s.origin);
		FlyMove(m);
		const float downDest[3] = { s.origin[0], s.origin[1], s.origin[2] - m.vars.stepSize };
		Trace(m, s.origin, downDest, trace);

		bool useDown = false;
		if (trace.planeNormal[2] < kGroundNormalZ)
		{
			// Not back on something to stand on: the stepped move is no good
			useDown = true;
		}
		else
		{
			if (!trace.startSolid && !trace.allSolid)
				Copy(trace.endPos, s.origin);
			const float downDist = (down[0] - original[0]) * (down[0] - original[0]) + (down[1] - original[1]) * (down[1] - original[1]);
			const float upDist = (s.origin[0] - original[0]) * (s.origin[0] - original[0]) + (s.origin[1] - original[1]) * (s.origin[1] - original[1]);
			useDown = downDist > upDist;
		}

		if (useDown)
		{
			Copy(down, s.origin);
			Copy(downVelocity, s.velocity);
		}
		else
		{
			// Keep the vertical speed of the floor slide
			s.velocity[2] = downVelocity[2];
		}
	}

	void AirMove(Move& m)
	{
		float wishDir[3];
		const float wishSpeed = WishDirection(m, wishDir);
		AirAccelerate(m, wishDir, wishSpeed, m.vars.airAccelerate);
		FlyMove(m);
	}

	// Half the gravity before the move and half after, so a jump's arc is exact whatever the
	// frame time
	void AddHalfGravity(Move& m)
	{
		m.state.velocity[2] -= m.vars.gravity * 0.5f * m.frameTime;
		CheckVelocity(m);
	}

	void Jump(Move& m)
	{
		PlayerState& s = m.state;
		if (s.groundSolid == -1)
		{
			// Held in the air: it has to be pressed again after landing
			s.oldButtons |= PLAYER_IN_JUMP;
			return;
		}
		if (s.oldButtons & PLAYER_IN_JUMP)
			return; // no pogo stick: holding jump does not jump again

		s.groundSolid = -1;

		const float maxScaledSpeed = kBunnyJumpMaxSpeedFactor * m.vars.maxSpeed;
		const float speed = Length(s.velocity);
		if (maxScaledSpeed > 0.0f && speed > maxScaledSpeed)
		{
			const float fraction = (maxScaledSpeed / speed) * 0.65f;
			for (float& component : s.velocity)
				component *= fraction;
		}

		s.velocity[2] = kJumpSpeed;
		AddHalfGravity(m);
		s.oldButtons |= PLAYER_IN_JUMP;
	}

	// PM_FixPlayerCrouchStuck: after the hull changed, move up or down a unit at a time (36 at
	// most) until the box fits
	void FixCrouchStuck(Move& m, float direction)
	{
		PlayerState& s = m.state;
		if (TestPosition(m, s.origin))
			return;
		float test[3];
		Copy(s.origin, test);
		for (int i = 0; i < 36; ++i)
		{
			s.origin[2] += direction;
			if (TestPosition(m, s.origin))
				return;
		}
		Copy(test, s.origin);
	}

	float SplineFraction(float value, float scale)
	{
		value *= scale;
		const float squared = value * value;
		return 3.0f * squared - 2.0f * squared * value;
	}

	// PM_UnDuck, GoldSrc's way. On the ground the origin first moves up by the difference of the
	// hulls (18) so the feet stay where they are. This also happens when duck is let go before
	// the crouch finished, while the standing hull is still in use, which lifts the player 18
	// units (the "duck tap" GoldSrc players know).
	void UnDuck(Move& m)
	{
		PlayerState& s = m.state;
		float newOrigin[3];
		Copy(s.origin, newOrigin);
		if (s.groundSolid != -1)
		{
			for (int i = 0; i < 3; ++i)
				newOrigin[i] += kCollisionHullMins[COLLISION_HULL_CROUCHING][i] - kCollisionHullMins[COLLISION_HULL_STANDING][i];
		}

		CollisionTrace trace;
		Trace(m, newOrigin, newOrigin, trace);
		if (trace.startSolid)
			return;

		s.hull = COLLISION_HULL_STANDING;
		Trace(m, newOrigin, newOrigin, trace);
		if (trace.startSolid)
		{
			// No room to stand up: stay crouched until there is
			s.hull = COLLISION_HULL_CROUCHING;
			return;
		}

		s.ducked = false;
		s.inDuck = false;
		s.viewHeight = PLAYER_VIEW_HEIGHT;
		s.duckTimeMs = 0.0f;
		Copy(newOrigin, s.origin);
		CategorizePosition(m);
	}

	// PM_Duck: pressing duck starts a 0.4 s crouch (immediate in the air); the hull switches
	// to the crouching one when it ends, with the origin lowered so the feet stay put. The eye
	// height follows a spline meanwhile. Letting go stands up once there is room.
	void Duck(Move& m)
	{
		PlayerState& s = m.state;
		const uint32_t buttonsChanged = s.oldButtons ^ m.cmd.buttons;
		const uint32_t pressed = buttonsChanged & m.cmd.buttons;
		if (m.cmd.buttons & PLAYER_IN_DUCK)
			s.oldButtons |= PLAYER_IN_DUCK;
		else
			s.oldButtons &= ~static_cast<uint32_t>(PLAYER_IN_DUCK);

		if (s.ducked)
		{
			m.cmd.forwardMove *= kDuckSpeedScale;
			m.cmd.sideMove *= kDuckSpeedScale;
			m.cmd.upMove *= kDuckSpeedScale;
		}

		if (!(m.cmd.buttons & PLAYER_IN_DUCK) && !s.inDuck && !s.ducked)
			return;

		if (!(m.cmd.buttons & PLAYER_IN_DUCK))
		{
			UnDuck(m);
			return;
		}

		if ((pressed & PLAYER_IN_DUCK) && !s.ducked)
		{
			s.duckTimeMs = 1000.0f;
			s.inDuck = true;
		}
		if (!s.inDuck)
			return;

		const float time = (std::max)(0.0f, 1.0f - s.duckTimeMs / 1000.0f);
		if (s.duckTimeMs / 1000.0f <= 1.0f - kTimeToDuck || s.groundSolid == -1)
		{
			// Crouched: in the air the box just shrinks about its centre, pulling the feet up
			s.hull = COLLISION_HULL_CROUCHING;
			s.viewHeight = PLAYER_DUCK_VIEW_HEIGHT;
			s.ducked = true;
			s.inDuck = false;
			if (s.groundSolid != -1)
			{
				for (int i = 0; i < 3; ++i)
					s.origin[i] -= kCollisionHullMins[COLLISION_HULL_CROUCHING][i] - kCollisionHullMins[COLLISION_HULL_STANDING][i];
				FixCrouchStuck(m, 1.0f);
				CategorizePosition(m);
			}
		}
		else
		{
			// Still going down: the origin has not moved yet, so the eye goes below the
			// crouched eye height by the 18 units the origin will drop
			const float more = kCollisionHullMins[COLLISION_HULL_CROUCHING][2] - kCollisionHullMins[COLLISION_HULL_STANDING][2];
			const float fraction = SplineFraction(time, 1.0f / kTimeToDuck);
			s.viewHeight = (PLAYER_DUCK_VIEW_HEIGHT - more) * fraction + PLAYER_VIEW_HEIGHT * (1.0f - fraction);
		}
	}
}

bool PlayerMove_TestPosition(const PlayerState& state, const PlayerMoveWorld& world, const float origin[3])
{
	CollisionTrace trace;
	if (!world.trace)
		return true;
	world.trace(state.hull, origin, origin, trace);
	return !trace.startSolid;
}

bool PlayerMove_Unstick(PlayerState& state, const PlayerMoveWorld& world)
{
	if (PlayerMove_TestPosition(state, world, state.origin))
		return true;
	// Small nudges first, up before sideways before down, like GoldSrc's stuck table
	static const float kDistances[] = { 0.125f, 1.0f, 2.0f };
	static const float kSigns[] = { 0.0f, 1.0f, -1.0f };
	for (float distance : kDistances)
	{
		for (float z : kSigns)
		{
			for (float x : kSigns)
			{
				for (float y : kSigns)
				{
					if (x == 0.0f && y == 0.0f && z == 0.0f)
						continue;
					const float test[3] = { state.origin[0] + x * distance, state.origin[1] + y * distance, state.origin[2] + z * distance };
					if (PlayerMove_TestPosition(state, world, test))
					{
						Copy(test, state.origin);
						return true;
					}
				}
			}
		}
	}
	return false;
}

void PlayerMove_Run(PlayerState& state, const PlayerCommand& command, const PlayerMoveVars& vars, const PlayerMoveWorld& world)
{
	Move m{ state, command, vars, world };
	m.frameTime = command.frameTime;
	if (m.frameTime <= 0.0f)
		return;

	// PM_CheckParamters: the command's speed is at most maxspeed
	const float speed = std::sqrt(m.cmd.forwardMove * m.cmd.forwardMove + m.cmd.sideMove * m.cmd.sideMove + m.cmd.upMove * m.cmd.upMove);
	if (speed != 0.0f && speed > vars.maxSpeed)
	{
		const float ratio = vars.maxSpeed / speed;
		m.cmd.forwardMove *= ratio;
		m.cmd.sideMove *= ratio;
		m.cmd.upMove *= ratio;
	}
	Collision_AngleVectors(m.cmd.viewAngles, m.forward, m.right, m.up);

	if (state.duckTimeMs > 0.0f)
	{
		state.duckTimeMs -= m.frameTime * 1000.0f;
		if (state.duckTimeMs < 0.0f)
			state.duckTimeMs = 0.0f;
	}

	if (!PlayerMove_Unstick(state, world))
		return; // can't move, stuck

	CategorizePosition(m);
	if (state.groundSolid == -1)
		state.fallVelocity = -state.velocity[2];

	Duck(m);

	AddHalfGravity(m);
	if (m.cmd.buttons & PLAYER_IN_JUMP)
		Jump(m);
	else
		state.oldButtons &= ~static_cast<uint32_t>(PLAYER_IN_JUMP);

	// Friction before the new acceleration, so it works against what the player already had
	if (state.groundSolid != -1)
	{
		state.velocity[2] = 0.0f;
		Friction(m);
	}
	CheckVelocity(m);

	if (state.groundSolid != -1)
		WalkMove(m);
	else
		AirMove(m);

	CategorizePosition(m);
	CheckVelocity(m);
	AddHalfGravity(m);
	if (state.groundSolid != -1)
	{
		state.velocity[2] = 0.0f;
		state.fallVelocity = 0.0f;
	}
}
