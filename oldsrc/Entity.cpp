#include "Entity.h"
#include "EntityDefaults.h"
#include "Fgd.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <set>

namespace
{
	// The helper GoldSrc's SUB_UseTargets leaves behind to fire a delayed target
	constexpr const char* kDelayedUseClass = "DelayedUse";

	// The entity list. A deque keeps every Entity at the same address while new ones are added,
	// so a reference held by a think or touch callback stays valid when it spawns something.
	std::deque<Entity> g_entities;
	u32 g_count = 0; // highest used index + 1

	double g_time = 0.0;
	// Entity_Time() while a think runs: the time it was due, as GoldSrc sets gpGlobals->time
	double g_callbackTime = 0.0;
	bool g_inCallback = false;
	bool g_mapActive = false;
	// The game-class entity whose spawn function is running: what it allocates is its own
	EntityHandle g_gameSpawnOwner = INVALID_HANDLE;

	EntityHost g_host;
	const FgdDatabase* g_fgd = nullptr;
	int g_developer = 0;

	std::vector<std::string> g_precache;

	// Targets can name each other in a loop (two relays firing each other, a multi_manager
	// naming itself), which only map content decides. A chain of uses running inside each other
	// is cut off when it goes this deep (before the stack overflows) or, when several entities
	// share a name and the loop branches, after this many uses in all (before it hangs).
	constexpr int kMaxUseDepth = 64;
	constexpr int kMaxChainUses = 8192;
	int g_useDepth = 0;
	int g_chainUses = 0; // uses since the outermost one began
	bool g_useLoopReported = false; // once per chain

	// Classes whose map entities were kept without behaviour, so each is named once
	std::set<std::string> g_reportedUnknown;
	// While Entity_SpawnMapEntities runs: unknown classnames and how many of each
	std::map<std::string, int>* g_unknownDuringLoad = nullptr;

	std::string ToLower(std::string text)
	{
		for (char& c : text)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return text;
	}

	bool EqualsNoCase(const char* a, const char* b)
	{
		while (*a && *b)
		{
			if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
				return false;
			++a;
			++b;
		}
		return *a == *b;
	}

	bool EndsWithNoCase(const std::string& text, const char* suffix)
	{
		const size_t length = std::strlen(suffix);
		return text.size() >= length && EqualsNoCase(text.c_str() + text.size() - length, suffix);
	}

	float ParseFloat(const char* text, float fallback)
	{
		char* end = nullptr;
		const float value = std::strtof(text, &end);
		return (end != text && std::isfinite(value)) ? value : fallback;
	}

	// Up to three numbers ("-320 0 37"); missing ones stay as they were
	void ParseVector(const char* text, float out[3])
	{
		for (int i = 0; i < 3; ++i)
		{
			char* end = nullptr;
			const float number = std::strtof(text, &end);
			if (end == text)
			{
				return;
			}
			out[i] = std::isfinite(number) ? number : 0.0f;
			text = end;
		}
	}

	std::string FormatFloat(double value)
	{
		char text[64];
		std::snprintf(text, sizeof(text), "%g", value);
		return text;
	}

	std::string FormatVector(const float v[3])
	{
		char text[128];
		std::snprintf(text, sizeof(text), "%g %g %g", v[0], v[1], v[2]);
		return text;
	}

	struct ClassRegistry
	{
		std::map<std::string, EntitySpawnFn> engine; // by lower-case name
		std::map<std::string, EntitySpawnFunc_a> game;
	};

	// Function-local so the registrars of EntityClasses.cpp can run before this file's statics
	ClassRegistry& Registry()
	{
		static ClassRegistry registry;
		return registry;
	}

	// Classes whose angles the game code clears or ignores (they read "angle" as a move
	// direction, or do not turn); rotating them would turn their world-space vertices about
	// the map origin. Engine classes clear their own; these are the ones it does not implement.
	void ClearGenericBrushAngles(Entity& entity)
	{
		static const char* const kAnglesCleared[] = {
			"func_water", "momentary_door", "func_button", "func_conveyor", "func_plat",
			"func_platrot", "func_trackchange", "func_trackautochange", "func_rot_button",
		};
		for (const char* name : kAnglesCleared)
		{
			if (EqualsNoCase(entity.classname.c_str(), name))
			{
				entity.angles[0] = entity.angles[1] = entity.angles[2] = 0.0f;
				return;
			}
		}
		if (EqualsNoCase(entity.classname.c_str(), "func_breakable"))
		{
			entity.angles[1] = 0.0f; // kept for the direction of its gibs
		}
	}

	// A classname nothing registered: the entity keeps its keys and is drawn with its model,
	// the way GoldSrc would show it if the game gave it no behaviour of its own
	void SpawnGeneric(Entity& entity)
	{
		if (entity.modelKind == EntityModelKind::Brush)
		{
			if (entity.classname.rfind("trigger_", 0) == 0)
			{
				// Triggers are invisible in game and never block
				entity.effects |= EF_NODRAW;
				entity.solid = SOLID_NOT;
				return;
			}
			ClearGenericBrushAngles(entity);
			// Contents volumes the player moves through (swimming and climbing are not handled
			// yet), so they must not block it
			if (EqualsNoCase(entity.classname.c_str(), "func_water") || EqualsNoCase(entity.classname.c_str(), "func_ladder"))
			{
				return;
			}
			entity.solid = SOLID_BSP;
			entity.movetype = MOVETYPE_PUSH;
		}
	}

	void ReportUnknownClass(const std::string& classname)
	{
		if (g_unknownDuringLoad)
		{
			++(*g_unknownDuringLoad)[classname];
			return;
		}
		if (g_reportedUnknown.insert(ToLower(classname)).second)
		{
			Entity_Printf(0, "No class %s: kept as a plain entity with its keys", classname.c_str());
		}
	}

	void ResetFields(Entity& entity)
	{
		Entity fresh;
		fresh.index = entity.index;
		fresh.serial = entity.serial;
		fresh.used = entity.used;
		fresh.classname = entity.classname;
		fresh.keyValues = std::move(entity.keyValues);
		fresh.fgdDefaults = entity.fgdDefaults;
		fresh.fgdFirstDefault = entity.fgdFirstDefault;
		fresh.classDefaults = entity.classDefaults;
		fresh.classFirstDefault = entity.classFirstDefault;
		fresh.renderHandle = entity.renderHandle;
		fresh.renderModel = std::move(entity.renderModel);
		fresh.renderFailed = entity.renderFailed;
		entity = std::move(fresh);
	}

	// GoldSrc reads "angle" (a yaw, or -1 up and -2 down) only for entities without "angles"
	void ApplyAngleKey(Entity& entity, const char* value)
	{
		const float yaw = ParseFloat(value, 0.0f);
		entity.angles[0] = entity.angles[1] = entity.angles[2] = 0.0f;
		if (yaw == -1.0f)
			entity.angles[0] = -90.0f;
		else if (yaw == -2.0f)
			entity.angles[0] = 90.0f;
		else
			entity.angles[1] = yaw;
	}

