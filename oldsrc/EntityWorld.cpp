#include "EntityWorld.h"
#include "Camera.h"
#include "ChangeLevel.h"
#include "Console.h"
#include "Cvar.h"
#include "Effects.h"
#include "Entity.h"
#include "EntityDefaults.h"
#include "Fgd.h"
#include "FileSystem.h"
#include "Log.h"
#include "Map.h"
#include "Player.h"
#include "SprGS.h"
#include "StudioModel.h"
#include "WorldCollision.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{
	// ent_create puts point entities this far in front of the camera, on the floor under a
	// camera at standing height (eye 28 above the origin, origin 36 above the feet)
	constexpr float kCreateDistance = 64.0f;
	constexpr float kEyeAboveFloor = 28.0f + 36.0f;
	// Lines of FGD parse errors shown per file; the rest are only counted
	constexpr size_t kMaxReportedFgdErrors = 20;

	MapData* g_mapData = nullptr;
	FgdDatabase g_fgd;
	// Frames of each sprite asked for, so env_sprites sharing one file read it once
	std::map<std::string, int> g_spriteFrameCounts;
	// Studio models that did not load on this map: every entity using one is kept but not drawn,
	// and the model is reported once instead of once per entity (a map full of monsters whose
	// models are missing would otherwise flood the log)
	std::set<std::string> g_unloadableModels;
	// Of those, the ones already named with an entity: the sequence lookup at spawn can find a
	// model missing before the first entity with it is drawn
	std::set<std::string> g_reportedModels;

	Cvar* g_skyColor[3] = {};
	Cvar* g_skyVector[3] = {};

	std::string ToLower(std::string text)
	{
		for (char& c : text)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return text;
	}

	// ---- EntityHost ----

	bool HostBrushModelBounds(int model, float mins[3], float maxs[3])
	{
		if (!g_mapData || model < 0 || static_cast<size_t>(model) >= g_mapData->bsp.models.size())
		{
			return false;
		}
		const BspModel& brush = g_mapData->bsp.models[static_cast<size_t>(model)];
		mins[0] = brush.mins.x;
		mins[1] = brush.mins.y;
		mins[2] = brush.mins.z;
		maxs[0] = brush.maxs.x;
		maxs[1] = brush.maxs.y;
		maxs[2] = brush.maxs.z;
		return true;
	}

	bool HostBrushModelHasBox(int model, const float origin[3], const float angles[3], const float boxMins[3], const float boxMaxs[3])
	{
		if (!g_mapData || model <= 0 || static_cast<size_t>(model) >= g_mapData->bsp.models.size())
		{
			return false;
		}
		// The box's centre through the hull for its size, as GoldSrc's SV_HullForBsp picks it
		float centre[3], mins[3], maxs[3], offset[3];
		for (int i = 0; i < 3; ++i)
		{
			centre[i] = (boxMins[i] + boxMaxs[i]) * 0.5f;
			mins[i] = boxMins[i] - centre[i];
			maxs[i] = boxMaxs[i] - centre[i];
		}
		const int hull = Collision_HullForBox(mins, maxs, offset);
		CollisionSolid solid;
		solid.model = static_cast<size_t>(model);
		std::memcpy(solid.origin, origin, sizeof(solid.origin));
		std::memcpy(solid.angles, angles, sizeof(solid.angles));
		const float point[3] = { centre[0] + offset[0], centre[1] + offset[1], centre[2] + offset[2] };
		return Collision_PointContents(g_mapData->bsp, &solid, 1, hull, point) == BSP_CONTENTS_SOLID;
	}

	int HostSpriteFrameCount(const char* path)
	{
		const std::string key = ToLower(path ? path : "");
		const auto found = g_spriteFrameCounts.find(key);
		if (found != g_spriteFrameCounts.end())
		{
			return found->second;
		}
		std::vector<uint8_t> data;
		SpriteGS sprite;
		int count = 0;
		if (FS_ReadFile(key.c_str(), data) && ParseSprGS(data.data(), data.size(), sprite))
		{
			count = static_cast<int>(sprite.frames.size());
		}
		g_spriteFrameCounts[key] = count;
		return count;
	}

	bool IsUnloadableModel(const std::string& path)
	{
		return g_unloadableModels.count(ToLower(path)) != 0;
	}

	void ReportUnloadableModel(const std::string& path, const Entity& entity)
	{
		g_unloadableModels.insert(ToLower(path));
		if (g_reportedModels.insert(ToLower(path)).second)
		{
			Log_Printf(LogLevel::Warning, "%s did not load: %s at %.0f %.0f %.0f and every other entity with it are kept but not drawn",
				path.c_str(), entity.classname.c_str(), entity.origin[0], entity.origin[1], entity.origin[2]);
		}
	}

	bool HostStudioSequences(const char* path, std::vector<EntitySequenceInfo>& outSequences)
	{
		outSequences.clear();
		const std::string model = path ? path : "";
		if (IsUnloadableModel(model))
		{
			return false;
		}
		std::vector<StudioSequenceSummary> sequences;
		if (!Studio_GetSequences(model.c_str(), sequences))
		{
			// The loader said why; the entity it was asked for is named when it is drawn
			g_unloadableModels.insert(ToLower(model));
			return false;
		}
		for (const StudioSequenceSummary& source : sequences)
		{
			EntitySequenceInfo info;
			info.name = source.name;
			info.activity = source.activity;
			info.activityWeight = source.activityWeight;
			info.frameCount = source.frameCount;
			info.fps = source.fps;
			info.looping = source.looping;
			outSequences.push_back(std::move(info));
		}
		return true;
	}

	void HostTraceBox(const float start[3], const float end[3], const float mins[3], const float maxs[3], EntityTrace& out)
	{
		TraceInfo trace = {};
		World_TraceBoxForGame({ start[0], start[1], start[2] }, { end[0], end[1], end[2] }, { mins[0], mins[1], mins[2] },
			{ maxs[0], maxs[1], maxs[2] }, &trace);
		out.allSolid = trace.allSolid != 0;
		out.startSolid = trace.startSolid != 0;
		out.fraction = trace.fraction;
		out.endPos[0] = trace.endPos.x;
		out.endPos[1] = trace.endPos.y;
		out.endPos[2] = trace.endPos.z;
	}

	void HostSetLightStyle(int style, const char* pattern)
	{
		Map_SetLightStyle(style, pattern);
	}

	void HostSetSkyLight(const float color[3], const float direction[3])
	{
		char text[32];
		for (int i = 0; i < 3; ++i)
		{
			if (g_skyColor[i])
			{
				std::snprintf(text, sizeof(text), "%g", color[i]);
				Cvar_Set(*g_skyColor[i], text, false);
			}
			if (g_skyVector[i])
			{
				std::snprintf(text, sizeof(text), "%g", direction[i]);
				Cvar_Set(*g_skyVector[i], text, false);
			}
		}
	}

	void HostReleaseRender(Entity& entity)
	{
		if (entity.renderHandle != 0)
		{
			Studio_FreeMapInstance(entity.renderHandle);
		}
		entity.renderHandle = 0;
		entity.renderModel.clear();
		entity.renderFailed = false;
	}

	bool HostPushEntities(Entity& pusher, const float move[3], const float amove[3], EntityHandle* outBlocker)
	{
		// The player is the only entity that collides with brush movers so far
		if (!g_mapData || pusher.brushModel <= 0)
		{
			return true;
		}
		CollisionSolid solid;
		solid.model = static_cast<size_t>(pusher.brushModel);
		std::memcpy(solid.origin, pusher.origin, sizeof(solid.origin));
		std::memcpy(solid.angles, pusher.angles, sizeof(solid.angles));
		solid.owner = pusher.Handle();
		if (Player_PushedBy(solid, move, amove))
		{
			return true;
		}
		const Entity* player = Entity_ByIndex(ENTITY_PLAYER);
		*outBlocker = player ? player->Handle() : INVALID_HANDLE;
		return false;
	}

	void HostPrint(int level, const char* text)
	{
		Log_Write(level >= 2 ? LogLevel::Error : (level == 1 ? LogLevel::Warning : LogLevel::Info), text);
	}

	// ---- FGD files ----

	bool ReadTextFile(const std::string& path, std::string& outText)
	{
		std::vector<uint8_t> data;
		if (!FS_ReadFile(path.c_str(), data))
		{
			return false;
		}
		outText.assign(data.begin(), data.end());
		return true;
	}

	// @include "x.fgd" is looked for next to the including file first, then through the search paths
	bool LoadIncludedFgd(const std::string& path, const std::string& includingFile, std::string& outText, std::string& outResolvedName)
	{
		const size_t slash = includingFile.find_last_of("/\\");
		if (slash != std::string::npos)
		{
			const std::string sibling = includingFile.substr(0, slash + 1) + path;
			if (ReadTextFile(sibling, outText))
			{
				outResolvedName = sibling;
				return true;
			}
		}
		if (ReadTextFile(path, outText))
		{
			outResolvedName = path;
			return true;
		}
		return false;
	}

	bool LoadFgd(const std::string& path)
	{
		std::string text;
		if (!ReadTextFile(path, text))
		{
			Log_Printf(LogLevel::Warning, "fgd_load: %s not found", path.c_str());
			return false;
		}
		std::vector<std::string> errors;
		const size_t classes = g_fgd.Parse(text, path, LoadIncludedFgd, &errors);
		for (size_t i = 0; i < errors.size() && i < kMaxReportedFgdErrors; ++i)
		{
			Log_Printf(LogLevel::Warning, "%s", errors[i].c_str());
		}
		if (errors.size() > kMaxReportedFgdErrors)
		{
			Log_Printf(LogLevel::Warning, "... and %zu more errors in %s", errors.size() - kMaxReportedFgdErrors, path.c_str());
		}
		Log_Printf(LogLevel::Info, "Loaded %zu entity classes from %s (%zu errors), %zu classes known", classes, path.c_str(),
			errors.size(), g_fgd.ClassCount());
		return true;
	}

	// ---- Rendering ----

	StudioSpawnParams StudioParams(const Entity& entity)
	{
		StudioSpawnParams params;
		std::memcpy(params.origin, entity.origin, sizeof(params.origin));
		std::memcpy(params.angles, entity.angles, sizeof(params.angles));
		params.scale = entity.scale;
		params.sequence = entity.sequence;
		// The map's "frame" key is where the sequence starts, 0..256 of its length
		params.frame = entity.frame;
		params.frameIsCycle = true;
		params.framerate = entity.framerate;
		params.sequenceStarts = entity.sequenceStarts;
		params.skin = entity.skin;
		params.body = entity.body;
		params.renderMode = entity.rendermode;
		params.renderAmount = entity.renderamt;
		return params;
	}

	void SyncStudio(Entity& entity, bool hidden)
	{
		if (entity.renderModel != entity.model)
		{
			HostReleaseRender(entity);
			entity.renderModel = entity.model;
		}
		const StudioSpawnParams params = StudioParams(entity);
		if (entity.renderHandle == 0 && !entity.renderFailed)
		{
			// A model that already failed is not loaded (and reported) again for every entity
			if (!IsUnloadableModel(entity.model))
			{
				entity.renderHandle = Studio_Spawn(entity.model.c_str(), params, StudioOwner::Map);
			}
			if (entity.renderHandle == 0)
			{
				entity.renderFailed = true;
				ReportUnloadableModel(entity.model, entity);
			}
		}
		if (entity.renderHandle != 0)
		{
			Studio_UpdateMapInstance(entity.renderHandle, params, !hidden);
		}
	}

	Entity* EntityFromArgument(const std::string& text)
	{
		char* end = nullptr;
		const unsigned long index = std::strtoul(text.c_str(), &end, 10);
		if (end == text.c_str() || *end != '\0')
		{
			return nullptr;
		}
		return Entity_ByIndex(static_cast<u32>(index));
	}

	const char* SolidName(int solid)
	{
		switch (solid)
		{
		case SOLID_NOT: return "not";
		case SOLID_TRIGGER: return "trigger";
		case SOLID_BBOX: return "bbox";
		case SOLID_SLIDEBOX: return "slidebox";
		case SOLID_BSP: return "bsp";
		default: return "?";
		}
	}

	void PrintEntity(const Entity& entity)
	{
		Log_Printf(LogLevel::Info, "Entity %u (handle %08x): %s%s", entity.index, entity.Handle(), entity.classname.c_str(),
			entity.gameClass ? " (game class)" : (Entity_HasClass(entity.classname.c_str()) ? "" : " (no class)"));
		if (!entity.targetname.empty() || !entity.target.empty() || !entity.killtarget.empty())
		{
			Log_Printf(LogLevel::Info, "  targetname \"%s\" target \"%s\" killtarget \"%s\"", entity.targetname.c_str(),
				entity.target.c_str(), entity.killtarget.c_str());
		}
		Log_Printf(LogLevel::Info, "  origin %g %g %g  angles %g %g %g  velocity %g %g %g", entity.origin[0], entity.origin[1],
			entity.origin[2], entity.angles[0], entity.angles[1], entity.angles[2], entity.velocity[0], entity.velocity[1], entity.velocity[2]);
		Log_Printf(LogLevel::Info, "  model \"%s\" sequence %d frame %g framerate %g skin %d body %d scale %g", entity.model.c_str(),
			entity.sequence, entity.frame, entity.framerate, entity.skin, entity.body, entity.scale);
		Log_Printf(LogLevel::Info, "  rendermode %d renderamt %g rendercolor %g %g %g renderfx %d effects %u flags %u", entity.rendermode,
			entity.renderamt, entity.rendercolor[0], entity.rendercolor[1], entity.rendercolor[2], entity.renderfx, entity.effects, entity.flags);
		Log_Printf(LogLevel::Info, "  solid %s movetype %d spawnflags %d mins %g %g %g maxs %g %g %g", SolidName(entity.solid),
			entity.movetype, entity.spawnflags, entity.mins[0], entity.mins[1], entity.mins[2], entity.maxs[0], entity.maxs[1], entity.maxs[2]);
		Log_Printf(LogLevel::Info, "  nextthink %g ltime %g (time %g) health %g speed %g delay %g", entity.nextthink, entity.ltime,
			Entity_Time(), entity.health, entity.speed, entity.delay);
		const size_t firstDefault = static_cast<size_t>(entity.fgdFirstDefault);
		const size_t endDefault = firstDefault + static_cast<size_t>(entity.fgdDefaults);
		const size_t firstClassDefault = static_cast<size_t>(entity.classFirstDefault);
		const size_t endClassDefault = firstClassDefault + static_cast<size_t>(entity.classDefaults);
		for (size_t i = 0; i < entity.keyValues.size(); ++i)
		{
			const char* origin = (i >= firstDefault && i < endDefault) ? "  (FGD default)" :
				((i >= firstClassDefault && i < endClassDefault) ? "  (class default)" : "");
			Log_Printf(LogLevel::Info, "  \"%s\" \"%s\"%s", entity.keyValues[i].first.c_str(), entity.keyValues[i].second.c_str(), origin);
		}
	}

	void PrintClassDefaults(const std::string& name)
	{
		EntityClassDefaults defaults;
		if (!EntityDefaults_Find(name.c_str(), defaults))
		{
			return;
		}
		std::string text = (defaults.flags & ENTITY_DEFAULTS_MONSTER) ? "monster" : "item";
		text += defaults.model[0] ? std::string(", model ") + defaults.model : std::string(", model from the model key");
		if (defaults.flags & ENTITY_DEFAULTS_SIZE)
		{
			char box[128];
			std::snprintf(box, sizeof(box), ", box %g %g %g, %g %g %g", defaults.mins.x, defaults.mins.y, defaults.mins.z,
				defaults.maxs.x, defaults.maxs.y, defaults.maxs.z);
			text += box;
		}
		if (defaults.flags & ENTITY_DEFAULTS_NO_DROP)
			text += ", does not drop to the floor";
		if (defaults.sequence >= 0)
			text += ", sequence " + std::to_string(defaults.sequence);
		else if (defaults.sequenceNames[0])
			text += std::string(", sequence ") + defaults.sequenceNames;
		Log_Printf(LogLevel::Info, "  class defaults: %s", text.c_str());
	}

	void PrintFgdClass(const std::string& name)
	{
		FgdClass fgdClass;
		const bool known = g_fgd.Resolve(name, fgdClass);
		EntityClassDefaults defaults;
		const char* registered = "no class: kept as a plain entity";
		if (Entity_IsGameClass(name.c_str()))
			registered = "spawned by game.dll";
		else if (Entity_HasEngineClass(name.c_str()))
			registered = "spawned by the engine";
		else if (EntityDefaults_Find(name.c_str(), defaults))
			registered = "spawned by the engine from its class defaults";
		if (!known)
		{
			Log_Printf(LogLevel::Info, "%s: not in the loaded FGD files (%s)", name.c_str(), registered);
			PrintClassDefaults(name);
			return;
		}
		const char* type = fgdClass.type == FgdClassType::Base ? "@BaseClass" : (fgdClass.type == FgdClassType::Solid ? "@SolidClass" : "@PointClass");
		Log_Printf(LogLevel::Info, "%s %s: \"%s\" (%s:%d, %s)", type, fgdClass.name.c_str(), fgdClass.description.c_str(),
			fgdClass.sourceFile.c_str(), fgdClass.sourceLine, registered);
		std::string bases;
		for (const std::string& base : fgdClass.bases)
			bases += (bases.empty() ? "" : ", ") + base;
		if (!bases.empty())
			Log_Printf(LogLevel::Info, "  base(%s)", bases.c_str());
		if (fgdClass.hasSize)
			Log_Printf(LogLevel::Info, "  size(%g %g %g, %g %g %g)", fgdClass.mins[0], fgdClass.mins[1], fgdClass.mins[2],
				fgdClass.maxs[0], fgdClass.maxs[1], fgdClass.maxs[2]);
		if (fgdClass.hasColor)
			Log_Printf(LogLevel::Info, "  color(%d %d %d)", fgdClass.color[0], fgdClass.color[1], fgdClass.color[2]);
		if (!fgdClass.model.empty() || fgdClass.modelFromKey)
			Log_Printf(LogLevel::Info, "  model: %s", fgdClass.modelFromKey ? "from the model key" : fgdClass.model.c_str());
		if (!fgdClass.sprite.empty() || fgdClass.spriteFromKey)
			Log_Printf(LogLevel::Info, "  sprite: %s", fgdClass.spriteFromKey ? "from the model key" : fgdClass.sprite.c_str());
		if (!fgdClass.iconSprite.empty())
			Log_Printf(LogLevel::Info, "  iconsprite: %s (editor only)", fgdClass.iconSprite.c_str());
		PrintClassDefaults(name);
		for (const FgdKey& key : fgdClass.keys)
		{
			Log_Printf(LogLevel::Info, "  %s(%s) \"%s\"%s%s%s", key.name.c_str(), key.type.c_str(), key.displayName.c_str(),
				key.hasDefault ? " default \"" : "", key.hasDefault ? key.defaultValue.c_str() : "", key.hasDefault ? "\"" : "");
			for (const FgdChoice& choice : key.choices)
			{
				Log_Printf(LogLevel::Info, "    %s: \"%s\"%s", choice.value.c_str(), choice.label.c_str(), choice.flagDefault ? " (on)" : "");
			}
		}
	}

	int ParseUseType(const std::string& text, bool& ok)
	{
		ok = true;
		const std::string lower = ToLower(text);
		if (lower == "off" || lower == "0")
			return USE_OFF;
		if (lower == "on" || lower == "1")
			return USE_ON;
		if (lower == "set" || lower == "2")
			return USE_SET;
		if (lower == "toggle" || lower == "3")
			return USE_TOGGLE;
		ok = false;
		return USE_TOGGLE;
	}

	void CopyText(const std::string& text, char* out, u32 size)
	{
		if (!out || size == 0)
			return;
		const size_t count = (std::min)(text.size(), static_cast<size_t>(size - 1));
		std::memcpy(out, text.data(), count);
		out[count] = '\0';
	}
}

