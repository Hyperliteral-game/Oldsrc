#include "Player.h"
#include "Camera.h"
#include "ChangeLevel.h"
#include "Console.h"
#include "Cvar.h"
#include "Entity.h"
#include "EntityWorld.h"
#include "Log.h"
#include "Map.h"
#include "PlayerMove.h"
#include "WorldCollision.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
	// One movement command per 1/100 s
	constexpr double kCommandSeconds = 0.01;
	// After a long stall the backlog is dropped rather than run all at once
	constexpr int kMaxCommandsPerFrame = 25;

	struct MovementCvars
	{
		const Cvar* gravity = nullptr;
		const Cvar* stopSpeed = nullptr;
		const Cvar* maxSpeed = nullptr;
		const Cvar* accelerate = nullptr;
		const Cvar* airAccelerate = nullptr;
		const Cvar* friction = nullptr;
		const Cvar* edgeFriction = nullptr;
		const Cvar* stepSize = nullptr;
		const Cvar* maxVelocity = nullptr;
		const Cvar* forwardSpeed = nullptr;
		const Cvar* backSpeed = nullptr;
		const Cvar* sideSpeed = nullptr;
		const Cvar* upSpeed = nullptr;
		const Cvar* moveSpeedKey = nullptr;
	};

	MovementCvars g_cvars;
	PlayerState g_player;
	PlayerMoveWorld g_world;
	bool g_noclip = false;
	bool g_placed = false; // the player has been put into the current map
	unsigned g_seenTeleports = 0;
	double g_accumulator = 0.0;
	// Where the last command started, for interpolating the eye between commands
	float g_previousOrigin[3] = {};
	float g_previousViewHeight = PLAYER_VIEW_HEIGHT;
	// Entities the last command ran into or stood on (owners from WorldCollision), touched
	// after the move as GoldSrc's touch list is, so a touch cannot change the world mid-move
	std::vector<uint32_t> g_touchedSolids;
	// Owner of what the player stands on after the last command (0 in the air or on nothing
	// that has one), so a mover knows it carries the player
	uint32_t g_groundOwner = 0;
	// The death view: the eye sinks to just above the floor and the view tips over, so a dead player is
	// seen lying where it fell. Counted from the first frame the player entity is dead.
	constexpr float kDeathFallSeconds = 0.8f;
	constexpr float kDeathEyeAboveFloor = 10.0f;
	constexpr float kDeathRollDegrees = 38.0f;
	float g_deadSeconds = 0.0f;
	bool g_deathRollApplied = false;

	// What Player_SaveForLevelChange kept for Player_RestoreAfterLevelChange
	PlayerState g_savedPlayer;
	float g_savedAngles[3] = {};
	bool g_savedWalking = false;

	float Value(const Cvar* cvar, float fallback)
	{
		return cvar ? cvar->floatValue : fallback;
	}

	PlayerMoveVars CurrentVars()
	{
		PlayerMoveVars vars;
		vars.gravity = Value(g_cvars.gravity, vars.gravity);
		vars.stopSpeed = Value(g_cvars.stopSpeed, vars.stopSpeed);
		vars.maxSpeed = Value(g_cvars.maxSpeed, vars.maxSpeed);
		vars.accelerate = Value(g_cvars.accelerate, vars.accelerate);
		vars.airAccelerate = Value(g_cvars.airAccelerate, vars.airAccelerate);
		vars.friction = Value(g_cvars.friction, vars.friction);
		vars.edgeFriction = Value(g_cvars.edgeFriction, vars.edgeFriction);
		vars.stepSize = Value(g_cvars.stepSize, vars.stepSize);
		vars.maxVelocity = Value(g_cvars.maxVelocity, vars.maxVelocity);
		return vars;
	}

	// The command the buttons ask for, as GoldSrc's CL_BaseMove builds it
	PlayerCommand BuildCommand()
	{
		const CameraButtons buttons = Camera_GetButtons();
		PlayerCommand cmd;
		const CameraState& camera = Camera_Get();
		for (int i = 0; i < 3; ++i)
			cmd.viewAngles[i] = camera.angles[i];
		cmd.forwardMove = (buttons.forward ? Value(g_cvars.forwardSpeed, 400.0f) : 0.0f) - (buttons.back ? Value(g_cvars.backSpeed, 400.0f) : 0.0f);
		cmd.sideMove = (buttons.moveRight ? Value(g_cvars.sideSpeed, 400.0f) : 0.0f) - (buttons.moveLeft ? Value(g_cvars.sideSpeed, 400.0f) : 0.0f);
		cmd.upMove = (buttons.moveUp ? Value(g_cvars.upSpeed, 320.0f) : 0.0f) - (buttons.moveDown ? Value(g_cvars.upSpeed, 320.0f) : 0.0f);
		if (buttons.speed)
		{
			const float scale = Value(g_cvars.moveSpeedKey, 0.3f);
			cmd.forwardMove *= scale;
			cmd.sideMove *= scale;
			cmd.upMove *= scale;
		}
		if (buttons.jump)
			cmd.buttons |= PLAYER_IN_JUMP;
		if (buttons.duck)
			cmd.buttons |= PLAYER_IN_DUCK;
		// A dead player lies where it fell: gravity and friction still apply, the keys do not
		const Entity* playerEntity = Entity_ByIndex(ENTITY_PLAYER);
		if (playerEntity && playerEntity->deadFlag)
		{
			cmd.forwardMove = cmd.sideMove = cmd.upMove = 0.0f;
			cmd.buttons = 0;
		}
		cmd.frameTime = static_cast<float>(kCommandSeconds);
		return cmd;
	}

	// The player entity follows the player, and touches the triggers its box is in
	void SyncEntity()
	{
		const CameraState& camera = Camera_Get();
		EntityWorld_MovePlayer(g_player.origin, camera.angles, g_player.velocity,
			kCollisionHullMins[g_player.hull], kCollisionHullMaxs[g_player.hull], false);
	}

	// Puts the player under the camera's eye, standing if it fits there, else crouching (setpos
	// into a low space), else at the nearest free spot
	void PlaceAtCamera()
	{
		const CameraState& camera = Camera_Get();
		g_player = PlayerState();
		for (int i = 0; i < 3; ++i)
			g_player.origin[i] = camera.origin[i];
		g_player.origin[2] -= PLAYER_VIEW_HEIGHT;
		if (!PlayerMove_TestPosition(g_player, g_world, g_player.origin))
		{
			PlayerState crouched = g_player;
			crouched.hull = COLLISION_HULL_CROUCHING;
			crouched.ducked = true;
			crouched.viewHeight = PLAYER_DUCK_VIEW_HEIGHT;
			crouched.origin[2] = camera.origin[2] - PLAYER_DUCK_VIEW_HEIGHT;
			if (PlayerMove_TestPosition(crouched, g_world, crouched.origin))
				g_player = crouched;
			else if (!PlayerMove_Unstick(g_player, g_world))
				Log_Printf(LogLevel::Warning, "The player is stuck in solid at %.1f %.1f %.1f (noclip gets it out)",
					g_player.origin[0], g_player.origin[1], g_player.origin[2]);
		}
		for (int i = 0; i < 3; ++i)
			g_previousOrigin[i] = g_player.origin[i];
		g_previousViewHeight = g_player.viewHeight;
		g_accumulator = 0.0;
		g_placed = true;
		g_seenTeleports = Camera_GetTeleportCount();
		g_groundOwner = 0;
		SyncEntity();
	}

	void RunCommand()
	{
		for (int i = 0; i < 3; ++i)
			g_previousOrigin[i] = g_player.origin[i];
		g_previousViewHeight = g_player.viewHeight;

		g_touchedSolids.clear();
		PlayerMove_Run(g_player, BuildCommand(), CurrentVars(), g_world);
		g_groundOwner = World_SolidOwner(g_player.groundSolid);

		SyncEntity();
		for (const uint32_t solid : g_touchedSolids)
			EntityWorld_PlayerImpact(solid);
	}
}