	// Sets the common field a key names; false for keys only a class reads
	bool ApplyKey(Entity& entity, const char* key, const char* value)
	{
		auto is = [key](const char* name) { return EqualsNoCase(key, name); };
		if (is("classname"))
			entity.classname = value;
		else if (is("targetname"))
			entity.targetname = value;
		else if (is("target"))
			entity.target = value;
		else if (is("killtarget"))
			entity.killtarget = value;
		else if (is("netname"))
			entity.netname = value;
		else if (is("message"))
			entity.message = value;
		else if (is("origin"))
		{
			float origin[3] = { entity.origin[0], entity.origin[1], entity.origin[2] };
			ParseVector(value, origin);
			Entity_SetOrigin(entity, origin);
		}
		else if (is("angles"))
			ParseVector(value, entity.angles);
		else if (is("angle"))
			ApplyAngleKey(entity, value);
		else if (is("velocity"))
			ParseVector(value, entity.velocity);
		else if (is("avelocity"))
			ParseVector(value, entity.avelocity);
		else if (is("model"))
			Entity_SetModel(entity, value);
		else if (is("sequence"))
		{
			entity.sequence = std::atoi(value);
			// Asking for a sequence starts it from its first frame, also when it is the one already
			// playing: a script that repeats an action needs each pass to begin again
			++entity.sequenceStarts;
		}
		else if (is("frame"))
			entity.frame = ParseFloat(value, 0.0f);
		else if (is("framerate"))
			entity.framerate = ParseFloat(value, 1.0f);
		else if (is("skin"))
			entity.skin = std::atoi(value);
		else if (is("body"))
			entity.body = std::atoi(value);
		else if (is("scale"))
			entity.scale = ParseFloat(value, 1.0f);
		else if (is("rendermode"))
		{
			const int mode = std::atoi(value);
			entity.rendermode = (mode < kRenderNormal || mode > kRenderTransAdd) ? kRenderNormal : mode;
		}
		else if (is("renderamt"))
			entity.renderamt = std::clamp(ParseFloat(value, 0.0f), 0.0f, 255.0f);
		else if (is("rendercolor"))
		{
			ParseVector(value, entity.rendercolor);
			for (float& channel : entity.rendercolor)
				channel = std::clamp(channel, 0.0f, 255.0f);
		}
		else if (is("renderfx"))
			entity.renderfx = std::atoi(value);
		else if (is("spawnflags"))
			entity.spawnflags = static_cast<int>(std::strtoul(value, nullptr, 10));
		else if (is("solid"))
			entity.solid = std::atoi(value);
		else if (is("movetype"))
			entity.movetype = std::atoi(value);
		else if (is("effects"))
			entity.effects = static_cast<u32>(std::strtoul(value, nullptr, 10));
		else if (is("flags"))
			entity.flags = static_cast<u32>(std::strtoul(value, nullptr, 10)) & ~FL_KILLME;
		else if (is("mins") || is("maxs"))
		{
			float mins[3] = { entity.mins[0], entity.mins[1], entity.mins[2] };
			float maxs[3] = { entity.maxs[0], entity.maxs[1], entity.maxs[2] };
			ParseVector(value, is("mins") ? mins : maxs);
			Entity_SetSize(entity, mins, maxs);
		}
		else if (is("health"))
			entity.health = ParseFloat(value, 0.0f);
		else if (is("takedamage"))
			entity.takeDamage = std::atoi(value) != 0 ? 1 : 0;
		else if (is("deadflag"))
			entity.deadFlag = std::atoi(value) != 0 ? 1 : 0;
		else if (is("godmode"))
			entity.godMode = std::atoi(value) != 0 ? 1 : 0;
		else if (is("speed"))
			entity.speed = ParseFloat(value, 0.0f);
		else if (is("delay"))
			entity.delay = ParseFloat(value, 0.0f);
		else if (is("nextthink"))
			entity.nextthink = ParseFloat(value, 0.0f);
		else if (is("ltime"))
			entity.ltime = ParseFloat(value, 0.0f);
		else
			return false;
		return true;
	}

	// The map keys in order. "angle" only counts when there is no "angles", whichever comes first.
	void ApplyKeys(Entity& entity)
	{
		const bool hasAngles = Entity_FindKey(entity, "angles") != nullptr;
		for (const auto& [key, value] : entity.keyValues)
		{
			if (hasAngles && EqualsNoCase(key.c_str(), "angle"))
				continue;
			ApplyKey(entity, key.c_str(), value.c_str());
		}
	}

	// Missing keys from the class's FGD definition: its default values, the model of studio("x")
	// or sprite("x") and the size() box, as an editor would have written them into the map
	void ApplyFgdDefaults(Entity& entity)
	{
		if (!g_fgd)
		{
			return;
		}
		FgdClass fgdClass;
		if (!g_fgd->Resolve(entity.classname, fgdClass))
		{
			return;
		}
		entity.fgdFirstDefault = static_cast<int>(entity.keyValues.size());
		auto add = [&](const std::string& key, const std::string& value)
			{
				entity.keyValues.emplace_back(key, value);
				++entity.fgdDefaults;
			};
		for (const FgdKey& key : fgdClass.keys)
		{
			if (!key.hasDefault || key.defaultValue.empty() || key.name == "classname" || Entity_FindKey(entity, key.name.c_str()))
			{
				continue;
			}
			// Editors leave spawnflags out when no flag is ticked, and the game reads a missing
			// one as 0: a default-on flag the mapper switched off would come back on
			if (key.type == "flags")
			{
				continue;
			}
			// "angle" and "angles" are two spellings of one field: a default for either would
			// override (or be hidden by) the one the map has
			if ((key.name == "angle" && Entity_FindKey(entity, "angles")) || (key.name == "angles" && Entity_FindKey(entity, "angle")))
			{
				continue;
			}
			add(key.name, key.defaultValue);
		}
		if (fgdClass.type != FgdClassType::Solid && !Entity_FindKey(entity, "model"))
		{
			if (!fgdClass.model.empty())
				add("model", fgdClass.model);
			else if (!fgdClass.sprite.empty())
				add("model", fgdClass.sprite);
		}
		if (fgdClass.hasSize && fgdClass.type != FgdClassType::Solid && !Entity_FindKey(entity, "mins") && !Entity_FindKey(entity, "maxs"))
		{
			add("mins", FormatVector(fgdClass.mins));
			add("maxs", FormatVector(fgdClass.maxs));
		}
		if (g_developer > 0 && entity.fgdDefaults > 0)
		{
			Entity_Printf(0, "%s: %d keys from the FGD", entity.classname.c_str(), entity.fgdDefaults);
		}
	}

