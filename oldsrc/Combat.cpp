#include "Combat.h"
#include "Camera.h"
#include "Console.h"
#include "Damage.h"
#include "Effects.h"
#include "Entity.h"
#include "Log.h"
#include "Map.h"
#include "Player.h"
#include "StudioModel.h"
#include "SurfaceMaterial.h"
#include "WorldCollision.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	// How far from a face's plane a hit may be and still count as on that face. Traces stop
	// COLLISION_DIST_EPSILON in front of the surface, and brush entities may be turned.
	constexpr float kFacePlaneTolerance = 2.0f;
	// Slack at a face's edges, so a hit that lands on the seam between two faces finds one of them
	constexpr float kFaceEdgeTolerance = 1.0f;

	bool IsFiniteVec(Vec3f v)
	{
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
	}

	// The texture of the face of brush model "model" that the point is on, found by plane and
	// polygon: the collision hulls do not say which face a trace ended on.
	const char* TextureAtPoint(const BspFile& bsp, int model, const float point[3], const float normal[3])
	{
		if (model < 0 || static_cast<size_t>(model) >= bsp.models.size())
			return nullptr;
		const BspModel& brush = bsp.models[static_cast<size_t>(model)];
		const char* best = nullptr;
		float bestDistance = kFacePlaneTolerance;
		std::vector<BspVec3> corners;
		for (int f = brush.firstFace; f < brush.firstFace + brush.numFaces; ++f)
		{
			if (f < 0 || static_cast<size_t>(f) >= bsp.faces.size())
				continue;
			const BspFace& face = bsp.faces[static_cast<size_t>(f)];
			if (face.planeNum >= bsp.planes.size() || face.texInfo < 0 || static_cast<size_t>(face.texInfo) >= bsp.texInfos.size())
				continue;
			const BspPlane& plane = bsp.planes[face.planeNum];
			const float sign = face.side ? -1.0f : 1.0f;
			const float facing = sign * (plane.normal.x * normal[0] + plane.normal.y * normal[1] + plane.normal.z * normal[2]);
			if (facing < 0.7f)
				continue;
			const float distance = std::fabs(plane.normal.x * point[0] + plane.normal.y * point[1] + plane.normal.z * point[2] - plane.dist);
			if (distance >= bestDistance)
				continue;
			if (!GetBspFaceVertices(bsp, static_cast<size_t>(f), corners) || corners.size() < 3)
				continue;
			// Inside when the point is on the same side of every edge (either winding)
			bool allPositive = true, allNegative = true;
			for (size_t i = 0; i < corners.size(); ++i)
			{
				const BspVec3& a = corners[i];
				const BspVec3& b = corners[(i + 1) % corners.size()];
				const float edge[3] = { b.x - a.x, b.y - a.y, b.z - a.z };
				const float toPoint[3] = { point[0] - a.x, point[1] - a.y, point[2] - a.z };
				const float cross[3] = { edge[1] * toPoint[2] - edge[2] * toPoint[1], edge[2] * toPoint[0] - edge[0] * toPoint[2],
					edge[0] * toPoint[1] - edge[1] * toPoint[0] };
				const float side = cross[0] * plane.normal.x + cross[1] * plane.normal.y + cross[2] * plane.normal.z;
				const float edgeLength = std::sqrt(edge[0] * edge[0] + edge[1] * edge[1] + edge[2] * edge[2]);
				const float slack = kFaceEdgeTolerance * edgeLength;
				allPositive = allPositive && side >= -slack;
				allNegative = allNegative && side <= slack;
			}
			if (!allPositive && !allNegative)
				continue;
			const int mip = bsp.texInfos[static_cast<size_t>(face.texInfo)].mipTex;
			if (mip < 0 || static_cast<size_t>(mip) >= bsp.textures.size())
				continue;
			bestDistance = distance;
			best = bsp.textures[static_cast<size_t>(mip)].name.c_str();
		}
		return best;
	}

	SurfaceMaterial MaterialOfWorldHit(const TraceInfo& trace)
	{
		const MapData* map = Map_GetCurrent();
		if (!map)
			return SURFACE_CONCRETE;
		float point[3] = { trace.endPos.x, trace.endPos.y, trace.endPos.z };
		const float normal[3] = { trace.planeNormal.x, trace.planeNormal.y, trace.planeNormal.z };
		// A brush entity's faces are in its own space: back to it from where it stands
		if (trace.hitModel > 0)
		{
			if (const Entity* owner = Entity_FromHandle(trace.hitEntity))
			{
				for (int i = 0; i < 3; ++i)
					point[i] -= owner->origin[i];
			}
		}
		// The trace stops a hair in front of the surface; look just behind the end point
		for (int i = 0; i < 3; ++i)
			point[i] -= normal[i] * COLLISION_DIST_EPSILON;
		const char* name = TextureAtPoint(map->bsp, trace.hitModel < 0 ? 0 : trace.hitModel, point, normal);
		return SurfaceMaterial_FromTextureName(name);
	}

	// Entities a bullet can hit besides brush models: anything solid that is not a trigger, plus
	// anything that can take damage and the player
	bool IsShootable(const Entity& entity)
	{
		if (entity.IsRemoved() || entity.index == ENTITY_WORLD)
			return false;
		if ((entity.effects & EF_NODRAW) != 0 && entity.index != ENTITY_PLAYER)
			return false; // hidden entities are not there to be hit (the player's own model is never drawn)
		if (entity.modelKind == EntityModelKind::Brush)
			return false; // the world trace already covers brush entities
		if (entity.takeDamage)
			return true;
		return entity.solid == SOLID_BBOX || entity.solid == SOLID_SLIDEBOX;
	}

	void PlayerKnockback(Entity& target, const float impulse[3])
	{
		if (target.index == ENTITY_PLAYER)
			Player_AddVelocity(impulse);
		else
		{
			for (int i = 0; i < 3; ++i)
				target.velocity[i] += impulse[i];
		}
	}

	Entity* ParseEntityArgument(const std::string& text)
	{
		char* end = nullptr;
		const unsigned long index = std::strtoul(text.c_str(), &end, 10);
		return (end != text.c_str() && *end == '\0') ? Entity_ByIndex(static_cast<u32>(index)) : nullptr;
	}
}