void EntityWorld_Init()
{
	EntityHost host;
	host.brushModelBounds = HostBrushModelBounds;
	host.brushModelHasBox = HostBrushModelHasBox;
	host.spriteFrameCount = HostSpriteFrameCount;
	host.studioSequences = HostStudioSequences;
	host.traceBox = HostTraceBox;
	host.setLightStyle = HostSetLightStyle;
	host.setSkyLight = HostSetSkyLight;
	host.releaseRender = HostReleaseRender;
	host.pushEntities = HostPushEntities;
	host.print = HostPrint;
	host.changeLevel = [](const char* map, const char* landmark, const char* changeTarget, float changeDelay)
		{
			ChangeLevel_Request(map, landmark, changeTarget, changeDelay);
		};
	Entity_SetHost(host);
	Entity_SetFgd(&g_fgd);

	// Movement and the game's traces collide with the solid brush entities where they are now
	World_SetSolidsProvider([](CollisionSolid& world, std::vector<CollisionSolid>& outSolids)
		{
			if (const Entity* worldspawn = Entity_ByIndex(ENTITY_WORLD))
			{
				world.owner = worldspawn->Handle();
			}
			Entity_ForEachSolid([&outSolids](const EntitySolidBrush& brush)
				{
					CollisionSolid solid;
					solid.model = static_cast<size_t>(brush.brushModel);
					std::memcpy(solid.origin, brush.origin, sizeof(solid.origin));
					std::memcpy(solid.angles, brush.angles, sizeof(solid.angles));
					solid.owner = brush.handle;
					outSolids.push_back(solid);
				});
		});

	// GoldSrc's sky light cvars, which light_environment sets for the studio lighting
	const char* const kColorNames[3] = { "sv_skycolor_r", "sv_skycolor_g", "sv_skycolor_b" };
	const char* const kVectorNames[3] = { "sv_skyvec_x", "sv_skyvec_y", "sv_skyvec_z" };
	for (int i = 0; i < 3; ++i)
	{
		g_skyColor[i] = Cvar_Register(kColorNames[i], "0", CVAR_NONE, "Sky light colour (0..255), set by the map's light_environment");
		g_skyVector[i] = Cvar_Register(kVectorNames[i], "0", CVAR_NONE, "Direction the sky light shines in, set by the map's light_environment");
	}

	// Every .fgd at the top of the game folders: the entity definitions the maps were made with
	for (const std::string& file : FS_ListFiles(".", ".fgd"))
	{
		LoadFgd(file);
	}
}