	// What the map and the FGD still leave out, from the class defaults: the model Half-Life's
	// game code sets in Spawn() and its box. After the FGD, so the order is the map's keys, the
	// FGD, then the game's entry or the built-in one.
	void ApplyClassDefaults(Entity& entity)
	{
		EntityClassDefaults defaults;
		const std::string* model = Entity_FindKey(entity, "model");
		if (!EntityDefaults_Find(entity.classname.c_str(), defaults, model ? model->c_str() : nullptr))
		{
			return;
		}
		entity.classFirstDefault = static_cast<int>(entity.keyValues.size());
		auto add = [&](const char* key, const std::string& value)
			{
				entity.keyValues.emplace_back(key, value);
				++entity.classDefaults;
			};
		if (defaults.model[0] != '\0' && !Entity_FindKey(entity, "model"))
		{
			add("model", defaults.model);
		}
		if ((defaults.flags & ENTITY_DEFAULTS_SIZE) && !Entity_FindKey(entity, "mins") && !Entity_FindKey(entity, "maxs"))
		{
			const float mins[3] = { defaults.mins.x, defaults.mins.y, defaults.mins.z };
			const float maxs[3] = { defaults.maxs.x, defaults.maxs.y, defaults.maxs.z };
			add("mins", FormatVector(mins));
			add("maxs", FormatVector(maxs));
		}
	}

	// The keys ApplyClassDefaults added go, so it can add the ones of the entry in use now
	void RemoveClassDefaults(Entity& entity)
	{
		const size_t first = static_cast<size_t>(entity.classFirstDefault);
		const size_t count = static_cast<size_t>(entity.classDefaults);
		if (count > 0 && first + count <= entity.keyValues.size())
		{
			entity.keyValues.erase(entity.keyValues.begin() + static_cast<std::ptrdiff_t>(first),
				entity.keyValues.begin() + static_cast<std::ptrdiff_t>(first + count));
		}
		entity.classDefaults = 0;
		entity.classFirstDefault = 0;
	}

	void CallSpawn(Entity& entity)
	{
		ClassRegistry& registry = Registry();
		const std::string lower = ToLower(entity.classname);
		const auto game = registry.game.find(lower);
		if (game != registry.game.end())
		{
			entity.gameClass = true;
			const EntityHandle savedOwner = g_gameSpawnOwner;
			g_gameSpawnOwner = entity.Handle();
			game->second(entity.Handle());
			g_gameSpawnOwner = savedOwner;
			return;
		}
		entity.gameClass = false;
		const auto engine = registry.engine.find(lower);
		if (engine != registry.engine.end())
		{
			engine->second(entity);
			return;
		}
		EntityClassDefaults defaults;
		if (EntityDefaults_Find(entity.classname.c_str(), defaults))
		{
			Entity_SpawnWithDefaults(entity, defaults);
			return;
		}
		SpawnGeneric(entity);
		ReportUnknownClass(entity.classname);
	}

	// Empties a slot and gives it the next serial, so handles to what was there go stale
	void ResetSlot(Entity& entity)
	{
		const u32 index = entity.index;
		u32 serial = (entity.serial + 1) & ENTITY_SERIAL_MASK;
		if (serial == 0)
		{
			serial = 1; // 0 would make the handle of entity 0 INVALID_HANDLE
		}
		entity = Entity();
		entity.index = index;
		entity.serial = serial;
		entity.freeTime = g_time;
	}

	void FreeSlot(Entity& entity)
	{
		if (g_host.releaseRender && (entity.renderHandle != 0 || !entity.renderModel.empty()))
		{
			g_host.releaseRender(entity);
		}
		ResetSlot(entity);
		while (g_count > 0 && !g_entities[g_count - 1].used)
		{
			--g_count;
		}
	}

	void RunThinkCallback(Entity& entity, double time)
	{
		const double savedTime = g_callbackTime;
		const bool savedIn = g_inCallback;
		g_callbackTime = time;
		g_inCallback = true;
		if (entity.gameThink)
			entity.gameThink(entity.Handle());
		else if (entity.think)
			entity.think(entity);
		g_callbackTime = savedTime;
		g_inCallback = savedIn;
	}

	// GoldSrc's SV_RunThink: the think runs in the tick it falls in, never before its time
	void RunThink(Entity& entity, float dt)
	{
		const double thinkTime = entity.nextthink;
		if (thinkTime <= 0.0 || thinkTime > g_time + dt)
		{
			return;
		}
		entity.nextthink = 0.0;
		RunThinkCallback(entity, (std::max)(thinkTime, g_time));
	}

	// GoldSrc's SV_Physics_Pusher: a brush mover's clock (ltime) runs only up to its next think,
	// so it stops exactly where the think wants it and an idle mover's clock stands still
	void RunPusher(Entity& entity, float dt)
	{
		const double oldLtime = entity.ltime;
		const double thinkTime = entity.nextthink;
		double moveTime = dt;
		if (thinkTime < entity.ltime + dt)
		{
			moveTime = (std::max)(thinkTime - entity.ltime, 0.0);
		}
		if (moveTime > 0.0)
		{
			float oldOrigin[3], oldAngles[3], move[3], amove[3];
			bool moved = false;
			for (int i = 0; i < 3; ++i)
			{
				oldOrigin[i] = entity.origin[i];
				oldAngles[i] = entity.angles[i];
				entity.origin[i] += static_cast<float>(entity.velocity[i] * moveTime);
				entity.angles[i] += static_cast<float>(entity.avelocity[i] * moveTime);
				move[i] = entity.origin[i] - oldOrigin[i];
				amove[i] = entity.angles[i] - oldAngles[i];
				moved = moved || entity.velocity[i] != 0.0f || entity.avelocity[i] != 0.0f;
			}
			Entity_UpdateAbsBounds(entity);
			// GoldSrc's SV_PushMove: what is in the way moves along, or the mover is blocked
			EntityHandle blocker = INVALID_HANDLE;
			if (moved && entity.solid == SOLID_BSP && g_host.pushEntities && !g_host.pushEntities(entity, move, amove, &blocker))
			{
				std::memcpy(entity.origin, oldOrigin, sizeof(oldOrigin));
				std::memcpy(entity.angles, oldAngles, sizeof(oldAngles));
				Entity_UpdateAbsBounds(entity);
				// Without a blocked callback the mover just stays until the way is clear
				Entity* other = Entity_FromHandle(blocker);
				if (entity.blocked && other && other != &entity)
					entity.blocked(entity, *other);
				return;
			}
			entity.ltime += moveTime;
		}
		if (thinkTime > oldLtime && thinkTime <= entity.ltime)
		{
			entity.nextthink = 0.0;
			RunThinkCallback(entity, g_time);
		}
	}