void Player_RegisterCommands(Console& console)
{
	// Server-side in GoldSrc, so not saved: a map or server config sets them
	g_cvars.gravity = Cvar_Register("sv_gravity", "800", CVAR_NONE, "Gravity, units per second squared");
	g_cvars.stopSpeed = Cvar_Register("sv_stopspeed", "100", CVAR_NONE, "Below this speed, ground friction stops the player as if moving this fast");
	g_cvars.maxSpeed = Cvar_Register("sv_maxspeed", "320", CVAR_NONE, "Fastest the player can walk or run, units per second");
	g_cvars.accelerate = Cvar_Register("sv_accelerate", "10", CVAR_NONE, "Acceleration on the ground");
	g_cvars.airAccelerate = Cvar_Register("sv_airaccelerate", "10", CVAR_NONE, "Acceleration in the air (each command adds at most 30 units/s along the wish direction)");
	g_cvars.friction = Cvar_Register("sv_friction", "4", CVAR_NONE, "Ground friction");
	g_cvars.edgeFriction = Cvar_Register("edgefriction", "2", CVAR_NONE, "Friction multiplier near a drop");
	g_cvars.stepSize = Cvar_Register("sv_stepsize", "18", CVAR_NONE, "Highest step walked up without jumping");
	g_cvars.maxVelocity = Cvar_Register("sv_maxvelocity", "2000", CVAR_NONE, "Speed limit on each axis");
	g_cvars.forwardSpeed = Cvar_Register("cl_forwardspeed", "400", CVAR_ARCHIVE, "Speed +forward asks for (sv_maxspeed caps it)");
	g_cvars.backSpeed = Cvar_Register("cl_backspeed", "400", CVAR_ARCHIVE, "Speed +back asks for");
	g_cvars.sideSpeed = Cvar_Register("cl_sidespeed", "400", CVAR_ARCHIVE, "Speed +moveleft and +moveright ask for");
	g_cvars.upSpeed = Cvar_Register("cl_upspeed", "320", CVAR_ARCHIVE, "Speed +moveup and +movedown ask for");
	g_cvars.moveSpeedKey = Cvar_Register("cl_movespeedkey", "0.3", CVAR_ARCHIVE, "Speed scale while +speed is held (walking)");

	g_world.trace = [](int hull, const float start[3], const float end[3], CollisionTrace& out)
		{
			World_Trace(hull, start, end, out);
		};
	g_world.touched = [](const CollisionTrace& trace)
		{
			// Owners are only valid right after the trace that hit them
			const uint32_t owner = World_SolidOwner(trace.hitSolid);
			if (owner != 0 && std::find(g_touchedSolids.begin(), g_touchedSolids.end(), owner) == g_touchedSolids.end())
				g_touchedSolids.push_back(owner);
		};

	console.RegisterCommand("noclip", [](const std::vector<std::string>&)
		{
			g_noclip = !g_noclip;
			Log_Write(LogLevel::Info, g_noclip ? "noclip ON" : "noclip OFF");
			if (!g_noclip && Map_GetCurrent())
			{
				// Walk on from where the camera flew to
				PlaceAtCamera();
			}
		}, "Toggle flying through walls (the free camera) and walking");
}