void EntityWorld_Shutdown()
{
	EntityWorld_UnloadMap();
	World_SetSolidsProvider(nullptr);
	Entity_SetFgd(nullptr);
	g_fgd.Clear();
}

size_t EntityWorld_LoadMap(MapData& map)
{
	EntityWorld_UnloadMap();
	g_mapData = &map;
	g_spriteFrameCounts.clear();
	g_unloadableModels.clear();
	g_reportedModels.clear();
	Entity_BeginMap(("maps/" + map.name + ".bsp").c_str(), static_cast<int>(map.bsp.models.size()));
	std::vector<EntityKeyValues> entities;
	entities.reserve(map.bsp.entities.size());
	for (const BspEntity& entity : map.bsp.entities)
	{
		entities.push_back(entity.keyValues);
	}
	return Entity_SpawnMapEntities(entities);
}

void EntityWorld_UnloadMap()
{
	if (!g_mapData)
	{
		return;
	}
	Entity_Clear();
	Effects_Clear(); // marks on the old map's walls and flashes of models that are gone
	g_mapData->brushEntities.clear();
	g_mapData->sprites.clear();
	g_mapData = nullptr;
}

bool EntityWorld_GetSpawnPoint(float outOrigin[3], float outAngles[3])
{
	Entity* spawn = Entity_FindByClassname(nullptr, "info_player_start");
	if (!spawn)
	{
		spawn = Entity_FindByClassname(nullptr, "info_player_deathmatch");
	}
	if (!spawn)
	{
		return false;
	}
	std::memcpy(outOrigin, spawn->origin, sizeof(float) * 3);
	std::memcpy(outAngles, spawn->angles, sizeof(float) * 3);
	return true;
}