	// Free movers (noclip, fly): velocity and avelocity applied as they are
	void RunFreeMove(Entity& entity, float dt)
	{
		bool moved = false;
		for (int i = 0; i < 3; ++i)
		{
			if (entity.velocity[i] != 0.0f || entity.avelocity[i] != 0.0f)
				moved = true;
			entity.origin[i] += entity.velocity[i] * dt;
			entity.angles[i] += entity.avelocity[i] * dt;
		}
		if (moved)
		{
			Entity_UpdateAbsBounds(entity);
		}
	}

	struct DelayedUseData : EntityClassData
	{
		EntityHandle activator = INVALID_HANDLE;
		int useType = USE_TOGGLE;
		float value = 0.0f;
	};

	void DelayedUseThink(Entity& self)
	{
		const DelayedUseData* data = static_cast<const DelayedUseData*>(self.classData.get());
		Entity* activator = data ? Entity_FromHandle(data->activator) : nullptr;
		const int useType = data ? data->useType : USE_TOGGLE;
		const float value = data ? data->value : 0.0f;
		Entity_UseTargets(self, activator, useType, value);
		Entity_Remove(self);
	}
}

void Entity_SetHost(const EntityHost& host)
{
	g_host = host;
}

const EntityHost& Entity_GetHost()
{
	return g_host;
}

void Entity_Printf(int level, const char* format, ...)
{
	if (!g_host.print)
	{
		return;
	}
	char text[1024];
	va_list args;
	va_start(args, format);
	std::vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	g_host.print(level, text);
}

void Entity_SetFgd(const FgdDatabase* fgd)
{
	g_fgd = fgd;
}

void Entity_SetDeveloper(int level)
{
	g_developer = level;
}

// ---- Lifetime ----

void Entity_Clear()
{
	// The slots stay, each with its next serial: game.dll may still hold handles from the map
	// before, and the next map's entities in the same slots must not answer to them
	for (Entity& entity : g_entities)
	{
		if (!entity.used)
			continue;
		if (g_host.releaseRender)
		{
			g_host.releaseRender(entity);
		}
		ResetSlot(entity);
	}
	for (Entity& entity : g_entities)
	{
		entity.freeTime = 0.0; // free since before the next map: reusable at once
	}
	g_count = 0;
	g_time = 0.0;
	g_callbackTime = 0.0;
	g_inCallback = false;
	g_mapActive = false;
	g_precache.clear();
	g_reportedUnknown.clear();
}

void Entity_BeginMap(const char* worldModelPath, int brushModelCount)
{
	Entity_Clear();
	g_mapActive = true;
	g_time = 1.0;
	g_precache.push_back(std::string());
	g_precache.push_back(worldModelPath ? worldModelPath : "");
	for (int i = 1; i < brushModelCount; ++i)
	{
		g_precache.push_back("*" + std::to_string(i));
	}
}

Entity* Entity_Alloc(const char* classname)
{
	// GoldSrc's ED_Alloc: a slot freed less than half a second ago is passed over (unless it went
	// while the map was loading), so entities that come and go every tick (delayed-use helpers,
	// projectiles) spread over several slots instead of running one slot's serial round
	u32 index = 0;
	while (index < g_entities.size() &&
		(g_entities[index].used || (g_entities[index].freeTime >= 2.0 && g_time - g_entities[index].freeTime <= 0.5)))
	{
		++index;
	}
	if (index >= ENTITY_MAX)
	{
		Entity_Printf(2, "No free entity slot for %s (%u entities)", classname ? classname : "?", ENTITY_MAX);
		return nullptr;
	}
	if (index == g_entities.size())
	{
		g_entities.emplace_back();
		g_entities.back().index = index;
	}
	Entity& entity = g_entities[index];
	const u32 serial = entity.serial;
	entity = Entity();
	entity.index = index;
	entity.serial = serial;
	entity.used = true;
	entity.classname = classname ? classname : "";
	entity.spawnOwner = g_gameSpawnOwner;
	g_count = (std::max)(g_count, index + 1);
	return &entity;
}

Entity* Entity_SpawnFromKeys(const EntityKeyValues& keys)
{
	const std::string* classname = nullptr;
	for (const auto& [key, value] : keys)
	{
		if (EqualsNoCase(key.c_str(), "classname"))
		{
			classname = &value;
			break;
		}
	}
	if (!classname || classname->empty())
	{
		Entity_Printf(1, "An entity without a classname was skipped");
		return nullptr;
	}
	Entity* entity = Entity_Alloc(classname->c_str());
	if (!entity)
	{
		return nullptr;
	}
	entity->keyValues = keys;
	ApplyFgdDefaults(*entity);
	ApplyClassDefaults(*entity);
	ApplyKeys(*entity);
	CallSpawn(*entity);
	return entity;
}

size_t Entity_SpawnMapEntities(const std::vector<EntityKeyValues>& entities)
{
	std::map<std::string, int> unknown;
	g_unknownDuringLoad = &unknown;

	size_t first = 0;
	size_t spawned = 0;
	Entity* world = nullptr;
	if (!entities.empty())
	{
		const EntityKeyValues& keys = entities[0];
		const auto it = std::find_if(keys.begin(), keys.end(), [](const auto& kv) { return EqualsNoCase(kv.first.c_str(), "classname"); });
		if (it != keys.end() && EqualsNoCase(it->second.c_str(), "worldspawn"))
		{
			world = Entity_SpawnFromKeys(keys);
			first = 1;
		}
	}
	if (!world)
	{
		Entity_Printf(1, "The map's first entity is not worldspawn; using an empty one");
		world = Entity_SpawnFromKeys({ { "classname", "worldspawn" } });
	}
	if (world)
	{
		++spawned;
	}
	if (Entity_SpawnFromKeys({ { "classname", "player" } }))
	{
		++spawned;
	}
	for (size_t i = first; i < entities.size(); ++i)
	{
		if (Entity_SpawnFromKeys(entities[i]))
		{
			++spawned;
		}
	}

	g_unknownDuringLoad = nullptr;
	for (const auto& [name, count] : unknown)
	{
		if (g_reportedUnknown.insert(ToLower(name)).second)
		{
			Entity_Printf(0, "No class %s: %d %s kept with %s keys only", name.c_str(), count, count == 1 ? "entity" : "entities",
				count == 1 ? "its" : "their");
		}
	}
	// What the classes marked for removal while spawning (info_null, killed targets) goes now
	Entity_FreeRemoved();
	return spawned;
}

void Entity_Remove(Entity& entity)
{
	if (!entity.used || entity.index == ENTITY_WORLD || entity.index == ENTITY_PLAYER)
	{
		return;
	}
	entity.flags |= FL_KILLME;
	entity.nextthink = 0.0;
	entity.think = nullptr;
	entity.touch = nullptr;
	entity.use = nullptr;
	entity.blocked = nullptr;
	entity.gameThink = nullptr;
	entity.gameTouch = nullptr;
	entity.gameUse = nullptr;
	entity.gameDamaged = nullptr;
	entity.gameKilled = nullptr;
	entity.solid = SOLID_NOT;
	entity.effects |= EF_NODRAW;
}