void Combat_Init()
{
	Damage_SetKnockbackHook(PlayerKnockback);
}

bool Combat_TraceBullet(Vec3f start, Vec3f end, EntityHandle ignore, BulletTraceInfo* out)
{
	if (!out)
		return false;
	*out = BulletTraceInfo();
	out->hitbox = -1;
	out->hitGroup = HITGROUP_GENERIC;
	out->material = SURFACE_CONCRETE;
	out->trace.fraction = 1.0f;
	out->trace.endPos = end;
	out->trace.hitModel = -1;
	if (!IsFiniteVec(start) || !IsFiniteVec(end))
		return false;

	TraceInfo world = {};
	if (!World_TraceLineForGame(start, end, &world))
		return false; // no map
	out->trace = world;
	const bool hitWorld = world.fraction < 1.0f;
	if (hitWorld)
		out->material = MaterialOfWorldHit(world);

	const float s[3] = { start.x, start.y, start.z };
	const float e[3] = { end.x, end.y, end.z };
	float bestFraction = world.fraction;
	bool hitEntity = false;
	for (u32 i = 1; i < Entity_Count(); ++i)
	{
		Entity* entity = Entity_ByIndex(i);
		if (!entity || entity->Handle() == ignore || !IsShootable(*entity))
			continue;
		// The entity's box first: most rays miss it, and it is all the player and models without hit boxes have
		const float mins[3] = { entity->absmin[0] - 1.0f, entity->absmin[1] - 1.0f, entity->absmin[2] - 1.0f };
		const float maxs[3] = { entity->absmax[0] + 1.0f, entity->absmax[1] + 1.0f, entity->absmax[2] + 1.0f };
		HitboxHit boxHit;
		if (!Hitbox_TraceBox(mins, maxs, s, e, boxHit) || boxHit.fraction >= bestFraction)
			continue;
		HitboxHit hit = boxHit;
		if (entity->modelKind == EntityModelKind::Studio && entity->renderHandle != 0)
		{
			HitboxHit modelHit;
			const StudioTraceResult result = Studio_TraceHitboxes(entity->renderHandle, s, e, modelHit);
			if (result == StudioTraceResult::Miss)
				continue;
			if (result == StudioTraceResult::Hit)
				hit = modelHit;
		}
		if (hit.fraction >= bestFraction)
			continue;
		bestFraction = hit.fraction;
		hitEntity = true;
		out->trace.fraction = hit.fraction;
		out->trace.endPos = { hit.point[0], hit.point[1], hit.point[2] };
		out->trace.planeNormal = { hit.normal[0], hit.normal[1], hit.normal[2] };
		out->trace.planeDist = 0.0f;
		out->trace.hitEntity = entity->Handle();
		out->trace.hitModel = -1;
		out->trace.allSolid = 0;
		out->trace.startSolid = hit.fraction <= 0.0f ? 1u : 0u;
		out->hitbox = hit.hitbox;
		out->hitGroup = hit.group >= 0 && hit.group < HITGROUP_COUNT ? hit.group : HITGROUP_GENERIC;
		out->material = SURFACE_FLESH;
	}
	return hitWorld || hitEntity;
}