void EntityWorld_MovePlayer(const float origin[3], const float angles[3], const float velocity[3],
	const float mins[3], const float maxs[3], bool noclip)
{
	Entity* player = g_mapData ? Entity_ByIndex(ENTITY_PLAYER) : nullptr;
	if (!player)
	{
		return;
	}
	std::memcpy(player->angles, angles, sizeof(player->angles));
	std::memcpy(player->velocity, velocity, sizeof(player->velocity));
	player->movetype = noclip ? MOVETYPE_NOCLIP : MOVETYPE_WALK;
	Entity_SetSize(*player, mins, maxs);
	Entity_SetOrigin(*player, origin);
	Entity_TouchTriggers(*player);
}

void EntityWorld_PlayerImpact(EntityHandle solid)
{
	Entity* player = g_mapData ? Entity_ByIndex(ENTITY_PLAYER) : nullptr;
	Entity* other = Entity_FromHandle(solid);
	if (player && other && other != player)
	{
		Entity_Impact(*player, *other);
	}
}

void EntityWorld_Tick(float dt)
{
	if (!g_mapData)
	{
		return;
	}
	Entity_RunFrame(dt);
}

void EntityWorld_SyncRender()
{
	if (!g_mapData)
	{
		return;
	}
	MapData& map = *g_mapData;
	map.brushEntities.clear();
	map.sprites.clear();
	const size_t brushModelCount = map.bsp.models.size();
	Entity_ForEach([&](Entity& entity)
		{
			const bool hidden = (entity.effects & EF_NODRAW) != 0;
			if (entity.modelKind != EntityModelKind::Studio && entity.renderHandle != 0)
			{
				HostReleaseRender(entity);
			}
			switch (entity.modelKind)
			{
			case EntityModelKind::Brush:
				if (!hidden && entity.brushModel > 0 && static_cast<size_t>(entity.brushModel) < brushModelCount)
				{
					MapBrushEntity brush;
					brush.model = static_cast<size_t>(entity.brushModel);
					std::memcpy(brush.origin, entity.origin, sizeof(brush.origin));
					std::memcpy(brush.angles, entity.angles, sizeof(brush.angles));
					brush.renderMode = entity.rendermode;
					brush.renderAmount = entity.renderamt;
					std::memcpy(brush.renderColor, entity.rendercolor, sizeof(brush.renderColor));
					brush.alternateFrames = entity.frame != 0.0f;
					map.brushEntities.push_back(brush);
				}
				break;
			case EntityModelKind::Studio:
				SyncStudio(entity, hidden);
				break;
			case EntityModelKind::Sprite:
				if (!hidden)
				{
					MapSpriteEntity sprite;
					sprite.model = entity.model;
					std::memcpy(sprite.origin, entity.origin, sizeof(sprite.origin));
					std::memcpy(sprite.angles, entity.angles, sizeof(sprite.angles));
					sprite.frame = static_cast<int>(entity.frame);
					sprite.scale = entity.scale;
					sprite.renderMode = entity.rendermode;
					sprite.renderAmount = entity.renderamt;
					std::memcpy(sprite.renderColor, entity.rendercolor, sizeof(sprite.renderColor));
					map.sprites.push_back(sprite);
				}
				break;
			default:
				break;
			}
		});
}