void Entity_FreeRemoved()
{
	for (u32 i = 0; i < g_count; ++i)
	{
		Entity& entity = g_entities[i];
		if (entity.used && (entity.flags & FL_KILLME))
		{
			FreeSlot(entity);
		}
	}
}

// ---- Lookup ----

Entity* Entity_FromHandle(EntityHandle handle)
{
	const u32 index = handle & ENTITY_INDEX_MASK;
	const u32 serial = handle >> ENTITY_INDEX_BITS;
	if (handle == INVALID_HANDLE || index >= g_count)
	{
		return nullptr;
	}
	Entity& entity = g_entities[index];
	return (entity.used && entity.serial == serial) ? &entity : nullptr;
}

Entity* Entity_ByIndex(u32 index)
{
	if (index >= g_count || !g_entities[index].used)
	{
		return nullptr;
	}
	return &g_entities[index];
}

u32 Entity_Count()
{
	return g_count;
}

namespace
{
	template <typename Match>
	Entity* FindNext(Entity* after, Match match)
	{
		for (u32 i = after ? after->index + 1 : 0; i < g_count; ++i)
		{
			Entity& entity = g_entities[i];
			if (entity.used && !(entity.flags & FL_KILLME) && match(entity))
			{
				return &entity;
			}
		}
		return nullptr;
	}
}

Entity* Entity_FindByClassname(Entity* after, const char* classname)
{
	if (!classname)
		return nullptr;
	return FindNext(after, [classname](const Entity& e) { return EqualsNoCase(e.classname.c_str(), classname); });
}

Entity* Entity_FindByTargetname(Entity* after, const char* targetname)
{
	// Names compare exactly, as GoldSrc's FIND_ENTITY_BY_TARGETNAME does
	if (!targetname || !*targetname)
		return nullptr;
	return FindNext(after, [targetname](const Entity& e) { return e.targetname == targetname; });
}

Entity* Entity_FindInSphere(Entity* after, const float origin[3], float radius)
{
	if (!origin)
		return nullptr;
	// Distance to the nearest point of the entity's bounds, so large brushes are found by their
	// edge and not only their centre
	return FindNext(after, [origin, radius](const Entity& e)
		{
			float distanceSquared = 0.0f;
			for (int i = 0; i < 3; ++i)
			{
				const float low = e.origin[i] + e.mins[i];
				const float high = e.origin[i] + e.maxs[i];
				const float d = origin[i] < low ? low - origin[i] : (origin[i] > high ? origin[i] - high : 0.0f);
				distanceSquared += d * d;
			}
			return distanceSquared <= radius * radius;
		});
}

void Entity_ForEach(const std::function<void(Entity&)>& visit)
{
	for (u32 i = 0; i < g_count; ++i)
	{
		Entity& entity = g_entities[i];
		if (entity.used && !(entity.flags & FL_KILLME))
		{
			visit(entity);
		}
	}
}

// ---- Keys ----

const std::string* Entity_FindKey(const Entity& entity, const char* key)
{
	if (!key)
		return nullptr;
	for (const auto& [name, value] : entity.keyValues)
	{
		if (EqualsNoCase(name.c_str(), key))
		{
			return &value;
		}
	}
	return nullptr;
}

bool Entity_IsCommonKey(const char* key)
{
	static const char* const kCommon[] = {
		"classname", "targetname", "target", "killtarget", "netname", "message", "origin", "angles", "angle",
		"velocity", "avelocity", "model", "sequence", "frame", "framerate", "skin", "body", "scale", "rendermode",
		"renderamt", "rendercolor", "renderfx", "spawnflags", "solid", "movetype", "effects", "flags", "mins", "maxs",
		"health", "takedamage", "deadflag", "godmode", "speed", "delay", "nextthink", "ltime",
	};
	for (const char* name : kCommon)
	{
		if (EqualsNoCase(key, name))
			return true;
	}
	return false;
}

bool Entity_GetKeyValue(const Entity& entity, const char* key, std::string& outValue)
{
	if (!key)
		return false;
	auto is = [key](const char* name) { return EqualsNoCase(key, name); };
	if (is("classname")) outValue = entity.classname;
	else if (is("targetname")) outValue = entity.targetname;
	else if (is("target")) outValue = entity.target;
	else if (is("killtarget")) outValue = entity.killtarget;
	else if (is("netname")) outValue = entity.netname;
	else if (is("message")) outValue = entity.message;
	else if (is("origin")) outValue = FormatVector(entity.origin);
	else if (is("angles")) outValue = FormatVector(entity.angles);
	else if (is("velocity")) outValue = FormatVector(entity.velocity);
	else if (is("avelocity")) outValue = FormatVector(entity.avelocity);
	else if (is("model")) outValue = entity.model;
	else if (is("sequence")) outValue = std::to_string(entity.sequence);
	else if (is("frame")) outValue = FormatFloat(entity.frame);
	else if (is("framerate")) outValue = FormatFloat(entity.framerate);
	else if (is("skin")) outValue = std::to_string(entity.skin);
	else if (is("body")) outValue = std::to_string(entity.body);
	else if (is("scale")) outValue = FormatFloat(entity.scale);
	else if (is("rendermode")) outValue = std::to_string(entity.rendermode);
	else if (is("renderamt")) outValue = FormatFloat(entity.renderamt);
	else if (is("rendercolor")) outValue = FormatVector(entity.rendercolor);
	else if (is("renderfx")) outValue = std::to_string(entity.renderfx);
	else if (is("spawnflags")) outValue = std::to_string(entity.spawnflags);
	else if (is("solid")) outValue = std::to_string(entity.solid);
	else if (is("movetype")) outValue = std::to_string(entity.movetype);
	else if (is("effects")) outValue = std::to_string(entity.effects);
	else if (is("flags")) outValue = std::to_string(entity.flags);
	else if (is("mins")) outValue = FormatVector(entity.mins);
	else if (is("maxs")) outValue = FormatVector(entity.maxs);
	else if (is("absmin")) outValue = FormatVector(entity.absmin);
	else if (is("absmax")) outValue = FormatVector(entity.absmax);
	else if (is("health")) outValue = FormatFloat(entity.health);
	else if (is("takedamage")) outValue = std::to_string(entity.takeDamage);
	else if (is("deadflag")) outValue = std::to_string(entity.deadFlag);
	else if (is("godmode")) outValue = std::to_string(entity.godMode);
	else if (is("speed")) outValue = FormatFloat(entity.speed);
	else if (is("delay")) outValue = FormatFloat(entity.delay);
	else if (is("nextthink")) outValue = FormatFloat(entity.nextthink);
	else if (is("ltime")) outValue = FormatFloat(entity.ltime);
	else if (const std::string* stored = Entity_FindKey(entity, key)) outValue = *stored;
	else return false;
	return true;
}

