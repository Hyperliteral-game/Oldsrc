#include "WorldCollision.h"
#include "Map.h"

#include <api.h>

#include <cstring>

namespace
{
	WorldSolidsProvider g_solidsProvider;
	WorldTouchTriggersFunc g_touchTriggers;
	// Reused between traces so a trace does not allocate
	std::vector<CollisionSolid> g_solids;
	std::vector<CollisionSolid> g_provided;

	bool IsSolidClass(const std::string& classname)
	{
		// The game DLL makes these SOLID_NOT, or a contents volume the player moves through
		return classname != "func_illusionary" && classname != "func_water" && classname != "func_ladder";
	}

	void DefaultSolids(const MapData& map, std::vector<CollisionSolid>& out)
	{
		for (const MapBrushEntity& entity : map.brushEntities)
		{
			if (!IsSolidClass(entity.classname))
				continue;
			CollisionSolid solid;
			solid.model = entity.model;
			std::memcpy(solid.origin, entity.origin, sizeof(solid.origin));
			std::memcpy(solid.angles, entity.angles, sizeof(solid.angles));
			out.push_back(solid);
		}
	}

	// The world first, then the brush entities. Null without a map.
	const MapData* GatherSolids()
	{
		const MapData* map = Map_GetCurrent();
		if (!map)
			return nullptr;
		g_solids.resize(1);
		g_solids[0] = CollisionSolid();
		g_provided.clear();
		if (g_solidsProvider)
			g_solidsProvider(g_provided);
		else
			DefaultSolids(*map, g_provided);
		for (const CollisionSolid& solid : g_provided)
		{
			// A model the map does not have would trace as empty; leave it out
			if (solid.model > 0 && solid.model < map->bsp.models.size())
				g_solids.push_back(solid);
		}
		return map;
	}

	void FillTraceInfo(const CollisionTrace& trace, TraceInfo* out)
	{
		out->allSolid = trace.allSolid ? 1u : 0u;
		out->startSolid = trace.startSolid ? 1u : 0u;
		out->inOpen = trace.inOpen ? 1u : 0u;
		out->inWater = trace.inWater ? 1u : 0u;
		out->fraction = trace.fraction;
		out->endPos = { trace.endPos[0], trace.endPos[1], trace.endPos[2] };
		out->planeNormal = { trace.planeNormal[0], trace.planeNormal[1], trace.planeNormal[2] };
		out->planeDist = trace.planeDist;
		out->hitSolid = trace.hitSolid;
		out->hitModel = trace.hitSolid >= 0 && static_cast<size_t>(trace.hitSolid) < g_solids.size()
			? static_cast<i32>(g_solids[static_cast<size_t>(trace.hitSolid)].model) : -1;
	}

	bool TraceForGame(int hull, Vec3f start, Vec3f end, const float offset[3], TraceInfo* out)
	{
		const float s[3] = { start.x + offset[0], start.y + offset[1], start.z + offset[2] };
		const float e[3] = { end.x + offset[0], end.y + offset[1], end.z + offset[2] };
		CollisionTrace trace;
		const bool hasMap = World_Trace(hull, s, e, trace);
		for (int i = 0; i < 3; ++i)
			trace.endPos[i] -= offset[i];
		if (out)
			FillTraceInfo(trace, out);
		return hasMap;
	}
}

void World_SetSolidsProvider(WorldSolidsProvider provider)
{
	g_solidsProvider = std::move(provider);
}

void World_SetTouchTriggers(WorldTouchTriggersFunc touchTriggers)
{
	g_touchTriggers = std::move(touchTriggers);
}

void World_TouchTriggers(const float absMins[3], const float absMaxs[3])
{
	if (g_touchTriggers)
		g_touchTriggers(absMins, absMaxs);
}

bool World_Trace(int hull, const float start[3], const float end[3], CollisionTrace& out)
{
	const MapData* map = GatherSolids();
	if (!map || hull < 0 || hull >= BSP_MAX_HULLS)
	{
		out = CollisionTrace();
		out.inOpen = true;
		for (int i = 0; i < 3; ++i)
			out.endPos[i] = end[i];
		return false;
	}
	Collision_Trace(map->bsp, g_solids.data(), g_solids.size(), hull, start, end, out);
	return true;
}

int32_t World_PointContents(int hull, const float point[3])
{
	const MapData* map = GatherSolids();
	if (!map || hull < 0 || hull >= BSP_MAX_HULLS)
		return BSP_CONTENTS_EMPTY;
	return Collision_PointContents(map->bsp, g_solids.data(), g_solids.size(), hull, point);
}

i32 World_PointContentsForGame(Vec3f point)
{
	const float p[3] = { point.x, point.y, point.z };
	return World_PointContents(COLLISION_HULL_POINT, p);
}

bool World_TraceLineForGame(Vec3f start, Vec3f end, TraceInfo* out)
{
	const float offset[3] = {};
	return TraceForGame(COLLISION_HULL_POINT, start, end, offset, out);
}

bool World_TraceHullForGame(Vec3f start, Vec3f end, i32 hull, TraceInfo* out)
{
	const float offset[3] = {};
	if (hull < 0 || hull >= BSP_MAX_HULLS)
		hull = COLLISION_HULL_POINT;
	return TraceForGame(hull, start, end, offset, out);
}

bool World_TraceBoxForGame(Vec3f start, Vec3f end, Vec3f mins, Vec3f maxs, TraceInfo* out)
{
	const float boxMins[3] = { mins.x, mins.y, mins.z };
	const float boxMaxs[3] = { maxs.x, maxs.y, maxs.z };
	float offset[3];
	const int hull = Collision_HullForBox(boxMins, boxMaxs, offset);
	return TraceForGame(hull, start, end, offset, out);
}