void EntityWorld_RegisterCommands(Console& console)
{
	Cvar_Register("developer", "0", CVAR_NONE, "1 = log more about what entities do (FGD defaults, killtargets)",
		[](Cvar& cvar) { Entity_SetDeveloper(cvar.intValue); });

	console.RegisterCommand("ent_list", [](const std::vector<std::string>& args)
		{
			const std::string filter = args.size() > 1 ? ToLower(args[1]) : std::string();
			size_t count = 0;
			Entity_ForEach([&](Entity& entity)
				{
					if (!filter.empty() && ToLower(entity.classname).find(filter) == std::string::npos)
						return;
					Log_Printf(LogLevel::Info, "  %4u %-24s %-16s %-28s %g %g %g%s", entity.index, entity.classname.c_str(),
						entity.targetname.empty() ? "-" : entity.targetname.c_str(), entity.model.empty() ? "-" : entity.model.c_str(),
						entity.origin[0], entity.origin[1], entity.origin[2], (entity.effects & EF_NODRAW) ? " (hidden)" : "");
					++count;
				});
			Log_Printf(LogLevel::Info, "%zu entities (index classname targetname model origin)", count);
		}, "List the entities: ent_list [classname filter]");

	console.RegisterCommand("ent_info", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: ent_info <entity index> | <classname> (its FGD definition)");
				return;
			}
			if (Entity* entity = EntityFromArgument(args[1]))
			{
				PrintEntity(*entity);
				return;
			}
			if (std::isdigit(static_cast<unsigned char>(args[1][0])))
			{
				Log_Printf(LogLevel::Info, "ent_info: no entity %s", args[1].c_str());
				return;
			}
			PrintFgdClass(args[1]);
		}, "Show an entity's fields and keys, or a class's FGD definition: ent_info <index> | <classname>");

	console.RegisterCommand("ent_fire", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: ent_fire <targetname> [on|off|toggle|set]");
				return;
			}
			bool ok = true;
			const int useType = args.size() > 2 ? ParseUseType(args[2], ok) : USE_TOGGLE;
			if (!ok)
			{
				Log_Printf(LogLevel::Warning, "ent_fire: \"%s\" is not on, off, toggle or set", args[2].c_str());
				return;
			}
			size_t count = 0;
			for (Entity* e = Entity_FindByTargetname(nullptr, args[1].c_str()); e; e = Entity_FindByTargetname(e, args[1].c_str()))
				++count;
			if (count == 0)
			{
				Log_Printf(LogLevel::Info, "ent_fire: no entity is named %s", args[1].c_str());
				return;
			}
			Entity* player = Entity_ByIndex(ENTITY_PLAYER);
			Entity_FireTargets(args[1].c_str(), player, player, useType, 0.0f);
			Log_Printf(LogLevel::Info, "Fired %s (%zu %s)", args[1].c_str(), count, count == 1 ? "entity" : "entities");
		}, "Use every entity with a targetname: ent_fire <targetname> [on|off|toggle|set]");

	console.RegisterCommand("ent_create", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: ent_create <classname> [key value ...]");
				return;
			}
			if (!g_mapData)
			{
				Log_Write(LogLevel::Warning, "ent_create: no map is loaded");
				return;
			}
			EntityKeyValues keys = { { "classname", args[1] } };
			for (size_t i = 2; i + 1 < args.size(); i += 2)
			{
				keys.emplace_back(args[i], args[i + 1]);
			}
			auto hasKey = [&keys](const char* name)
				{
					return std::any_of(keys.begin(), keys.end(), [name](const auto& kv) { return ToLower(kv.first) == name; });
				};
			if (!hasKey("origin"))
			{
				const CameraState& camera = Camera_Get();
				float forward[3], right[3], up[3];
				Camera_AngleVectors(camera.angles, forward, right, up);
				float length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1]);
				if (length < 0.001f)
				{
					forward[0] = 1.0f;
					forward[1] = 0.0f;
					length = 1.0f;
				}
				char origin[96];
				std::snprintf(origin, sizeof(origin), "%g %g %g", camera.origin[0] + forward[0] / length * kCreateDistance,
					camera.origin[1] + forward[1] / length * kCreateDistance, camera.origin[2] - kEyeAboveFloor);
				keys.emplace_back("origin", origin);
				if (!hasKey("angles") && !hasKey("angle"))
				{
					char angles[64];
					std::snprintf(angles, sizeof(angles), "0 %g 0", camera.angles[1] + 180.0f); // facing the camera
					keys.emplace_back("angles", angles);
				}
			}
			Entity* entity = Entity_SpawnFromKeys(keys);
			if (!entity || entity->IsRemoved())
			{
				Log_Printf(LogLevel::Warning, "ent_create: %s was not created", args[1].c_str());
				return;
			}
			Log_Printf(LogLevel::Info, "Created entity %u: %s at %g %g %g", entity->index, entity->classname.c_str(),
				entity->origin[0], entity->origin[1], entity->origin[2]);
		}, "Spawn an entity in front of the camera: ent_create <classname> [key value ...]");

	console.RegisterCommand("ent_remove", [](const std::vector<std::string>& args)
		{
			Entity* entity = args.size() > 1 ? EntityFromArgument(args[1]) : nullptr;
			if (!entity || entity->index == ENTITY_WORLD || entity->index == ENTITY_PLAYER)
			{
				Log_Write(LogLevel::Info, "Usage: ent_remove <entity index> (not 0, the world, or 1, the player)");
				return;
			}
			Log_Printf(LogLevel::Info, "Removing entity %u (%s)", entity->index, entity->classname.c_str());
			Entity_Remove(*entity);
		}, "Remove an entity at the end of the tick: ent_remove <index>");

	console.RegisterCommand("fgd_load", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: fgd_load <file.fgd> (entities spawned from then on use it)");
				return;
			}
			LoadFgd(args[1]);
		}, "Load entity definitions from a Valve .fgd file: fgd_load <file>");

	console.RegisterCommand("fgd_classes", [](const std::vector<std::string>& args)
		{
			const std::string filter = args.size() > 1 ? ToLower(args[1]) : std::string();
			size_t count = 0;
			g_fgd.ForEach([&](const FgdClass& fgdClass)
				{
					if (!filter.empty() && ToLower(fgdClass.name).find(filter) == std::string::npos)
						return;
					const char* type = fgdClass.type == FgdClassType::Base ? "base " : (fgdClass.type == FgdClassType::Solid ? "solid" : "point");
					Log_Printf(LogLevel::Info, "  %s %-28s %s%s", type, fgdClass.name.c_str(), fgdClass.description.c_str(),
						Entity_HasClass(fgdClass.name.c_str()) ? "" : (fgdClass.type == FgdClassType::Base ? "" : "  [no class]"));
					++count;
				});
			Log_Printf(LogLevel::Info, "%zu classes from %zu FGD files", count, g_fgd.Files().size());
		}, "List the classes of the loaded FGD files: fgd_classes [filter]");
}