void Entity_SetKeyValue(Entity& entity, const char* key, const char* value)
{
	if (!key || !*key)
		return;
	if (!value)
		value = "";
	bool stored = false;
	for (auto& [name, current] : entity.keyValues)
	{
		if (EqualsNoCase(name.c_str(), key))
		{
			current = value;
			stored = true;
			break;
		}
	}
	if (!stored)
	{
		entity.keyValues.emplace_back(key, value);
	}
	ApplyKey(entity, key, value);
}

float Entity_KeyFloat(const Entity& entity, const char* key, float fallback)
{
	const std::string* value = Entity_FindKey(entity, key);
	return value ? ParseFloat(value->c_str(), fallback) : fallback;
}

int Entity_KeyInt(const Entity& entity, const char* key, int fallback)
{
	const std::string* value = Entity_FindKey(entity, key);
	if (!value)
		return fallback;
	char* end = nullptr;
	const long number = std::strtol(value->c_str(), &end, 10);
	return end == value->c_str() ? fallback : static_cast<int>(number);
}

// ---- Fields ----

bool Entity_SetModel(Entity& entity, const char* model)
{
	const std::string path = model ? model : "";
	entity.model = path;
	entity.brushModel = -1;
	entity.modelIndex = 0;
	entity.modelKind = EntityModelKind::None;
	if (path.empty())
	{
		return true;
	}
	if (path[0] == '*')
	{
		char* end = nullptr;
		const long number = std::strtol(path.c_str() + 1, &end, 10);
		float mins[3] = {};
		float maxs[3] = {};
		if (end == path.c_str() + 1 || *end != '\0' || number < 0 || !g_host.brushModelBounds ||
			!g_host.brushModelBounds(static_cast<int>(number), mins, maxs))
		{
			Entity_Printf(1, "%s: the map has no brush model %s", entity.classname.c_str(), path.c_str());
			return false;
		}
		entity.brushModel = static_cast<int>(number);
		entity.modelKind = EntityModelKind::Brush;
		entity.modelIndex = Entity_PrecacheModel(path.c_str());
		Entity_SetSize(entity, mins, maxs);
		return true;
	}
	if (EndsWithNoCase(path, ".mdl"))
		entity.modelKind = EntityModelKind::Studio;
	else if (EndsWithNoCase(path, ".spr"))
		entity.modelKind = EntityModelKind::Sprite;
	else
	{
		Entity_Printf(1, "%s: model %s is not a .mdl, .spr or *N brush model", entity.classname.c_str(), path.c_str());
		return false;
	}
	entity.modelIndex = Entity_PrecacheModel(path.c_str());
	return true;
}

void Entity_SetSize(Entity& entity, const float mins[3], const float maxs[3])
{
	for (int i = 0; i < 3; ++i)
	{
		entity.mins[i] = (std::min)(mins[i], maxs[i]);
		entity.maxs[i] = (std::max)(mins[i], maxs[i]);
	}
	Entity_UpdateAbsBounds(entity);
}

void Entity_SetOrigin(Entity& entity, const float origin[3])
{
	for (int i = 0; i < 3; ++i)
	{
		entity.origin[i] = std::isfinite(origin[i]) ? origin[i] : 0.0f;
	}
	Entity_UpdateAbsBounds(entity);
}

void Entity_UpdateAbsBounds(Entity& entity)
{
	const bool rotated = entity.modelKind == EntityModelKind::Brush &&
		(entity.angles[0] != 0.0f || entity.angles[1] != 0.0f || entity.angles[2] != 0.0f);
	if (rotated)
	{
		// A turned brush fits in the sphere around its model origin, as GoldSrc's SV_LinkEdict
		float radius = 0.0f;
		for (int i = 0; i < 3; ++i)
		{
			const float extent = (std::max)(std::fabs(entity.mins[i]), std::fabs(entity.maxs[i]));
			radius += extent * extent;
		}
		radius = std::sqrt(radius);
		for (int i = 0; i < 3; ++i)
		{
			entity.absmin[i] = entity.origin[i] - radius;
			entity.absmax[i] = entity.origin[i] + radius;
		}
	}
	else
	{
		for (int i = 0; i < 3; ++i)
		{
			entity.absmin[i] = entity.origin[i] + entity.mins[i];
			entity.absmax[i] = entity.origin[i] + entity.maxs[i];
		}
	}
	// One unit more on every side, as GoldSrc does, so entities that only touch are found
	for (int i = 0; i < 3; ++i)
	{
		entity.absmin[i] -= 1.0f;
		entity.absmax[i] += 1.0f;
	}
}

int Entity_PrecacheModel(const char* path)
{
	if (!path || !*path)
		return 0;
	for (size_t i = 1; i < g_precache.size(); ++i)
	{
		if (EqualsNoCase(g_precache[i].c_str(), path))
			return static_cast<int>(i);
	}
	if (g_precache.empty())
	{
		g_precache.push_back(std::string());
	}
	g_precache.push_back(path);
	return static_cast<int>(g_precache.size() - 1);
}

const std::vector<std::string>& Entity_PrecacheList()
{
	return g_precache;
}

// ---- Logic ----

double Entity_Time()
{
	return g_inCallback ? g_callbackTime : g_time;
}

void Entity_RunFrame(float dt)
{
	if (!g_mapActive)
	{
		return;
	}
	if (!(dt > 0.0f))
	{
		dt = 0.0f;
	}
	// g_count is read every pass: entities spawned this tick also run, as in GoldSrc
	for (u32 i = 0; i < g_count; ++i)
	{
		Entity& entity = g_entities[i];
		if (!entity.used || (entity.flags & FL_KILLME))
			continue;
		switch (entity.movetype)
		{
		case MOVETYPE_PUSH:
			RunPusher(entity, dt);
			break;
		case MOVETYPE_NOCLIP:
		case MOVETYPE_FLY:
		case MOVETYPE_FLYMISSILE:
			RunFreeMove(entity, dt);
			RunThink(entity, dt);
			break;
		default:
			RunThink(entity, dt);
			break;
		}
	}
	g_time += dt;
	Entity_FreeRemoved();
}

