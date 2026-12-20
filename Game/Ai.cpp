#include "Ai.h"
#include "Monster.h"
#include "MonsterClasses.h"
#include "ConfigFiles.h"
#include "Gameplay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern EngineAPI* api;

// What all monsters share: the noise bus, the relationship table, the walking graph, the player's
// footsteps and the debug drawing.
namespace
{
	constexpr u32 kPlayerIndex = 1;
	constexpr u32 kWorldIndex = 0;

	RelationTable g_relations;
	SoundBus g_bus;
	NavGrid g_grid;
	NavQuery g_query;
	AiWorld g_world;
	bool g_navDirty = true;
	bool g_navFailed = false;
	EntityHandle g_player = INVALID_HANDLE;
	// The world entity of the map the graph and the noise bus belong to; a new map makes a new one
	EntityHandle g_mapWorld = INVALID_HANDLE;
	bool g_playerDead = false;
	double g_now = 0.0;
	double g_nextFootstep = 0.0;
	bool g_ready = false;
	bool g_useWasDown = false;

	// ---- The engine's traces, as the AI code sees them ----

	void ConvertTrace(const TraceInfo& info, AiTrace& out)
	{
		out.allSolid = info.allSolid != 0;
		out.startSolid = info.startSolid != 0;
		out.fraction = info.fraction;
		out.endPos[0] = info.endPos.x;
		out.endPos[1] = info.endPos.y;
		out.endPos[2] = info.endPos.z;
		out.normal[0] = info.planeNormal.x;
		out.normal[1] = info.planeNormal.y;
		out.normal[2] = info.planeNormal.z;
	}

	void EngineTraceBox(void*, const float start[3], const float end[3], const float mins[3], const float maxs[3], AiTrace& out)
	{
		TraceInfo info = {};
		info.fraction = 1.0f;
		info.endPos = { end[0], end[1], end[2] };
		api->TraceBox_a({ start[0], start[1], start[2] }, { end[0], end[1], end[2] }, { mins[0], mins[1], mins[2] }, { maxs[0], maxs[1], maxs[2] }, &info);
		ConvertTrace(info, out);
	}

	void EngineTraceLine(void*, const float start[3], const float end[3], AiTrace& out)
	{
		TraceInfo info = {};
		info.fraction = 1.0f;
		info.endPos = { end[0], end[1], end[2] };
		api->TraceLine_a({ start[0], start[1], start[2] }, { end[0], end[1], end[2] }, &info);
		ConvertTrace(info, out);
	}

	AiContents EnginePointContents(void*, const float point[3])
	{
		switch (api->PointContents_a({ point[0], point[1], point[2] }))
		{
		case CONTENTS_EMPTY:
			return AiContents::Empty;
		case CONTENTS_WATER:
		case CONTENTS_SLIME:
		case CONTENTS_LAVA:
			return AiContents::Liquid;
		default:
			return AiContents::Solid;
		}
	}

	bool ParseVector(const char* text, float out[3])
	{
		return sscanf_s(text, "%f %f %f", &out[0], &out[1], &out[2]) == 3;
	}

	// The walking graph covers the world's bounding box, which worldspawn carries as its box
	bool WorldBounds(float mins[3], float maxs[3])
	{
		const EntityHandle world = api->GetEntityByIndex_a(kWorldIndex);
		char text[96] = {};
		if (world == INVALID_HANDLE || !api->GetEntityKeyValue_a(world, "mins", text, sizeof(text)) || !ParseVector(text, mins))
			return false;
		return api->GetEntityKeyValue_a(world, "maxs", text, sizeof(text)) && ParseVector(text, maxs);
	}

	void NavRebuildChanged(const char*, const char* value, void*)
	{
		if (value && std::atoi(value) != 0)
		{
			g_navDirty = true;
			api->SetCvar_a("ai_nav_rebuild", "0");
		}
	}

	void CvarNoop(const char*, const char*, void*) {}