// ---- EngineAPI ----

bool EntityApi_RegisterClass(const char* classname, EntitySpawnFunc_a spawn)
{
	return Entity_RegisterGameClass(classname, spawn);
}

u32 EntityApi_GetCount()
{
	return Entity_Count();
}

EntityHandle EntityApi_GetByIndex(u32 index)
{
	const Entity* entity = Entity_ByIndex(index);
	return entity ? entity->Handle() : INVALID_HANDLE;
}

namespace
{
	// "after" must still be valid: a stale handle ends the search instead of restarting it
	bool SearchStart(EntityHandle after, Entity*& outStart)
	{
		outStart = nullptr;
		if (after == INVALID_HANDLE)
			return true;
		outStart = Entity_FromHandle(after);
		return outStart != nullptr;
	}
}

EntityHandle EntityApi_FindByClassname(EntityHandle after, const char* classname)
{
	Entity* start = nullptr;
	if (!SearchStart(after, start))
		return INVALID_HANDLE;
	const Entity* found = Entity_FindByClassname(start, classname);
	return found ? found->Handle() : INVALID_HANDLE;
}

EntityHandle EntityApi_FindByTargetname(EntityHandle after, const char* targetname)
{
	Entity* start = nullptr;
	if (!SearchStart(after, start))
		return INVALID_HANDLE;
	const Entity* found = Entity_FindByTargetname(start, targetname);
	return found ? found->Handle() : INVALID_HANDLE;
}

