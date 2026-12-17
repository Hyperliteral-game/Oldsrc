// Runs the engine's player movement (oldsrc/PlayerMove.cpp) and traces (oldsrc/Collision.cpp)
// on the test map from tools/make_test_bsp.py, without a window, at the engine's fixed 100
// commands per second, and checks what GoldSrc's movement rules say should happen: walking
// speed, jump height, stairs, ramps, ledges, crouching under the beam, air strafing and fast
// moves that must not pass through thin walls. Everything is deterministic.
// When the map has a trigger_changelevel and the map it names lies next to it (make_test_bsp.py
// --second-map), the walk through it and back is checked too: where the player arrives by the
// landmark offset must be free and outside the other map's trigger_changelevel.
//
// Usage: MovementTest [test_box.bsp]
//   default: ..\valve\maps\test_box.bsp next to the test's folder (oldsrc\x64\<Config>\valve)
// The coordinates below are those of the course in tools/make_test_bsp.py (COURSE).

#include "BspGS.h"
#include "Collision.h"
#include "PlayerMove.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace
{
	int g_Failures = 0;
	int g_Checks = 0;

	void Check(bool condition, const char* what, double value = 0.0)
	{
		++g_Checks;
		if (!condition)
		{
			++g_Failures;
			std::printf("FAIL: %s (got %.3f)\n", what, value);
		}
		else
		{
			std::printf("ok:   %s (%.3f)\n", what, value);
		}
	}

	constexpr float kTick = 0.01f;   // seconds per command, as Player.cpp runs them
	constexpr float kForwardSpeed = 400.0f; // cl_forwardspeed, clamped to sv_maxspeed by the movement
	constexpr float kOnFloor = 36.03125f;   // standing origin on the floor: hull half height + DIST_EPSILON

	struct World
	{
		BspFile bsp;
		std::vector<CollisionSolid> solids;
		PlayerMoveWorld move;
	};

	bool LoadWorld(const char* path, World& world)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
			return false;
		const std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		std::string error;
		std::optional<BspFile> bsp = ParseBsp(data.data(), data.size(), &error);
		if (!bsp)
		{
			std::printf("%s: %s\n", path, error.c_str());
			return false;
		}
		world.bsp = std::move(*bsp);
		// The world and the map's two func_walls (no origin), as the engine's default solid list
		// has them
		for (size_t model = 0; model < world.bsp.models.size(); ++model)
		{
			CollisionSolid solid;
			solid.model = model;
			world.solids.push_back(solid);
		}
		World* self = &world;
		world.move.trace = [self](int hull, const float start[3], const float end[3], CollisionTrace& out)
			{
				Collision_Trace(self->bsp, self->solids.data(), self->solids.size(), hull, start, end, out);
			};
		return true;
	}

	PlayerState PlayerAt(float x, float y, float z)
	{
		PlayerState state;
		state.origin[0] = x;
		state.origin[1] = y;
		state.origin[2] = z;
		return state;
	}

	PlayerCommand Command(float yaw, float forward, float side, uint32_t buttons)
	{
		PlayerCommand cmd;
		cmd.viewAngles[1] = yaw;
		cmd.forwardMove = forward;
		cmd.sideMove = side;
		cmd.buttons = buttons;
		cmd.frameTime = kTick;
		return cmd;
	}

	void Run(PlayerState& state, const PlayerCommand& cmd, const World& world, float seconds)
	{
		const int ticks = static_cast<int>(std::lround(seconds / kTick));
		for (int i = 0; i < ticks; ++i)
			PlayerMove_Run(state, cmd, PlayerMoveVars(), world.move);
	}

	float HorizontalSpeed(const PlayerState& state)
	{
		return std::sqrt(state.velocity[0] * state.velocity[0] + state.velocity[1] * state.velocity[1]);
	}

	struct LevelLink
	{
		std::string map;
		float landmark[3] = {};
		float triggerMins[3] = {};
		float triggerMaxs[3] = {};
		float triggerCentre[3] = {};
	};

	bool ReadVector(const BspEntity& entity, const char* key, float out[3])
	{
		const std::string* text = entity.Find(key);
		return text && sscanf_s(text->c_str(), "%f %f %f", &out[0], &out[1], &out[2]) == 3;
	}

	// The map's first trigger_changelevel (a point entity with mins and maxs, as the test maps
	// have them) and the info_landmark it names
	bool FindLevelLink(const BspFile& bsp, LevelLink& out)
	{
		for (const BspEntity& trigger : bsp.entities)
		{
			const std::string* classname = trigger.Find("classname");
			const std::string* map = trigger.Find("map");
			const std::string* landmark = trigger.Find("landmark");
			float origin[3], mins[3], maxs[3];
			if (!classname || *classname != "trigger_changelevel" || !map || !landmark || !ReadVector(trigger, "origin", origin) ||
				!ReadVector(trigger, "mins", mins) || !ReadVector(trigger, "maxs", maxs))
				continue;
			for (const BspEntity& point : bsp.entities)
			{
				const std::string* pointClass = point.Find("classname");
				const std::string* name = point.Find("targetname");
				if (pointClass && *pointClass == "info_landmark" && name && *name == *landmark && ReadVector(point, "origin", out.landmark))
				{
					out.map = *map;
					for (int i = 0; i < 3; ++i)
					{
						out.triggerMins[i] = origin[i] + mins[i];
						out.triggerMaxs[i] = origin[i] + maxs[i];
						out.triggerCentre[i] = origin[i];
					}
					return true;
				}
			}
		}
		return false;
	}

	// As the engine touches triggers: the bounds of both grow by a unit on every side
	bool InTrigger(const PlayerState& state, const LevelLink& link)
	{
		for (int i = 0; i < 3; ++i)
		{
			if (state.origin[i] + kCollisionHullMins[state.hull][i] - 2.0f > link.triggerMaxs[i] ||
				state.origin[i] + kCollisionHullMaxs[state.hull][i] + 2.0f < link.triggerMins[i])
				return false;
		}
		return true;
	}

	// Walks towards the trigger_changelevel of from (along x) until the player touches it, then
	// moves the player to the other map by the landmark offset, as ChangeLevel.cpp does
	bool WalkThroughLevelChange(PlayerState& state, const World& from, const LevelLink& fromLink, const LevelLink& toLink, const char* what)
	{
		const float yaw = fromLink.triggerCentre[0] > state.origin[0] ? 0.0f : 180.0f;
		const PlayerCommand cmd = Command(yaw, kForwardSpeed, 0.0f, 0);
		int commands = 0;
		while (!InTrigger(state, fromLink) && commands < 500)
		{
			PlayerMove_Run(state, cmd, PlayerMoveVars(), from.move);
			++commands;
		}
		Check(InTrigger(state, fromLink), what, state.origin[0]);
		if (!InTrigger(state, fromLink))
			return false;
		for (int i = 0; i < 3; ++i)
			state.origin[i] = toLink.landmark[i] + (state.origin[i] - fromLink.landmark[i]);
		state.groundSolid = -1;
		return true;
	}

	void TestLevelChange(const World& world, const std::string& path)
	{
		LevelLink link;
		if (!FindLevelLink(world.bsp, link))
			return;
		const size_t slash = path.find_last_of("\\/");
		const std::string nextPath = (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + link.map + ".bsp";
		World next;
		if (!LoadWorld(nextPath.c_str(), next))
		{
			std::printf("-- level change: %s not found, skipped\n", nextPath.c_str());
			return;
		}
		std::printf("-- level change to %s and back\n", link.map.c_str());
		LevelLink back;
		Check(FindLevelLink(next.bsp, back), "the next map has a trigger_changelevel and the landmark");
		if (back.map.empty())
			return;

		// From 128 units on the room's side of the trigger, walking straight at it
		PlayerState state = PlayerAt(link.triggerCentre[0] - (link.triggerCentre[0] > 0.0f ? 128.0f : -128.0f), 0.0f, kOnFloor);
		if (!WalkThroughLevelChange(state, world, link, back, "walking in reaches the trigger_changelevel"))
			return;
		Check(PlayerMove_TestPosition(state, next.move, state.origin), "the player fits where it arrives", state.origin[0]);
		Check(!InTrigger(state, back), "it arrives outside the next map's trigger_changelevel", state.origin[0]);
		Check(std::fabs(state.velocity[0]) > 200.0f, "it arrives still walking", state.velocity[0]);
		// A moment on the new map, then the way back
		Run(state, Command(0.0f, 0.0f, 0.0f, 0), next, 0.5f);
		if (!WalkThroughLevelChange(state, next, back, link, "walking back reaches the next map's trigger_changelevel"))
			return;
		Check(PlayerMove_TestPosition(state, world.move, state.origin), "back on the first map the player fits", state.origin[0]);
		Check(!InTrigger(state, link), "and is outside the trigger it came through", state.origin[0]);
		Check(back.map + ".bsp" == path.substr(slash + 1), "the next map leads back to this one");
	}

	void TestTraces(const World& world)
	{
		std::printf("-- traces\n");
		const CollisionSolid* solids = world.solids.data();
		const size_t count = world.solids.size();
		// Standing hull straight down onto the first step (top at 16)
		const float start[3] = { -400.0f, 96.0f, 90.0f };
		const float end[3] = { -400.0f, 96.0f, 0.0f };
		CollisionTrace trace;
		Collision_Trace(world.bsp, solids, count, COLLISION_HULL_STANDING, start, end, trace);
		Check(trace.fraction < 1.0f && std::fabs(trace.endPos[2] - (52.0f + COLLISION_DIST_EPSILON)) < 0.01f, "hull 1 down onto the step stops 1/32 above 16 + 36", trace.endPos[2]);
		Check(trace.planeNormal[2] == 1.0f && trace.hitSolid == 0, "the step's top was hit, in the world", trace.planeNormal[2]);
		// A point (hull 0) the same way reaches the step's top itself
		Collision_Trace(world.bsp, solids, count, COLLISION_HULL_POINT, start, end, trace);
		Check(std::fabs(trace.endPos[2] - (16.0f + COLLISION_DIST_EPSILON)) < 0.01f, "a point down onto the step stops at 16", trace.endPos[2]);
		// Into the fence (func_wall, model 2, x -160..-156): the standing hull stops 16 before it
		const float a[3] = { -300.0f, 0.0f, 60.0f };
		const float b[3] = { 0.0f, 0.0f, 60.0f };
		Collision_Trace(world.bsp, solids, count, COLLISION_HULL_STANDING, a, b, trace);
		Check(trace.hitSolid == 2 && std::fabs(trace.endPos[0] - (-176.0f - COLLISION_DIST_EPSILON)) < 0.01f, "hull 1 stops at the fence (brush entity 2)", trace.endPos[0]);
		Check(trace.planeNormal[0] == -1.0f, "the fence's plane faces the move", trace.planeNormal[0]);
		// Starting inside solid
		const float inside[3] = { -400.0f, 96.0f, 8.0f };
		Collision_Trace(world.bsp, solids, count, COLLISION_HULL_POINT, inside, b, trace);
		Check(trace.startSolid && trace.fraction == 0.0f, "a trace from inside the step starts solid", trace.fraction);
		// Inside the fence and on the floor: the world stops the move at once without starting
		// solid, which must not hide that the move starts in the fence (a later solid)
		const float inFence[3] = { -158.0f, 0.0f, 0.01f };
		const float intoFloor[3] = { -158.0f, 0.0f, -10.0f };
		Collision_Trace(world.bsp, solids, count, COLLISION_HULL_POINT, inFence, intoFloor, trace);
		Check(trace.startSolid && trace.hitSolid == 2, "starting inside a brush entity shows even when the world stops the move", static_cast<float>(trace.hitSolid));
		// Down the walkable ramp's slope: the plane is the slope, normal z = 64 / sqrt(64^2 + 32^2)
		const float rampStart[3] = { -416.0f, -96.0f, 90.0f };
		const float rampEnd[3] = { -416.0f, -96.0f, 0.0f };
		Collision_Trace(world.bsp, solids, count, COLLISION_HULL_STANDING, rampStart, rampEnd, trace);
		Check(std::fabs(trace.planeNormal[2] - 0.8944f) < 0.001f, "the ramp's plane", trace.planeNormal[2]);
		// A box of any size: 32x32x72 with its origin at the feet uses hull 1, moved up by 36
		const float mins[3] = { -16.0f, -16.0f, 0.0f };
		const float maxs[3] = { 16.0f, 16.0f, 72.0f };
		float offset[3];
		const int hull = Collision_HullForBox(mins, maxs, offset);
		Check(hull == COLLISION_HULL_STANDING && offset[2] == 36.0f, "box 32x32x72 at the feet is hull 1 offset 36", offset[2]);
	}

	void TestWalk(const World& world)
	{
		std::printf("-- walking\n");
		PlayerState state = PlayerAt(-420.0f, 0.0f, kOnFloor + 1.0f);
		Run(state, Command(0.0f, 0.0f, 0.0f, 0), world, 0.2f);
		Check(state.groundSolid == 0 && std::fabs(state.origin[2] - kOnFloor) < 0.01f, "lands on the floor at 36.03", state.origin[2]);

		// Accelerate to full speed (sv_accelerate 10: about 0.15 s), then measure
		Run(state, Command(0.0f, kForwardSpeed, 0.0f, 0), world, 0.3f);
		Check(std::fabs(HorizontalSpeed(state) - 320.0f) < 0.5f, "walking speed is sv_maxspeed 320", HorizontalSpeed(state));
		const float x0 = state.origin[0];
		Run(state, Command(0.0f, kForwardSpeed, 0.0f, 0), world, 0.4f);
		Check(std::fabs((state.origin[0] - x0) - 128.0f) < 1.0f, "covers maxspeed * 0.4 s = 128 units", state.origin[0] - x0);
		Check(std::fabs(state.origin[2] - kOnFloor) < 0.01f && std::fabs(state.origin[1]) < 0.01f, "stays on the floor and on its line", state.origin[2]);

		// Friction stops it: from 320, about 0.3 s
		Run(state, Command(0.0f, 0.0f, 0.0f, 0), world, 0.5f);
		Check(HorizontalSpeed(state) == 0.0f, "friction stops the player within 0.5 s", HorizontalSpeed(state));

		// Into the fence at full speed: stops 16 units (half the box) in front of it
		Run(state, Command(0.0f, kForwardSpeed, 0.0f, 0), world, 1.0f);
		Check(std::fabs(state.origin[0] - (-176.0f)) < 0.05f, "walking into the fence stops at its face - 16", state.origin[0]);

		// +speed (walk): cl_movespeedkey 0.3 of 400 is 120
		PlayerState slow = PlayerAt(-420.0f, 0.0f, kOnFloor);
		Run(slow, Command(0.0f, kForwardSpeed * 0.3f, 0.0f, 0), world, 0.5f);
		Check(std::fabs(HorizontalSpeed(slow) - 120.0f) < 0.5f, "walking with +speed: 120", HorizontalSpeed(slow));
	}

	void TestJump(const World& world)
	{
		std::printf("-- jumping\n");
		PlayerState state = PlayerAt(-300.0f, 0.0f, kOnFloor);
		Run(state, Command(0.0f, 0.0f, 0.0f, 0), world, 0.05f);
		const float ground = state.origin[2];
		float apex = ground;
		int airTicks = 0;
		PlayerMove_Run(state, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
		for (int i = 0; i < 200 && state.groundSolid == -1; ++i)
		{
			apex = (std::max)(apex, state.origin[2]);
			// Holding jump the whole time must not jump again on landing
			PlayerMove_Run(state, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
			++airTicks;
		}
		Check(std::fabs((apex - ground) - 45.0f) < 0.5f, "jump apex is 45 units", apex - ground);
		// sqrt(2 * 800 * 45) / 800 * 2 = 0.67 s up and down
		Check(std::abs(airTicks - 67) <= 2, "in the air about 0.67 s", airTicks * kTick);
		Check(std::fabs(state.origin[2] - ground) < 0.01f, "lands where it started", state.origin[2]);
		Run(state, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), world, 0.3f);
		Check(state.groundSolid == 0 && state.origin[2] == ground, "holding jump does not jump again", state.origin[2]);
		Run(state, Command(0.0f, 0.0f, 0.0f, 0), world, 0.02f);
		PlayerMove_Run(state, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
		Check(state.groundSolid == -1 && state.velocity[2] > 200.0f, "pressing it again does", state.velocity[2]);
	}

	void TestStairs(const World& world)
	{
		std::printf("-- stairs and ramps\n");
		// North band: steps of 16 to 16, 32, then the landing at 48, walking towards -X
		PlayerState state = PlayerAt(-360.0f, 96.0f, kOnFloor);
		float lastZ = state.origin[2];
		float biggestRise = 0.0f;
		for (int i = 0; i < 100; ++i)
		{
			PlayerMove_Run(state, Command(180.0f, kForwardSpeed, 0.0f, 0), PlayerMoveVars(), world.move);
			biggestRise = (std::max)(biggestRise, state.origin[2] - lastZ);
			lastZ = state.origin[2];
		}
		Check(std::fabs(state.origin[2] - (48.0f + kOnFloor)) < 0.01f && state.groundSolid == 0, "climbs the stairs onto the landing at 48", state.origin[2] - kOnFloor);
		Check(state.origin[0] < -500.0f, "and keeps walking", state.origin[0]);
		Check(biggestRise <= 16.01f, "one step (16) at a time", biggestRise);

		// South band: the ramp (normal z 0.89) up to the plateau at 32
		state = PlayerAt(-360.0f, -96.0f, kOnFloor);
		Run(state, Command(180.0f, kForwardSpeed, 0.0f, 0), world, 1.0f);
		Check(std::fabs(state.origin[2] - (32.0f + kOnFloor)) < 0.01f && state.groundSolid == 0, "walks up the ramp onto the plateau at 32", state.origin[2] - kOnFloor);
		Check(state.origin[0] < -560.0f, "at nearly full speed", state.origin[0]);

		// The steep ramp (normal z 0.45): dropped onto it, the player is never on the ground there
		// and slides down towards +X onto the floor
		state = PlayerAt(-580.0f, -32.0f, 90.0f);
		bool stoodOnSlope = false;
		for (int i = 0; i < 150; ++i)
		{
			PlayerMove_Run(state, Command(180.0f, 0.0f, 0.0f, 0), PlayerMoveVars(), world.move);
			if (state.groundSolid != -1 && state.origin[2] > kOnFloor + 0.5f)
				stoodOnSlope = true;
		}
		Check(!stoodOnSlope, "never stands on the steep ramp", 0.0);
		// Within 1/32: a trace that ends off another plane can stop closer to the floor than
		// DIST_EPSILON, and the next one cannot back away from it
		Check(state.groundSolid == 0 && std::fabs(state.origin[2] - kOnFloor) < COLLISION_DIST_EPSILON && state.origin[0] > -570.0f, "slides down to the floor in front of it", state.origin[0]);

		// Walking into the steep ramp does not climb it
		state = PlayerAt(-520.0f, -32.0f, kOnFloor);
		Run(state, Command(180.0f, kForwardSpeed, 0.0f, 0), world, 1.0f);
		Check(state.origin[2] < kOnFloor + 20.0f && state.origin[0] > -580.0f, "cannot walk up the steep ramp", state.origin[2] - kOnFloor);
	}

	void TestLedge(const World& world)
	{
		std::printf("-- ledge\n");
		// The 40-unit ledge (x -544..-480, y 0..64) is too high to step onto
		PlayerState state = PlayerAt(-400.0f, 32.0f, kOnFloor);
		Run(state, Command(180.0f, kForwardSpeed, 0.0f, 0), world, 0.6f);
		Check(std::fabs(state.origin[0] - (-464.0f)) < 0.05f && std::fabs(state.origin[2] - kOnFloor) < 0.01f, "walking into the ledge stops at it", state.origin[0]);

		// A jump at walking speed (+speed, 120) from 32 units before it: the feet are above 40
		// from 0.17 s to 0.58 s after the jump, so it clears the edge and comes down on top
		state = PlayerAt(-400.0f, 32.0f, kOnFloor);
		for (int i = 0; i < 100 && state.origin[0] > -432.0f; ++i)
			PlayerMove_Run(state, Command(180.0f, kForwardSpeed * 0.3f, 0.0f, 0), PlayerMoveVars(), world.move);
		PlayerMove_Run(state, Command(180.0f, kForwardSpeed * 0.3f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
		Run(state, Command(180.0f, 0.0f, 0.0f, 0), world, 0.8f);
		Check(std::fabs(state.origin[2] - (40.0f + kOnFloor)) < 0.01f && state.groundSolid == 0, "a running jump lands on the ledge", state.origin[2] - kOnFloor);
	}

	void TestDuck(const World& world)
	{
		std::printf("-- crouching\n");
		// Standing, the beam (bottom at 40, x -480..-448, y -64..0) blocks the way
		PlayerState state = PlayerAt(-400.0f, -32.0f, kOnFloor);
		Run(state, Command(180.0f, kForwardSpeed, 0.0f, 0), world, 0.5f);
		Check(std::fabs(state.origin[0] - (-432.0f)) < 0.05f, "standing, the beam stops the player", state.origin[0]);

		// Crouching takes 0.4 s on the ground and lowers the origin by 18
		state = PlayerAt(-400.0f, -32.0f, kOnFloor);
		Run(state, Command(180.0f, 0.0f, 0.0f, PLAYER_IN_DUCK), world, 0.2f);
		Check(!state.ducked && state.inDuck && state.viewHeight < PLAYER_VIEW_HEIGHT && state.viewHeight > PLAYER_DUCK_VIEW_HEIGHT - 18.0f,
			"halfway: still standing, the eye going down", state.viewHeight);
		Run(state, Command(180.0f, 0.0f, 0.0f, PLAYER_IN_DUCK), world, 0.25f);
		Check(state.ducked && state.hull == COLLISION_HULL_CROUCHING && std::fabs(state.origin[2] - (18.0f + COLLISION_DIST_EPSILON)) < 0.01f,
			"crouched: hull 3, origin 18 above the floor", state.origin[2]);
		Check(state.viewHeight == PLAYER_DUCK_VIEW_HEIGHT, "eye 12 above the origin", state.viewHeight);

		// Crouched speed is a third: 320 * 0.333
		Run(state, Command(180.0f, kForwardSpeed, 0.0f, PLAYER_IN_DUCK), world, 0.3f);
		Check(std::fabs(HorizontalSpeed(state) - 320.0f * 0.333f) < 0.5f, "crouched speed is 0.333 of maxspeed", HorizontalSpeed(state));
		Run(state, Command(180.0f, kForwardSpeed, 0.0f, PLAYER_IN_DUCK), world, 0.5f);
		Check(state.origin[0] < -448.0f && state.origin[0] > -480.0f, "under the beam", state.origin[0]);

		// Letting go under the beam: no room to stand, so it stays crouched
		Run(state, Command(180.0f, 0.0f, 0.0f, 0), world, 0.3f);
		Check(state.ducked && state.hull == COLLISION_HULL_CROUCHING, "stays crouched under the beam", state.origin[2]);
		Run(state, Command(180.0f, kForwardSpeed, 0.0f, 0), world, 0.4f);
		Check(state.origin[0] < -496.0f, "crawls out the other side", state.origin[0]);
		Check(!state.ducked && state.hull == COLLISION_HULL_STANDING && std::fabs(state.origin[2] - kOnFloor) < 0.01f, "and stands up there", state.origin[2]);

		// Crouching in the air is immediate and pulls the feet up 18
		state = PlayerAt(-300.0f, 0.0f, kOnFloor);
		PlayerMove_Run(state, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
		const float before = state.origin[2];
		PlayerMove_Run(state, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_DUCK), PlayerMoveVars(), world.move);
		Check(state.ducked && state.hull == COLLISION_HULL_CROUCHING && std::fabs(state.origin[2] - before) < 4.0f, "crouching in the air keeps the origin", state.origin[2] - before);
	}

	void TestAirStrafe(const World& world)
	{
		std::printf("-- air strafing\n");
		// Jump at 300 units/s, then strafe right while turning the view with the velocity: the
		// wish direction stays square to the velocity, so every command adds up to 30 sideways
		PlayerState strafed = PlayerAt(-300.0f, 0.0f, kOnFloor);
		strafed.velocity[0] = 300.0f;
		PlayerState straight = strafed;
		PlayerMove_Run(strafed, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
		PlayerMove_Run(straight, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
		const float start = HorizontalSpeed(strafed);
		for (int i = 0; i < 40; ++i)
		{
			const float yaw = std::atan2(strafed.velocity[1], strafed.velocity[0]) * 180.0f / 3.14159265f;
			PlayerMove_Run(strafed, Command(yaw, 0.0f, kForwardSpeed, 0), PlayerMoveVars(), world.move);
			PlayerMove_Run(straight, Command(0.0f, 0.0f, 0.0f, 0), PlayerMoveVars(), world.move);
		}
		Check(strafed.groundSolid == -1, "still in the air", strafed.origin[2]);
		Check(std::fabs(HorizontalSpeed(straight) - start) < 0.01f, "without input the air speed stays", HorizontalSpeed(straight));
		// sqrt(300^2 + 40 * 30^2) = 355
		Check(HorizontalSpeed(strafed) > start + 50.0f, "air strafing gains speed", HorizontalSpeed(strafed));

		// Holding forward in the air towards the velocity adds nothing past 30
		PlayerState forward = PlayerAt(-300.0f, 0.0f, kOnFloor);
		forward.velocity[0] = 300.0f;
		PlayerMove_Run(forward, Command(0.0f, 0.0f, 0.0f, PLAYER_IN_JUMP), PlayerMoveVars(), world.move);
		Run(forward, Command(0.0f, kForwardSpeed, 0.0f, 0), world, 0.4f);
		Check(std::fabs(HorizontalSpeed(forward) - start) < 0.01f, "forward in the air does not speed up", HorizontalSpeed(forward));
	}

	void TestTunnelling(const World& world)
	{
		std::printf("-- fast moves\n");
		PlayerMoveVars vars;
		// A tenth of a second at the 2000 units/s cap moves 200 units in one command: still
		// stopped by the 4-unit fence
		PlayerState state = PlayerAt(-300.0f, 0.0f, 60.0f);
		state.velocity[0] = 5000.0f;
		PlayerCommand cmd = Command(0.0f, 0.0f, 0.0f, 0);
		cmd.frameTime = 0.1f;
		PlayerMove_Run(state, cmd, vars, world.move);
		Check(state.origin[0] <= -176.0f, "200 units in one move do not pass the fence", state.origin[0]);
		for (int i = 0; i < 20; ++i)
			PlayerMove_Run(state, cmd, vars, world.move);
		Check(state.origin[0] <= -176.0f, "nor do twenty more", state.origin[0]);

		// Falling at the cap through the floor and the steps
		state = PlayerAt(-400.0f, 96.0f, 90.0f);
		state.velocity[2] = -5000.0f;
		for (int i = 0; i < 10; ++i)
			PlayerMove_Run(state, cmd, vars, world.move);
		Check(std::fabs(state.origin[2] - (16.0f + kOnFloor)) < 0.01f, "a fast fall stops on the step", state.origin[2]);

		// Every position along a long fast run is out of solid
		state = PlayerAt(-300.0f, 0.0f, kOnFloor);
		bool alwaysFree = true;
		for (int i = 0; i < 300; ++i)
		{
			state.velocity[0] = 2000.0f * std::cos(i * 0.37f);
			state.velocity[1] = 2000.0f * std::sin(i * 0.37f);
			cmd.viewAngles[1] = i * 21.0f;
			cmd.forwardMove = kForwardSpeed;
			cmd.buttons = (i % 7 == 0) ? PLAYER_IN_JUMP : 0;
			cmd.frameTime = 0.05f;
			PlayerMove_Run(state, cmd, vars, world.move);
			alwaysFree = alwaysFree && PlayerMove_TestPosition(state, world.move, state.origin);
			alwaysFree = alwaysFree && state.origin[2] >= 36.0f && state.origin[2] <= 92.0f &&
				std::fabs(state.origin[1]) <= 112.0f && state.origin[0] >= -624.0f && state.origin[0] <= 624.0f;
		}
		Check(alwaysFree, "300 random fast moves never end inside a wall or outside the room", state.origin[0]);
	}
}

int main(int argc, char** argv)
{
	std::string path = argc > 1 ? argv[1] : std::string();
	if (path.empty())
	{
		// Next to the engine: oldsrc\x64\<Config>\Tests\MovementTest.exe -> ..\valve\maps
		std::string exe = argv[0];
		const size_t slash = exe.find_last_of("\\/");
		path = (slash == std::string::npos ? std::string(".") : exe.substr(0, slash)) + "\\..\\valve\\maps\\test_box.bsp";
	}
	World world;
	if (!LoadWorld(path.c_str(), world))
	{
		std::printf("Cannot load %s. Write it with: python tools/make_test_bsp.py oldsrc/x64/<Config>/valve/maps\n", path.c_str());
		return 1;
	}
	std::printf("map %s: %zu solids\n", path.c_str(), world.solids.size());

	TestTraces(world);
	TestWalk(world);
	TestJump(world);
	TestStairs(world);
	TestLedge(world);
	TestDuck(world);
	TestAirStrafe(world);
	TestTunnelling(world);
	TestLevelChange(world, path);

	std::printf("%d checks, %d failures\n%s\n", g_Checks, g_Failures, g_Failures ? "FAIL" : "PASS");
	return g_Failures ? 1 : 0;
}
