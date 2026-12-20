// Small entities maps use to set scripts and monsters going: trigger_auto (fires its targets once,
// just after the map starts), monstermaker (makes monsters of a class while it is on), and the
// info_node points scripts can walk to. They hold no rules of their own beyond what docs/entities.md
// lists.

#include "Entity.h"
#include "EntityDefaults.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
	constexpr int SF_AUTO_REMOVE_ON_FIRE = 1;
	constexpr int SF_MAKER_START_ON = 1;
	constexpr int SF_MAKER_CYCLIC = 4;
	constexpr int SF_MAKER_NO_SPACE_CHECK = 16;

	// Entities of a map spawn in file order, so a trigger_auto that fired the moment it spawned
	// would reach only the entities before it. This much later, all of them exist.
	constexpr double kAutoFireDelay = 0.1;
	// A maker that cannot make one right now (too many alive, the spot is taken) looks again this often
	constexpr double kMakerRetrySeconds = 0.5;
	// Two monsters from one maker are never made closer together than a tick, whatever the interval
	constexpr double kMakerShortestInterval = 0.1;
	constexpr int kMakerDefaultLiveChildren = 5;
	constexpr float kMakerDefaultMins[3] = { -16.0f, -16.0f, 0.0f };
	constexpr float kMakerDefaultMaxs[3] = { 16.0f, 16.0f, 72.0f };

	void SpawnMarker(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
	}

	// ---- trigger_auto ----

	struct AutoData : EntityClassData
	{
		int useType = USE_TOGGLE;
	};

	void AutoThink(Entity& self)
	{
		const AutoData* data = static_cast<const AutoData*>(self.classData.get());
		self.nextthink = 0.0;
		Entity_UseTargets(self, nullptr, data ? data->useType : USE_TOGGLE, 0.0f);
		if (self.spawnflags & SF_AUTO_REMOVE_ON_FIRE)
			Entity_Remove(self);
	}

	void SpawnTriggerAuto(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		auto data = std::make_unique<AutoData>();
		// "triggerstate": 0 off, 1 on, 2 toggle (the default), as a trigger_relay
		switch (Entity_KeyInt(self, "triggerstate", 2))
		{
		case 0: data->useType = USE_OFF; break;
		case 1: data->useType = USE_ON; break;
		default: data->useType = USE_TOGGLE; break;
		}
		self.classData = std::move(data);
		self.think = AutoThink;
		self.nextthink = Entity_Time() + kAutoFireDelay;
	}

	// ---- monstermaker ----

	struct MakerData : EntityClassData
	{
		std::string monsterClass;
		std::string childName;
		int maxLive = kMakerDefaultLiveChildren;
		int remaining = 1;       // monsters still to make; -1 without end
		double interval = 0.0;
		bool on = false;
		bool cyclic = false;
		bool checkSpace = true;
		std::vector<EntityHandle> children;
		EntityKeyValues childKeys; // "child_<key>" of the maker, given to every monster as "<key>"
		int made = 0;
	};

	int LiveChildren(MakerData& data)
	{
		int live = 0;
		for (auto it = data.children.begin(); it != data.children.end();)
		{
			const Entity* child = Entity_FromHandle(*it);
			if (!child || child->IsRemoved())
			{
				it = data.children.erase(it);
				continue;
			}
			// A dead monster still stands there for a while, but no longer counts towards the limit
			if (!child->deadFlag)
				++live;
			++it;
		}
		return live;
	}

	// Whether a monster of the class fits where the maker stands
	bool SpotIsFree(const Entity& self, const MakerData& data)
	{
		const EntityHost& host = Entity_GetHost();
		if (!host.traceBox || !data.checkSpace)
			return true;
		float mins[3] = { kMakerDefaultMins[0], kMakerDefaultMins[1], kMakerDefaultMins[2] };
		float maxs[3] = { kMakerDefaultMaxs[0], kMakerDefaultMaxs[1], kMakerDefaultMaxs[2] };
		EntityClassDefaults defaults = {};
		if (EntityDefaults_Find(data.monsterClass.c_str(), defaults) && (defaults.flags & ENTITY_DEFAULTS_SIZE))
		{
			mins[0] = defaults.mins.x;
			mins[1] = defaults.mins.y;
			mins[2] = defaults.mins.z;
			maxs[0] = defaults.maxs.x;
			maxs[1] = defaults.maxs.y;
			maxs[2] = defaults.maxs.z;
		}
		EntityTrace trace;
		host.traceBox(self.origin, self.origin, mins, maxs, trace);
		return !trace.allSolid && !trace.startSolid;
	}

	// Makes one monster if the limits and the spot allow it; true when it did
	bool MakeMonster(Entity& self, MakerData& data)
	{
		if (data.remaining == 0 || LiveChildren(data) >= data.maxLive || !SpotIsFree(self, data))
			return false;
		char origin[96];
		std::snprintf(origin, sizeof(origin), "%g %g %g", self.origin[0], self.origin[1], self.origin[2]);
		char angles[96];
		std::snprintf(angles, sizeof(angles), "%g %g %g", self.angles[0], self.angles[1], self.angles[2]);
		EntityKeyValues keys = { { "classname", data.monsterClass }, { "origin", origin }, { "angles", angles } };
		if (!data.childName.empty())
			keys.emplace_back("targetname", data.childName);
		for (const auto& key : data.childKeys)
			keys.push_back(key);
		Entity* child = Entity_SpawnFromKeys(keys);
		if (!child || child->IsRemoved())
			return false;
		data.children.push_back(child->Handle());
		++data.made;
		if (data.remaining > 0)
			--data.remaining;
		// What the map wants to happen with every new monster
		Entity_UseTargets(self, child, USE_TOGGLE, 0.0f);
		return true;
	}

	void MakerThink(Entity& self)
	{
		MakerData* data = static_cast<MakerData*>(self.classData.get());
		self.nextthink = 0.0;
		if (!data->on)
			return;
		if (MakeMonster(self, *data))
		{
			if (data->remaining == 0)
			{
				// Everything it was asked to make exists now
				Entity_Remove(self);
				return;
			}
			self.nextthink = Entity_Time() + (std::max)(data->interval, kMakerShortestInterval);
			return;
		}
		if (data->remaining == 0)
		{
			Entity_Remove(self);
			return;
		}
		self.nextthink = Entity_Time() + kMakerRetrySeconds;
	}

	void UseMaker(Entity& self, Entity*, Entity*, int useType, float)
	{
		MakerData* data = static_cast<MakerData*>(self.classData.get());
		if (data->cyclic)
		{
			// One monster for each use, as long as it may
			if (MakeMonster(self, *data) && data->remaining == 0)
				Entity_Remove(self);
			return;
		}
		if (!Entity_ShouldToggle(useType, data->on))
			return;
		data->on = !data->on;
		self.nextthink = data->on ? Entity_Time() : 0.0;
	}

	void SpawnMonsterMaker(Entity& self)
	{
		auto data = std::make_unique<MakerData>();
		const std::string* type = Entity_FindKey(self, "monstertype");
		data->monsterClass = type ? *type : std::string();
		const std::string* name = Entity_FindKey(self, "child_name");
		data->childName = name ? *name : std::string();
		data->maxLive = (std::max)(1, Entity_KeyInt(self, "m_imaxlivechildren", kMakerDefaultLiveChildren));
		data->remaining = Entity_KeyInt(self, "m_cNumMonsters", 1);
		if (data->remaining < -1)
			data->remaining = -1;
		data->interval = (std::max)(0.0f, Entity_KeyFloat(self, "spawn_interval", 0.0f));
		data->cyclic = (self.spawnflags & SF_MAKER_CYCLIC) != 0;
		data->checkSpace = (self.spawnflags & SF_MAKER_NO_SPACE_CHECK) == 0;
		for (const auto& key : self.keyValues)
		{
			if (key.first.size() > 6 && key.first.compare(0, 6, "child_") == 0 && key.first != "child_name")
				data->childKeys.emplace_back(key.first.substr(6), key.second);
		}
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		self.use = UseMaker;
		self.think = MakerThink;
		if (data->monsterClass.empty())
		{
			Entity_Printf(1, "monstermaker \"%s\" has no monstertype", self.targetname.c_str());
			self.use = nullptr;
		}
		else if ((self.spawnflags & SF_MAKER_START_ON) && !data->cyclic)
		{
			data->on = true;
			self.nextthink = Entity_Time() + kAutoFireDelay;
		}
		self.classData = std::move(data);
	}
}

LINK_ENTITY_TO_CLASS(trigger_auto, SpawnTriggerAuto);
LINK_ENTITY_TO_CLASS(monstermaker, SpawnMonsterMaker);
LINK_ENTITY_TO_CLASS(info_node, SpawnMarker);
LINK_ENTITY_TO_CLASS(info_node_air, SpawnMarker);