void Player_Update(float deltaTime)
{
	if (!Map_GetCurrent())
	{
		g_placed = false;
		return;
	}
	if (g_noclip)
	{
		// The flying camera is the player: its entity follows the eye and still touches triggers
		const CameraState& camera = Camera_Get();
		const float origin[3] = { camera.origin[0], camera.origin[1], camera.origin[2] - PLAYER_VIEW_HEIGHT };
		const float stopped[3] = {};
		EntityWorld_MovePlayer(origin, camera.angles, stopped,
			kCollisionHullMins[COLLISION_HULL_STANDING], kCollisionHullMaxs[COLLISION_HULL_STANDING], true);
		return;
	}
	if (!g_placed || Camera_GetTeleportCount() != g_seenTeleports)
	{
		PlaceAtCamera();
	}

	// How long the player has been dead, for the view in Player_UpdateEye
	const Entity* playerEntity = Entity_ByIndex(ENTITY_PLAYER);
	if (playerEntity && playerEntity->deadFlag)
		g_deadSeconds += deltaTime;
	else
		g_deadSeconds = 0.0f;

	g_accumulator += deltaTime;
	int commands = 0;
	while (g_accumulator >= kCommandSeconds && commands < kMaxCommandsPerFrame)
	{
		// A trigger_changelevel was touched: the player leaves from where it touched it rather
		// than walking on for the rest of a slow frame (up to kMaxCommandsPerFrame commands)
		if (ChangeLevel_IsPending())
			break;
		RunCommand();
		g_accumulator -= kCommandSeconds;
		++commands;
	}
	if (g_accumulator >= kCommandSeconds)
	{
		g_accumulator = std::fmod(g_accumulator, kCommandSeconds);
	}
	Player_UpdateEye();
}