	// What was learned about a map is only true for that map. A level change tells the game, but the
	// map console command loads a map without a word, so the world entity's handle (made again with
	// every map) is what tells them apart.
	void ForgetMapState()
	{
		// The noise bus is kept: it numbers noises for good, and a monster that spawned with the new
		// map already holds the number of the last one it did not hear
		g_grid.Clear();
		g_navDirty = true;
		g_navFailed = false;
		g_nextFootstep = 0.0;
	}

	void NoteMap()
	{
		const EntityHandle world = api->GetEntityByIndex_a(kWorldIndex);
		if (world == g_mapWorld)
			return;
		g_mapWorld = world;
		ForgetMapState();
	}

	// ---- Debug drawing of the walking graph near the player ----

	void DrawNavNearPlayer()
	{
		const NavGrid* grid = Ai_Nav();
		if (!grid || g_player == INVALID_HANDLE)
			return;
		Vec3f origin = {};
		if (!api->GetEntityOrigin_a(g_player, &origin))
			return;
		const float reach = 320.0f;
		const int cx = static_cast<int>(std::floor((origin.x - grid->origin[0]) / grid->cell));
		const int cy = static_cast<int>(std::floor((origin.y - grid->origin[1]) / grid->cell));
		const int span = static_cast<int>(reach / grid->cell);
		int budget = 120;
		for (int iy = std::max(0, cy - span); iy <= std::min(grid->columnsY - 1, cy + span) && budget > 0; ++iy)
		{
			for (int ix = std::max(0, cx - span); ix <= std::min(grid->columnsX - 1, cx + span) && budget > 0; ++ix)
			{
				const int column = grid->ColumnIndex(ix, iy);
				for (int n = grid->columnStart[column]; n < grid->columnStart[column + 1]; ++n)
				{
					const NavNode& node = grid->nodes[static_cast<size_t>(n)];
					if (std::fabs(node.position[2] - (origin.z - 36.0f)) > 80.0f)
						continue;
					for (int d = 0; d < 4; ++d)
					{
						if (node.edges[d] < 0 || budget <= 0)
							continue;
						const NavNode& other = grid->nodes[static_cast<size_t>(node.edges[d])];
						Ai_DebugLine({ node.position[0], node.position[1], node.position[2] + 2.0f }, { other.position[0], other.position[1], other.position[2] + 2.0f },
							0.0f, 0.35f, 0.0f);
						--budget;
					}
				}
			}
		}
	}
}

// ---- What monsters ask for ----

const AiWorld& Ai_World() { return g_world; }
SoundBus& Ai_Sounds() { return g_bus; }
const RelationTable& Ai_Relations() { return g_relations; }
NavQuery& Ai_NavQuery() { return g_query; }
EntityHandle Ai_PlayerHandle() { return g_player; }
bool Ai_PlayerDead() { return g_playerDead; }
double Ai_Now() { return g_now; }
bool Ai_ThinkEnabled() { return api->GetCvarInt_a("ai_think") != 0; }
bool Ai_DebugLog() { return api->GetCvarInt_a("ai_debug_log") != 0; }
bool Ai_NoTarget() { return Gameplay_NoTarget(); }

float Ai_NoiseRadius(SoundKind kind)
{
	const GameSettings& settings = Game_Settings();
	switch (kind)
	{
	case SoundKind::Footstep: return settings.footstepRadius;
	case SoundKind::Gunshot: return settings.gunshotRadius;
	case SoundKind::Combat: return settings.combatRadius;
	case SoundKind::Explosion: return settings.explosionRadius;
	}
	return settings.combatRadius;
}

void Ai_DebugLine(Vec3f from, Vec3f to, float r, float g, float b)
{
	api->DrawDebugLine_a(from, to, { r, g, b, 1.0f });
}