f32 Combat_DamageEntity(EntityHandle target, const DamageInfo* info)
{
	Entity* entity = Entity_FromHandle(target);
	return (entity && info) ? Damage_Apply(*entity, *info) : 0.0f;
}

void Combat_SetEntityDamageHandlers(EntityHandle handle, EntityDamagedFunc_a damaged, EntityKilledFunc_a killed)
{
	if (Entity* entity = Entity_FromHandle(handle); entity && !entity->IsRemoved())
	{
		entity->gameDamaged = damaged;
		entity->gameKilled = killed;
		entity->takeDamage = 1;
	}
}

bool Combat_GetView(ViewInfo* out)
{
	if (!out)
		return false;
	const CameraState& camera = Camera_Get();
	float forward[3], right[3], up[3];
	Camera_AngleVectors(camera.angles, forward, right, up);
	out->eye = { camera.origin[0], camera.origin[1], camera.origin[2] };
	out->angles = { camera.angles[0], camera.angles[1], camera.angles[2] };
	out->forward = { forward[0], forward[1], forward[2] };
	out->right = { right[0], right[1], right[2] };
	out->up = { up[0], up[1], up[2] };
	const Entity* player = Entity_ByIndex(ENTITY_PLAYER);
	out->velocity = player ? Vec3f{ player->velocity[0], player->velocity[1], player->velocity[2] } : Vec3f{ 0.0f, 0.0f, 0.0f };
	out->onGround = Player_IsOnGround() ? 1u : 0u;
	return Map_GetCurrent() != nullptr;
}

void Combat_AddDecal(i32 kind, Vec3f position, Vec3f normal, f32 size)
{
	const float p[3] = { position.x, position.y, position.z };
	const float n[3] = { normal.x, normal.y, normal.z };
	Effects_AddDecal(kind, p, n, size);
}

void Combat_AddMuzzleFlash(ModelInstanceHandle instance, i32 attachment, f32 size, f32 seconds)
{
	Effects_AddFlash(instance, attachment, size, seconds);
}

void Combat_DrawDebugLine(Vec3f from, Vec3f to, Color4f color)
{
	const float a[3] = { from.x, from.y, from.z };
	const float b[3] = { to.x, to.y, to.z };
	const float c[4] = { color.r, color.g, color.b, color.a };
	Effects_AddDebugLine(a, b, c);
}

void Combat_RegisterCommands(Console& console)
{
	console.RegisterCommand("hurtme", [](const std::vector<std::string>& args)
		{
			Entity* player = Entity_ByIndex(ENTITY_PLAYER);
			if (!player || !Map_GetCurrent())
			{
				Log_Write(LogLevel::Warning, "hurtme: no map is loaded");
				return;
			}
			DamageInfo info = {};
			info.amount = args.size() > 1 ? static_cast<float>(std::atof(args[1].c_str())) : 10.0f;
			info.kind = DAMAGEKIND_GENERIC;
			const float applied = Damage_Apply(*player, info);
			Log_Printf(LogLevel::Info, "The player took %g damage, health %g", applied, player->health);
		}, "Hurt the player: hurtme [amount] (default 10)");

	console.RegisterCommand("sethealth", [](const std::vector<std::string>& args)
		{
			Entity* player = Entity_ByIndex(ENTITY_PLAYER);
			if (!player || !Map_GetCurrent() || args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: sethealth <amount> (needs a map)");
				return;
			}
			player->health = static_cast<float>(std::atof(args[1].c_str()));
			player->deadFlag = player->health > 0.0f ? 0 : 1;
		}, "Set the player's health: sethealth <amount>");

	console.RegisterCommand("ent_damage", [](const std::vector<std::string>& args)
		{
			if (args.size() < 3)
			{
				Log_Write(LogLevel::Info, "Usage: ent_damage <entity index> <amount> [hit group]");
				return;
			}
			Entity* target = ParseEntityArgument(args[1]);
			if (!target)
			{
				Log_Printf(LogLevel::Warning, "ent_damage: no entity %s", args[1].c_str());
				return;
			}
			DamageInfo info = {};
			info.amount = static_cast<float>(std::atof(args[2].c_str()));
			info.hitGroup = args.size() > 3 ? std::atoi(args[3].c_str()) : HITGROUP_GENERIC;
			info.kind = DAMAGEKIND_GENERIC;
			const float applied = Damage_Apply(*target, info);
			Log_Printf(LogLevel::Info, "%s took %g damage, health %g%s", target->classname.c_str(), applied, target->health,
				target->deadFlag ? " (dead)" : "");
		}, "Hurt an entity: ent_damage <index> <amount> [hit group]");
}