EntityHandle EntityApi_FindInSphere(EntityHandle after, Vec3f origin, f32 radius)
{
	Entity* start = nullptr;
	if (!SearchStart(after, start))
		return INVALID_HANDLE;
	const float point[3] = { origin.x, origin.y, origin.z };
	const Entity* found = Entity_FindInSphere(start, point, radius);
	return found ? found->Handle() : INVALID_HANDLE;
}

bool EntityApi_IsValid(EntityHandle handle)
{
	// A removed entity is not valid any more, even though it is only freed at the end of the
	// tick: it no longer thinks, touches or takes callbacks, which is what the game asks this for
	const Entity* entity = Entity_FromHandle(handle);
	return entity != nullptr && !entity->IsRemoved();
}

bool EntityApi_GetKeyValue(EntityHandle handle, const char* key, char* outValue, u32 valueSize)
{
	const Entity* entity = Entity_FromHandle(handle);
	std::string value;
	if (!entity || !Entity_GetKeyValue(*entity, key, value))
	{
		CopyText(std::string(), outValue, valueSize);
		return false;
	}
	CopyText(value, outValue, valueSize);
	return true;
}

bool EntityApi_SetKeyValue(EntityHandle handle, const char* key, const char* value)
{
	Entity* entity = Entity_FromHandle(handle);
	if (!entity || !key || !*key)
		return false;
	Entity_SetKeyValue(*entity, key, value);
	return true;
}