const NavGrid* Ai_Nav()
{
	NoteMap();
	if (g_navDirty)
	{
		g_navDirty = false;
		g_navFailed = true;
		float mins[3], maxs[3];
		if (WorldBounds(mins, maxs))
		{
			NavConfig config;
			const float cell = api->GetCvarFloat_a("ai_nav_cell");
			if (cell >= 4.0f)
				config.cellSize = cell;
			g_navFailed = !Nav_Build(g_grid, g_world, mins, maxs, config);
			if (!g_navFailed)
			{
				char text[200];
				std::snprintf(text, sizeof(text), "AI walking graph: %d nodes, %d links, cell %g, %d traces, %.1f ms", g_grid.stats.nodes, g_grid.stats.edges,
					g_grid.stats.cellSize, g_grid.stats.traces, g_grid.stats.milliseconds);
				api->Print_a(text, SYS_OK);
			}
		}
		if (g_navFailed)
			api->Print_a("AI walking graph: the map could not be scanned; monsters walk straight at their goals", SYS_WARNING);
	}
	return g_navFailed || !g_grid.built ? nullptr : &g_grid;
}

// ---- Life cycle ----

bool Ai_Init()
{
	g_world.traceBox = EngineTraceBox;
	g_world.traceLine = EngineTraceLine;
	g_world.pointContents = EnginePointContents;
	Relations_SetDefaults(g_relations);
	g_bus.Clear();
	g_navDirty = true;
	api->RegisterCvar_a("ai_think", "1", CVAR_NONE, "Monsters think and move (0 freezes their brains)", CvarNoop, nullptr);
	api->RegisterCvar_a("ai_debug_senses", "0", CVAR_NONE, "Draw monsters' view cones, sightlines, remembered positions and heard noises", CvarNoop, nullptr);
	api->RegisterCvar_a("ai_debug_paths", "0", CVAR_NONE, "Draw monsters' paths; 2 also draws the walking graph around the player", CvarNoop, nullptr);
	api->RegisterCvar_a("ai_debug_log", "0", CVAR_NONE, "Log monsters' mood and intent changes and deaths", CvarNoop, nullptr);
	api->RegisterCvar_a("ai_nav_cell", "16", CVAR_NONE, "Distance between the walking graph's columns, used the next time it is built", CvarNoop, nullptr);
	api->RegisterCvar_a("ai_nav_rebuild", "0", CVAR_NONE, "Set to 1 to scan the map for the walking graph again", NavRebuildChanged, nullptr);
	Monster_RegisterScriptOps();
	static const DebugPanelOps kPanelOps = { Monster_DebugSlotCount, Monster_DebugInfo };
	api->SetDebugPanelOps_a(&kPanelOps);
	g_ready = true;
	return true;
}

void Ai_Shutdown()
{
	g_ready = false;
	Monster_Clear();
	Monster_FreeModels();
	g_grid.Clear();
	g_player = INVALID_HANDLE;
}

void Ai_LevelChanged()
{
	// The new map's monsters have spawned by now, so they are not cleared: only the ones of the old map,
	// whose handles are stale, go
	Monster_Purge();
	g_mapWorld = api->GetEntityByIndex_a(kWorldIndex);
	ForgetMapState();
	g_player = INVALID_HANDLE;
	g_playerDead = false;
}

void Ai_EmitSound(SoundKind kind, Vec3f origin, float radius, EntityHandle source)
{
	if (!g_ready)
		return;
	// notarget: the player makes no noise either
	if (source != INVALID_HANDLE && source == g_player && Gameplay_NoTarget())
		return;
	if (!(radius > 0.0f))
		radius = Ai_NoiseRadius(kind);
	const float at[3] = { origin.x, origin.y, origin.z };
	g_bus.Emit(kind, at, radius, api->GetEntityTime_a(), source);
}

bool Ai_SetScripted(EntityHandle monster, bool scripted)
{
	return Monster_SetScripted(monster, scripted);
}