void Entity_Use(Entity& target, Entity* activator, Entity* caller, int useType, float value)
{
	if (!target.used || (target.flags & FL_KILLME))
		return;
	if (g_useDepth >= kMaxUseDepth || g_chainUses >= kMaxChainUses)
	{
		if (!g_useLoopReported)
		{
			g_useLoopReported = true;
			Entity_Printf(1, "%s \"%s\": targets fire each other in a loop; the chain was stopped after %d uses", target.classname.c_str(),
				target.targetname.c_str(), g_chainUses);
		}
		return;
	}
	++g_useDepth;
	++g_chainUses;
	if (target.gameUse)
		target.gameUse(target.Handle(), activator ? activator->Handle() : INVALID_HANDLE, caller ? caller->Handle() : INVALID_HANDLE, useType, value);
	else if (target.use)
		target.use(target, activator, caller, useType, value);
	if (--g_useDepth == 0)
	{
		g_chainUses = 0;
		g_useLoopReported = false;
	}
}

void Entity_Touch(Entity& self, Entity& other)
{
	if (!self.used || !other.used || (self.flags & FL_KILLME) || (other.flags & FL_KILLME) || &self == &other)
		return;
	if (self.gameTouch)
		self.gameTouch(self.Handle(), other.Handle());
	else if (self.touch)
		self.touch(self, other);
}

void Entity_Impact(Entity& a, Entity& b)
{
	if (a.solid != SOLID_NOT)
		Entity_Touch(a, b);
	if (b.solid != SOLID_NOT)
		Entity_Touch(b, a);
}

bool Entity_BoxesOverlap(const float minsA[3], const float maxsA[3], const float minsB[3], const float maxsB[3])
{
	for (int i = 0; i < 3; ++i)
	{
		if (minsA[i] > maxsB[i] || maxsA[i] < minsB[i])
			return false;
	}
	return true;
}

namespace
{
	// absmin/absmax find the triggers near the toucher (with the one-unit margin of the bounds);
	// boxMins/boxMaxs are the toucher's own box, tested against the shape of a trigger brush
	bool TriggerHasBox(const Entity& trigger, const float absmin[3], const float absmax[3], const float boxMins[3], const float boxMaxs[3])
	{
		if (!Entity_BoxesOverlap(absmin, absmax, trigger.absmin, trigger.absmax))
			return false;
		// GoldSrc's SV_TouchLinks: a trigger brush's bounding box may hold a lot of empty space
		// (a ramp, a diagonal corridor), so the box must also be inside the brush
		return !(trigger.modelKind == EntityModelKind::Brush && trigger.brushModel > 0 && g_host.brushModelHasBox &&
			!g_host.brushModelHasBox(trigger.brushModel, trigger.origin, trigger.angles, boxMins, boxMaxs));
	}

	void MoverBox(const Entity& mover, float boxMins[3], float boxMaxs[3])
	{
		for (int i = 0; i < 3; ++i)
		{
			boxMins[i] = mover.origin[i] + mover.mins[i];
			boxMaxs[i] = mover.origin[i] + mover.maxs[i];
		}
	}

	void TouchTriggersInBox(const float absmin[3], const float absmax[3], const float boxMins[3], const float boxMaxs[3], Entity& toucher)
	{
		if (!toucher.used || (toucher.flags & FL_KILLME) || toucher.solid == SOLID_NOT)
			return;
		for (u32 i = 0; i < g_count; ++i)
		{
			Entity& trigger = g_entities[i];
			if (!trigger.used || (trigger.flags & FL_KILLME) || trigger.solid != SOLID_TRIGGER || &trigger == &toucher)
				continue;
			if (!TriggerHasBox(trigger, absmin, absmax, boxMins, boxMaxs))
				continue;
			Entity_Touch(trigger, toucher);
			if (!toucher.used || (toucher.flags & FL_KILLME))
				return;
		}
	}
}

void Entity_TouchTriggers(const float absmin[3], const float absmax[3], Entity& toucher)
{
	TouchTriggersInBox(absmin, absmax, absmin, absmax, toucher);
}

void Entity_TouchTriggers(Entity& mover)
{
	const float absmin[3] = { mover.absmin[0], mover.absmin[1], mover.absmin[2] };
	const float absmax[3] = { mover.absmax[0], mover.absmax[1], mover.absmax[2] };
	float boxMins[3], boxMaxs[3];
	MoverBox(mover, boxMins, boxMaxs);
	TouchTriggersInBox(absmin, absmax, boxMins, boxMaxs, mover);
}

bool Entity_IsInTrigger(const Entity& trigger, const Entity& mover)
{
	if (!trigger.used || !mover.used)
		return false;
	float boxMins[3], boxMaxs[3];
	MoverBox(mover, boxMins, boxMaxs);
	return TriggerHasBox(trigger, mover.absmin, mover.absmax, boxMins, boxMaxs);
}

void Entity_UseTargets(Entity& self, Entity* activator, int useType, float value)
{
	if (self.delay != 0.0f)
	{
		// The firing waits in a helper entity, so self may go away (a trigger_once) meanwhile
		Entity* helper = Entity_Alloc(kDelayedUseClass);
		if (!helper)
			return;
		helper->target = self.target;
		helper->killtarget = self.killtarget;
		Entity_SetOrigin(*helper, self.origin);
		auto data = std::make_unique<DelayedUseData>();
		data->activator = activator ? activator->Handle() : INVALID_HANDLE;
		data->useType = useType;
		data->value = value;
		helper->classData = std::move(data);
		helper->think = DelayedUseThink;
		helper->nextthink = Entity_Time() + self.delay;
		return;
	}

	if (!self.killtarget.empty())
	{
		const std::string killtarget = self.killtarget;
		for (Entity* victim = Entity_FindByTargetname(nullptr, killtarget.c_str()); victim; victim = Entity_FindByTargetname(victim, killtarget.c_str()))
		{
			if (g_developer > 0)
			{
				Entity_Printf(0, "%s killtarget removes %s (%s)", self.classname.c_str(), victim->targetname.c_str(), victim->classname.c_str());
			}
			Entity_Remove(*victim);
		}
	}
	if (!self.target.empty())
	{
		const std::string target = self.target;
		Entity_FireTargets(target.c_str(), activator, &self, useType, value);
	}
}

void Entity_FireTargets(const char* targetname, Entity* activator, Entity* caller, int useType, float value)
{
	if (!targetname || !*targetname)
		return;
	const std::string name = targetname; // the caller's string may belong to an entity a use removes
	for (Entity* target = Entity_FindByTargetname(nullptr, name.c_str()); target; target = Entity_FindByTargetname(target, name.c_str()))
	{
		Entity_Use(*target, activator, caller, useType, value);
	}
}

bool Entity_ShouldToggle(int useType, bool currentlyOn)
{
	if (useType != USE_TOGGLE && useType != USE_SET)
	{
		if ((currentlyOn && useType == USE_ON) || (!currentlyOn && useType == USE_OFF))
			return false;
	}
	return true;
}