u32 EntityApi_GetKeyCount(EntityHandle handle)
{
	const Entity* entity = Entity_FromHandle(handle);
	return entity ? static_cast<u32>(entity->keyValues.size()) : 0;
}

bool EntityApi_GetKeyByIndex(EntityHandle handle, u32 index, char* outKey, u32 keySize, char* outValue, u32 valueSize)
{
	const Entity* entity = Entity_FromHandle(handle);
	if (!entity || index >= entity->keyValues.size())
	{
		CopyText(std::string(), outKey, keySize);
		CopyText(std::string(), outValue, valueSize);
		return false;
	}
	CopyText(entity->keyValues[index].first, outKey, keySize);
	CopyText(entity->keyValues[index].second, outValue, valueSize);
	return true;
}

bool EntityApi_GetOrigin(EntityHandle handle, Vec3f* outValue)
{
	const Entity* entity = Entity_FromHandle(handle);
	if (!entity || !outValue)
		return false;
	*outValue = { entity->origin[0], entity->origin[1], entity->origin[2] };
	return true;
}

void EntityApi_SetOrigin(EntityHandle handle, Vec3f value)
{
	if (Entity* entity = Entity_FromHandle(handle))
	{
		const float origin[3] = { value.x, value.y, value.z };
		Entity_SetOrigin(*entity, origin);
	}
}

bool EntityApi_GetAngles(EntityHandle handle, Vec3f* outValue)
{
	const Entity* entity = Entity_FromHandle(handle);
	if (!entity || !outValue)
		return false;
	*outValue = { entity->angles[0], entity->angles[1], entity->angles[2] };
	return true;
}

void EntityApi_SetAngles(EntityHandle handle, Vec3f value)
{
	if (Entity* entity = Entity_FromHandle(handle))
	{
		entity->angles[0] = std::isfinite(value.x) ? value.x : 0.0f;
		entity->angles[1] = std::isfinite(value.y) ? value.y : 0.0f;
		entity->angles[2] = std::isfinite(value.z) ? value.z : 0.0f;
		Entity_UpdateAbsBounds(*entity);
	}
}

bool EntityApi_SetModel(EntityHandle handle, const char* model)
{
	Entity* entity = Entity_FromHandle(handle);
	if (!entity)
		return false;
	// Through the key, so ent_info and a later respawn from the keys see the new model
	Entity_SetKeyValue(*entity, "model", model ? model : "");
	return entity->modelKind != EntityModelKind::None || entity->model.empty();
}

EntityHandle EntityApi_Spawn(const char* classname, const char* const* keyValuePairs, u32 pairCount)
{
	if (!g_mapData || !classname || !*classname)
		return INVALID_HANDLE;
	EntityKeyValues keys = { { "classname", classname } };
	for (u32 i = 0; keyValuePairs && i < pairCount; ++i)
	{
		const char* key = keyValuePairs[i * 2];
		const char* value = keyValuePairs[i * 2 + 1];
		if (key && *key)
			keys.emplace_back(key, value ? value : "");
	}
	const Entity* entity = Entity_SpawnFromKeys(keys);
	return (entity && !entity->IsRemoved()) ? entity->Handle() : INVALID_HANDLE;
}

void EntityApi_Remove(EntityHandle handle)
{
	if (Entity* entity = Entity_FromHandle(handle))
		Entity_Remove(*entity);
}

void EntityApi_SetThink(EntityHandle handle, EntityThinkFunc_a think, f64 nextThink)
{
	if (Entity* entity = Entity_FromHandle(handle); entity && !entity->IsRemoved())
	{
		entity->gameThink = think;
		entity->nextthink = std::isfinite(nextThink) ? nextThink : 0.0;
	}
}

void EntityApi_SetTouch(EntityHandle handle, EntityTouchFunc_a touch)
{
	if (Entity* entity = Entity_FromHandle(handle); entity && !entity->IsRemoved())
		entity->gameTouch = touch;
}

void EntityApi_SetUse(EntityHandle handle, EntityUseFunc_a use)
{
	if (Entity* entity = Entity_FromHandle(handle); entity && !entity->IsRemoved())
		entity->gameUse = use;
}

void EntityApi_Use(EntityHandle target, EntityHandle activator, EntityHandle caller, i32 useType, f32 value)
{
	if (Entity* entity = Entity_FromHandle(target))
		Entity_Use(*entity, Entity_FromHandle(activator), Entity_FromHandle(caller), useType, value);
}

void EntityApi_UseTargets(EntityHandle self, EntityHandle activator, i32 useType, f32 value)
{
	if (Entity* entity = Entity_FromHandle(self))
		Entity_UseTargets(*entity, Entity_FromHandle(activator), useType, value);
}

void EntityApi_FireTargets(const char* targetname, EntityHandle activator, EntityHandle caller, i32 useType, f32 value)
{
	Entity_FireTargets(targetname, Entity_FromHandle(activator), Entity_FromHandle(caller), useType, value);
}

f64 EntityApi_GetTime()
{
	return Entity_Time();
}

bool EntityApi_SetClassDefaults(const char* classname, const EntityClassDefaults* defaults)
{
	return EntityDefaults_SetGame(classname, defaults);
}

bool EntityApi_GetClassDefaults(const char* classname, EntityClassDefaults* outDefaults)
{
	return outDefaults && EntityDefaults_Find(classname, *outDefaults);
}