void Player_UpdateEye()
{
	if (!Map_GetCurrent() || g_noclip || !g_placed)
	{
		return;
	}
	if (Camera_GetTeleportCount() != g_seenTeleports)
	{
		// The camera was put somewhere since the player was placed (a new map's
		// info_player_start, setpos): the player is still where it was, possibly on the map
		// before, and the next Player_Update places it under the camera instead
		return;
	}
	// The eye between the last two commands, so movement looks smooth above 100 frames per second
	const float alpha = static_cast<float>(g_accumulator / kCommandSeconds);
	float eye[3];
	for (int i = 0; i < 3; ++i)
		eye[i] = g_previousOrigin[i] + (g_player.origin[i] - g_previousOrigin[i]) * alpha;
	eye[2] += g_previousViewHeight + (g_player.viewHeight - g_previousViewHeight) * alpha;
	if (g_deadSeconds > 0.0f)
	{
		// Eases out so the fall slows as the eye reaches the floor
		const float t = std::min(1.0f, g_deadSeconds / kDeathFallSeconds);
		const float eased = 1.0f - (1.0f - t) * (1.0f - t);
		const float floorEye = g_player.origin[2] + kCollisionHullMins[g_player.hull][2] + kDeathEyeAboveFloor;
		if (floorEye < eye[2])
			eye[2] += (floorEye - eye[2]) * eased;
		Camera_SetRoll(kDeathRollDegrees * eased);
		g_deathRollApplied = true;
	}
	else if (g_deathRollApplied)
	{
		// Alive again (a restart, sethealth): level the view, but only what the death view tilted
		Camera_SetRoll(0.0f);
		g_deathRollApplied = false;
	}
	Camera_SetOrigin(eye);
}

bool Player_IsWalking()
{
	return Map_GetCurrent() != nullptr && !g_noclip;
}

bool Player_IsOnGround()
{
	return g_placed && !g_noclip && g_player.groundSolid != -1;
}

void Player_AddVelocity(const float impulse[3])
{
	if (!g_placed || g_noclip)
		return;
	for (int i = 0; i < 3; ++i)
		g_player.velocity[i] += impulse[i];
}

void Player_SaveForLevelChange(float outOrigin[3])
{
	const CameraState& camera = Camera_Get();
	for (int i = 0; i < 3; ++i)
		g_savedAngles[i] = camera.angles[i];
	g_savedWalking = Player_IsWalking() && g_placed;
	if (g_savedWalking)
	{
		g_savedPlayer = g_player;
		for (int i = 0; i < 3; ++i)
			outOrigin[i] = g_player.origin[i];
		return;
	}
	g_savedPlayer = PlayerState();
	for (int i = 0; i < 3; ++i)
		outOrigin[i] = camera.origin[i];
	outOrigin[2] -= PLAYER_VIEW_HEIGHT;
}