void Entity_AngleVectors(const float angles[3], float forward[3], float right[3], float up[3])
{
	constexpr float kDegToRad = 3.14159265358979f / 180.0f;
	const float sy = std::sin(angles[1] * kDegToRad), cy = std::cos(angles[1] * kDegToRad);
	const float sp = std::sin(angles[0] * kDegToRad), cp = std::cos(angles[0] * kDegToRad);
	const float sr = std::sin(angles[2] * kDegToRad), cr = std::cos(angles[2] * kDegToRad);
	if (forward)
	{
		forward[0] = cp * cy;
		forward[1] = cp * sy;
		forward[2] = -sp;
	}
	if (right)
	{
		right[0] = -sr * sp * cy + cr * sy;
		right[1] = -sr * sp * sy - cr * cy;
		right[2] = -sr * cp;
	}
	if (up)
	{
		up[0] = cr * sp * cy + sr * sy;
		up[1] = cr * sp * sy - sr * cy;
		up[2] = cr * cp;
	}
}

// ---- Collision ----

void Entity_ForEachSolid(const std::function<void(const EntitySolidBrush&)>& visit)
{
	for (u32 i = 0; i < g_count; ++i)
	{
		const Entity& entity = g_entities[i];
		if (!entity.used || (entity.flags & FL_KILLME) || entity.solid != SOLID_BSP || entity.brushModel <= 0)
			continue;
		EntitySolidBrush brush;
		brush.handle = entity.Handle();
		brush.brushModel = entity.brushModel;
		std::memcpy(brush.origin, entity.origin, sizeof(brush.origin));
		std::memcpy(brush.angles, entity.angles, sizeof(brush.angles));
		std::memcpy(brush.absmin, entity.absmin, sizeof(brush.absmin));
		std::memcpy(brush.absmax, entity.absmax, sizeof(brush.absmax));
		visit(brush);
	}
}

void Entity_GetSolidBrushes(std::vector<EntitySolidBrush>& outBrushes)
{
	outBrushes.clear();
	Entity_ForEachSolid([&outBrushes](const EntitySolidBrush& brush) { outBrushes.push_back(brush); });
}

// ---- Classes ----

EntityClassRegistrar::EntityClassRegistrar(const char* classname, EntitySpawnFn spawn)
{
	Registry().engine[ToLower(classname)] = spawn;
}

bool Entity_RegisterGameClass(const char* classname, EntitySpawnFunc_a spawn)
{
	if (!classname || !*classname || !spawn)
		return false;
	Registry().game[ToLower(classname)] = spawn;
	return true;
}

bool Entity_HasClass(const char* classname)
{
	if (!classname)
		return false;
	const std::string lower = ToLower(classname);
	const ClassRegistry& registry = Registry();
	EntityClassDefaults defaults;
	return registry.game.count(lower) != 0 || registry.engine.count(lower) != 0 || EntityDefaults_Find(classname, defaults);
}

bool Entity_HasEngineClass(const char* classname)
{
	return classname && Registry().engine.count(ToLower(classname)) != 0;
}

bool Entity_IsGameClass(const char* classname)
{
	return classname && Registry().game.count(ToLower(classname)) != 0;
}

void Entity_ForEachClass(const std::function<void(const std::string& name, bool game)>& visit)
{
	const ClassRegistry& registry = Registry();
	std::map<std::string, bool> names;
	for (const auto& [name, spawn] : registry.engine)
		names[name] = false;
	for (const auto& [name, spawn] : registry.game)
		names[name] = true;
	for (const auto& [name, game] : names)
		visit(name, game);
}

namespace
{
	// What the game gave for driving its monsters from scripts; its functions go with its dll
	const ScriptActorOps* g_scriptActorOps = nullptr;
}

void Entity_SetScriptActorOps(const ScriptActorOps* ops)
{
	g_scriptActorOps = ops;
}

const ScriptActorOps* Entity_GetScriptActorOps()
{
	return g_scriptActorOps;
}

void Entity_GameUnloading()
{
	g_scriptActorOps = nullptr;
	Registry().game.clear();
	EntityDefaults_ClearGame();
	for (u32 i = 0; i < g_count; ++i)
	{
		Entity& entity = g_entities[i];
		entity.gameThink = nullptr;
		entity.gameTouch = nullptr;
		entity.gameUse = nullptr;
		entity.gameDamaged = nullptr;
		entity.gameKilled = nullptr;
		if (entity.gameClass)
		{
			// Nothing thinks for it until the new game.dll spawns it again
			entity.nextthink = 0.0;
		}
	}
}

void Entity_GameLoaded()
{
	if (!g_mapActive)
		return;
	const u32 count = g_count;
	// What the old game's spawn functions made goes, since spawning their entities again makes
	// it again: the children of every game-class entity that is spawned again, their children
	// and so on. A child can sit in a lower slot than its owner, so this repeats until nothing changes.
	std::vector<bool> replaced(count, false); // spawned again, or a child that goes
	for (u32 i = 0; i < count; ++i)
	{
		const Entity& entity = g_entities[i];
		replaced[i] = entity.used && !(entity.flags & FL_KILLME) && entity.gameClass;
	}
	for (bool changed = true; changed;)
	{
		changed = false;
		for (u32 i = 0; i < count; ++i)
		{
			Entity& entity = g_entities[i];
			if (!entity.used || (entity.flags & FL_KILLME) || entity.spawnOwner == INVALID_HANDLE)
				continue;
			const Entity* owner = Entity_FromHandle(entity.spawnOwner);
			if (owner && owner->index < count && replaced[owner->index])
			{
				Entity_Remove(entity);
				replaced[i] = true;
				changed = changed || (entity.flags & FL_KILLME) != 0; // the world and the player stay
			}
		}
	}
	// Only what was there before the reload, by handle: what the spawns below make is new and
	// already spawned, even when it lands in a slot below the last one listed here. Entities the
	// engine spawned from class defaults come too: the new game.dll may give their class another
	// model, box or animation, or none at all.
	std::vector<EntityHandle> respawn;
	EntityClassDefaults defaults;
	for (u32 i = 0; i < count; ++i)
	{
		const Entity& entity = g_entities[i];
		if (!entity.used || (entity.flags & FL_KILLME))
			continue;
		const bool fromDefaults = !Entity_HasEngineClass(entity.classname.c_str()) &&
			(entity.classDefaults > 0 || Entity_SpawnedWithDefaults(entity) || EntityDefaults_Find(entity.classname.c_str(), defaults));
		if (entity.gameClass || fromDefaults)
			respawn.push_back(entity.Handle());
	}
	for (const EntityHandle handle : respawn)
	{
		Entity* entity = Entity_FromHandle(handle);
		if (!entity || (entity->flags & FL_KILLME))
			continue;
		// From the keys again: the old game's state went with its dll, and so did its class
		// defaults, whose model and box keys are replaced by the ones in use now
		ResetFields(*entity);
		RemoveClassDefaults(*entity);
		ApplyClassDefaults(*entity);
		ApplyKeys(*entity);
		CallSpawn(*entity);
	}
	Entity_FreeRemoved();
}