void Ai_Update(float)
{
	if (!g_ready)
		return;
	g_now = api->GetEntityTime_a();
	NoteMap();
	g_player = api->GetEntityByIndex_a(kPlayerIndex);
	g_playerDead = false;
	if (g_player != INVALID_HANDLE)
	{
		char deadFlag[16] = {};
		g_playerDead = api->GetEntityKeyValue_a(g_player, "deadflag", deadFlag, sizeof(deadFlag)) && std::atoi(deadFlag) != 0;
	}

	// The player's steps are a noise: faster is louder, creeping is silent
	if (g_player != INVALID_HANDLE && !g_playerDead && g_now >= g_nextFootstep)
	{
		ViewInfo view = {};
		if (api->GetView_a(&view) && view.onGround)
		{
			const float speed = std::sqrt(view.velocity.x * view.velocity.x + view.velocity.y * view.velocity.y);
			const GameSettings& settings = Game_Settings();
			if (speed >= settings.footstepMinSpeed)
			{
				Vec3f position = {};
				api->GetEntityOrigin_a(g_player, &position);
				Ai_EmitSound(SoundKind::Footstep, position, settings.footstepRadius * std::min(1.0f, speed / settings.footstepFullSpeed), g_player);
				g_nextFootstep = g_now + settings.footstepInterval;
			}
		}
	}

	// The use key, once per press
	const bool useDown = (api->GetInputButtons_a() & INPUT_USE) != 0;
	if (useDown && !g_useWasDown)
		Monster_PlayerUse();
	g_useWasDown = useDown;

	Monster_Purge();
	Monster_BeginTick(g_now);
}

void Ai_Render()
{
	if (!g_ready)
		return;
	const bool senses = api->GetCvarInt_a("ai_debug_senses") != 0;
	const int paths = api->GetCvarInt_a("ai_debug_paths");
	if (!senses && paths == 0)
		return;
	Monster_DebugDraw(senses, paths != 0);
	if (paths >= 2)
		DrawNavNearPlayer();
}

// ---- The classes of this game ----

namespace
{
	MonsterClassSet g_classes; // the speech tables of the classes live in it, so it stays where it is

	// The model and the box a class gets from the engine's class defaults (the same table the map's
	// entities use), so the game's monsters and the engine's idle ones are the same size and look
	void TakeClassDefaults(MonsterDef& def)
	{
		EntityClassDefaults defaults = {};
		if (!api->GetEntityClassDefaults_a(def.classname, &defaults))
			return;
		if (def.model[0] == '\0')
			strncpy_s(def.model, defaults.model, _TRUNCATE);
		if (defaults.flags & ENTITY_DEFAULTS_SIZE)
		{
			def.mins[0] = defaults.mins.x;
			def.mins[1] = defaults.mins.y;
			def.mins[2] = defaults.mins.z;
			def.maxs[0] = defaults.maxs.x;
			def.maxs[1] = defaults.maxs.y;
			def.maxs[2] = defaults.maxs.z;
		}
	}
}

MonsterClassSet& Ai_ClassSet()
{
	static bool filled = false;
	if (!filled)
	{
		MonsterClasses_Fill(g_classes);
		filled = true;
	}
	return g_classes;
}

RelationTable& Ai_RelationsForEdit()
{
	return g_relations;
}

void Ai_ClassesChanged()
{
	// A reload refilled the set from the defaults: the model and the box of each class come from the
	// engine's class defaults again
	MonsterClassSet& set = Ai_ClassSet();
	TakeClassDefaults(set.headcrab);
	TakeClassDefaults(set.zombie);
	TakeClassDefaults(set.guard);
	TakeClassDefaults(set.scientist);
	Monster_ConfigChanged();
}

bool Ai_RegisterMonsterClasses()
{
	MonsterClassSet& set = Ai_ClassSet();
	Ai_ClassesChanged();
	return Monster_Register(set.aitest) && Monster_Register(set.headcrab) && Monster_Register(set.zombie) &&
		Monster_Register(set.guard) && Monster_Register(set.scientist);
}