void Player_RestoreAfterLevelChange(const float origin[3])
{
	if (!Map_GetCurrent())
		return;
	if (!g_savedWalking)
	{
		// Flying (or not placed yet): only the eye and the view carry over
		const float eye[3] = { origin[0], origin[1], origin[2] + PLAYER_VIEW_HEIGHT };
		Camera_Set(eye, g_savedAngles);
		return;
	}
	g_player = g_savedPlayer;
	for (int i = 0; i < 3; ++i)
		g_player.origin[i] = origin[i];
	// Solids are numbered per map: what the player stood on is gone, the next move finds the ground
	g_player.groundSolid = -1;
	if (!PlayerMove_TestPosition(g_player, g_world, g_player.origin) && !PlayerMove_Unstick(g_player, g_world))
		Log_Printf(LogLevel::Warning, "The player arrived inside solid at %.1f %.1f %.1f (the two maps' landmarks do not line up; noclip gets it out)",
			g_player.origin[0], g_player.origin[1], g_player.origin[2]);
	for (int i = 0; i < 3; ++i)
		g_previousOrigin[i] = g_player.origin[i];
	g_previousViewHeight = g_player.viewHeight;
	g_accumulator = 0.0;
	g_placed = true;
	g_groundOwner = 0;
	g_touchedSolids.clear();
	const float eye[3] = { g_player.origin[0], g_player.origin[1], g_player.origin[2] + g_player.viewHeight };
	Camera_Set(eye, g_savedAngles);
	// Camera_Set counts as a teleport, which would place the player afresh under the eye and
	// lose its velocity and crouch
	g_seenTeleports = Camera_GetTeleportCount();
	SyncEntity();
}

bool Player_PushedBy(const CollisionSolid& solid, const float move[3], const float amove[3])
{
	const MapData* map = Map_GetCurrent();
	if (!map || g_noclip || !g_placed)
		return true;
	// Whether the mover, where it is now, overlaps the player's box
	CollisionTrace inside;
	Collision_TraceSolid(map->bsp, solid, g_player.hull, g_player.origin, g_player.origin, inside);
	const bool overlaps = inside.startSolid || inside.allSolid;
	const bool riding = solid.owner != 0 && g_groundOwner == solid.owner;
	if (!overlaps && !riding)
		return true;

	// GoldSrc's SV_PushRotate: the player's offset from where the mover's origin was is turned
	// by the mover's turn (the basis of -amove, as GoldSrc builds it), the move added on top
	float push[3] = { move[0], move[1], move[2] };
	const bool turned = amove[0] != 0.0f || amove[1] != 0.0f || amove[2] != 0.0f;
	if (turned)
	{
		const float back[3] = { -amove[0], -amove[1], -amove[2] };
		float forward[3], right[3], up[3];
		Collision_AngleVectors(back, forward, right, up);
		float offset[3];
		for (int i = 0; i < 3; ++i)
			offset[i] = g_player.origin[i] - (solid.origin[i] - move[i]);
		const float turnedOffset[3] = {
			offset[0] * forward[0] + offset[1] * forward[1] + offset[2] * forward[2],
			-(offset[0] * right[0] + offset[1] * right[1] + offset[2] * right[2]),
			offset[0] * up[0] + offset[1] * up[1] + offset[2] * up[2],
		};
		for (int i = 0; i < 3; ++i)
			push[i] += turnedOffset[i] - offset[i];
	}
	float pushed[3];
	for (int i = 0; i < 3; ++i)
		pushed[i] = g_player.origin[i] + push[i];
	if (PlayerMove_TestPosition(g_player, g_world, pushed))
	{
		for (int i = 0; i < 3; ++i)
		{
			g_player.origin[i] = pushed[i];
			// The eye is interpolated from here, so the push does not show as a jump back
			g_previousOrigin[i] += push[i];
		}
		if (amove[1] != 0.0f)
		{
			// GoldSrc turns a pushed client's view by the mover's yaw (fixangle 2)
			Camera_AddYaw(amove[1]);
		}
		SyncEntity();
		return true;
	}
	// A rider the mover does not run into (it hit its head going up) just stays behind
	return !overlaps;
}
