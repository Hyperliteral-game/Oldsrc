// The engine's own entity classes: what GoldSrc's game DLL does for the classes every map uses
// (spawn points, lights, walls, triggers, level changes, relays, doors, sprites, cyclers).
// game.dll can replace any of them by registering a class of the same name.

#include "Entity.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{
	// Player hull (GoldSrc's VEC_HULL_MIN/MAX): also the box triggers are touched with
	constexpr float kPlayerMins[3] = { -16.0f, -16.0f, -36.0f };
	constexpr float kPlayerMaxs[3] = { 16.0f, 16.0f, 36.0f };
	// GoldSrc's cycler box
	constexpr float kCyclerMins[3] = { -16.0f, -16.0f, 0.0f };
	constexpr float kCyclerMaxs[3] = { 16.0f, 16.0f, 72.0f };

	constexpr int kFirstSwitchableStyle = 32;
	constexpr int kMaxLightStyles = 64;

	// spawnflags
	constexpr int SF_LIGHT_START_OFF = 1;
	constexpr int SF_WALL_START_OFF = 1;
	constexpr int SF_TRIGGER_ALLOWMONSTERS = 1;
	constexpr int SF_TRIGGER_NOCLIENTS = 2;
	constexpr int SF_RELAY_FIREONCE = 1;
	constexpr int SF_MULTIMAN_THREAD = 1;
	constexpr int SF_DOOR_START_OPEN = 1;
	constexpr int SF_DOOR_NO_AUTO_RETURN = 32;
	constexpr int SF_DOOR_USE_ONLY = 256;
	constexpr int SF_SPRITE_STARTON = 1;
	constexpr int SF_SPRITE_ONCE = 2;
	constexpr int SF_MODEL_START_OFF = 1;
	constexpr int SF_CHANGELEVEL_USEONLY = 2;

	// Sprites and cyclers animate in steps of this, as GoldSrc's AnimateThink
	constexpr double kAnimateInterval = 0.1;

	void ClearAngles(Entity& self)
	{
		self.angles[0] = self.angles[1] = self.angles[2] = 0.0f;
	}

	// GoldSrc's SetMovedir: the move direction of doors and triggers comes from their angles,
	// which are then cleared so the brush is not drawn turned
	void TakeMoveDirection(Entity& self, float outDirection[3])
	{
		Entity_AngleVectors(self.angles, outDirection, nullptr, nullptr);
		ClearAngles(self);
		Entity_UpdateAbsBounds(self);
	}

	bool IsOn(const Entity& self)
	{
		return (self.effects & EF_NODRAW) == 0;
	}

	void SetVisible(Entity& self, bool visible)
	{
		if (visible)
			self.effects &= ~EF_NODRAW;
		else
			self.effects |= EF_NODRAW;
	}

	// ---- worldspawn, player, info_* ----

	void SpawnWorld(Entity& self)
	{
		self.solid = SOLID_BSP;
		self.movetype = MOVETYPE_PUSH;
		self.flags |= FL_WORLDBRUSH;
		self.modelKind = EntityModelKind::Brush;
		self.brushModel = 0;
		self.modelIndex = 1;
		float mins[3] = {}, maxs[3] = {};
		if (Entity_GetHost().brushModelBounds && Entity_GetHost().brushModelBounds(0, mins, maxs))
		{
			Entity_SetSize(self, mins, maxs);
		}
	}

	// Moved by the player module (Player.cpp through EntityWorld_MovePlayer), not by the entity tick
	void SpawnPlayer(Entity& self)
	{
		self.flags |= FL_CLIENT;
		self.solid = SOLID_SLIDEBOX;
		self.movetype = MOVETYPE_WALK;
		self.health = 100.0f;
		self.takeDamage = 1;
		self.effects |= EF_NODRAW;
		Entity_SetSize(self, kPlayerMins, kPlayerMaxs);
	}

	void SpawnPoint(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
	}

	void SpawnInfoNull(Entity& self)
	{
		// Only a direction for spotlights to aim at while compiling
		Entity_Remove(self);
	}

	// ---- Lights ----

	void ApplyLightState(Entity& self, bool on)
	{
		const int style = Entity_KeyInt(self, "style", 0);
		if (style < kFirstSwitchableStyle || style >= kMaxLightStyles || !Entity_GetHost().setLightStyle)
			return;
		const std::string* pattern = Entity_FindKey(self, "pattern");
		if (!on)
			Entity_GetHost().setLightStyle(style, "a");
		else if (pattern && !pattern->empty())
			Entity_GetHost().setLightStyle(style, pattern->c_str());
		else
			Entity_GetHost().setLightStyle(style, "m");
	}

	void UseLight(Entity& self, Entity*, Entity*, int useType, float)
	{
		const bool on = (self.spawnflags & SF_LIGHT_START_OFF) == 0;
		if (!Entity_ShouldToggle(useType, on))
			return;
		if (on)
			self.spawnflags |= SF_LIGHT_START_OFF;
		else
			self.spawnflags &= ~SF_LIGHT_START_OFF;
		ApplyLightState(self, !on);
	}

	// A light with a style of 32 or more can be switched: it sets that style to its "pattern"
	// (or "m"), or to "a" while it is off
	void SpawnLight(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		ApplyLightState(self, (self.spawnflags & SF_LIGHT_START_OFF) == 0);
		self.use = UseLight;
	}

	// The sun: its colour and direction go to the sky light (GoldSrc's sv_skycolor and sv_skyvec)
	void SpawnLightEnvironment(Entity& self)
	{
		SpawnLight(self);
		float light[4] = { 255.0f, 255.0f, 255.0f, 255.0f };
		if (const std::string* value = Entity_FindKey(self, "_light"))
		{
			const char* text = value->c_str();
			for (int i = 0; i < 4; ++i)
			{
				char* end = nullptr;
				const float number = std::strtof(text, &end);
				if (end == text)
					break;
				light[i] = number;
				text = end;
			}
		}
		const float brightness = light[3] / 255.0f;
		const float color[3] = { light[0] * brightness, light[1] * brightness, light[2] * brightness };
		float angles[3] = { self.angles[0], self.angles[1], self.angles[2] };
		if (Entity_FindKey(self, "pitch"))
		{
			angles[0] = Entity_KeyFloat(self, "pitch", 0.0f);
		}
		// GoldSrc aims with the pitch negated (UTIL_MakeAimVectors): a pitch of -90 shines down
		angles[0] = -angles[0];
		float direction[3];
		Entity_AngleVectors(angles, direction, nullptr, nullptr);
		if (Entity_GetHost().setSkyLight)
			Entity_GetHost().setSkyLight(color, direction);
	}

	// ---- Walls ----

	void UseWall(Entity& self, Entity*, Entity*, int useType, float)
	{
		// Switches between the two frame sets of animated textures (+0.. and +a..)
		if (Entity_ShouldToggle(useType, self.frame != 0.0f))
			self.frame = self.frame != 0.0f ? 0.0f : 1.0f;
	}

	void SpawnWall(Entity& self)
	{
		ClearAngles(self);
		self.solid = SOLID_BSP;
		self.movetype = MOVETYPE_PUSH;
		self.flags |= FL_WORLDBRUSH;
		Entity_UpdateAbsBounds(self);
		self.use = UseWall;
	}

	void SpawnIllusionary(Entity& self)
	{
		ClearAngles(self);
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		Entity_UpdateAbsBounds(self);
	}

	void SetWallToggleOn(Entity& self, bool on)
	{
		self.solid = on ? SOLID_BSP : SOLID_NOT;
		SetVisible(self, on);
	}

	void UseWallToggle(Entity& self, Entity*, Entity*, int useType, float)
	{
		const bool on = IsOn(self);
		if (Entity_ShouldToggle(useType, on))
			SetWallToggleOn(self, !on);
	}

	void SpawnWallToggle(Entity& self)
	{
		SpawnWall(self);
		self.use = UseWallToggle;
		SetWallToggleOn(self, (self.spawnflags & SF_WALL_START_OFF) == 0);
	}

	// ---- Triggers ----

	struct TriggerData : EntityClassData
	{
		float wait = 0.2f; // -1: fires once
	};

	void SetTriggerEnabled(Entity& self, bool enabled)
	{
		self.solid = enabled ? SOLID_TRIGGER : SOLID_NOT;
	}

	void TriggerWaitOver(Entity& self)
	{
		// Touchable again; nextthink being in the past is what lets the next touch through
		self.think = nullptr;
	}

	void RemoveSelfThink(Entity& self)
	{
		Entity_Remove(self);
	}

	// GoldSrc's ActivateMultiTrigger
	void ActivateTrigger(Entity& self, Entity& activator)
	{
		if (self.nextthink > Entity_Time())
			return; // still waiting to be reset
		if (!self.message.empty() && (activator.flags & FL_CLIENT))
		{
			Entity_Printf(0, "%s", self.message.c_str());
		}
		Entity_UseTargets(self, &activator, USE_TOGGLE, 0.0f);
		const TriggerData* data = static_cast<const TriggerData*>(self.classData.get());
		const float wait = data ? data->wait : -1.0f;
		if (wait > 0.0f)
		{
			self.think = TriggerWaitOver;
			self.nextthink = Entity_Time() + wait;
		}
		else
		{
			// Fired for good: removed a moment later, once the touch that fired it is over
			self.touch = nullptr;
			self.think = RemoveSelfThink;
			self.nextthink = Entity_Time() + 0.1;
		}
	}

	void TouchTrigger(Entity& self, Entity& other)
	{
		const bool client = (other.flags & FL_CLIENT) != 0;
		const bool monster = (other.flags & FL_MONSTER) != 0;
		if ((client && !(self.spawnflags & SF_TRIGGER_NOCLIENTS)) || (monster && (self.spawnflags & SF_TRIGGER_ALLOWMONSTERS)))
		{
			ActivateTrigger(self, other);
		}
	}

	// GoldSrc's ToggleUse: a named trigger switched off by a use cannot be touched until used again
	void UseTrigger(Entity& self, Entity*, Entity*, int useType, float)
	{
		const bool enabled = self.solid == SOLID_TRIGGER;
		if (Entity_ShouldToggle(useType, enabled))
			SetTriggerEnabled(self, !enabled);
	}

	// GoldSrc's InitTrigger: an invisible volume, the brush model's or the "mins"/"maxs" keys'
	// box around a point entity
	void InitTrigger(Entity& self, float wait)
	{
		ClearAngles(self);
		self.movetype = MOVETYPE_NONE;
		self.effects |= EF_NODRAW;
		SetTriggerEnabled(self, true);
		Entity_UpdateAbsBounds(self);
		auto data = std::make_unique<TriggerData>();
		data->wait = wait;
		self.classData = std::move(data);
		self.touch = TouchTrigger;
		self.use = UseTrigger;
	}

	void SpawnTriggerOnce(Entity& self)
	{
		InitTrigger(self, -1.0f);
	}

	void SpawnTriggerMultiple(Entity& self)
	{
		float wait = Entity_KeyFloat(self, "wait", 0.2f);
		if (wait == 0.0f)
			wait = 0.2f;
		InitTrigger(self, wait);
	}

	// ---- Level changes ----

	// How often a trigger_changelevel the player arrived in looks whether the player has left it
	constexpr double kChangeLevelLeaveCheck = 0.1;

	struct ChangeLevelData : EntityClassData
	{
		std::string map;
		std::string landmark;
		std::string changeTarget;
		float changeDelay = 0.0f;
		// A touch only counts once the player has been seen outside the volume. A player who
		// arrives inside one (a landmark offset that lands in the way back, a changelevel typed
		// while standing in it, a spawn point inside one) would otherwise be sent straight back.
		// GoldSrc relies on the mapper placing the way back just outside the arrival spot.
		bool armed = false;
		double firedAt = -1.0;
	};

	// Runs from the first tick of the map, when the player stands where it arrived: arms the
	// trigger once the player is not in it
	void ChangeLevelArmThink(Entity& self)
	{
		ChangeLevelData* data = static_cast<ChangeLevelData*>(self.classData.get());
		const Entity* player = Entity_ByIndex(ENTITY_PLAYER);
		if (data && player && !player->IsRemoved() && Entity_IsInTrigger(self, *player))
		{
			self.nextthink = Entity_Time() + kChangeLevelLeaveCheck;
			return;
		}
		if (data)
			data->armed = true;
		self.think = nullptr;
	}

	// GoldSrc's ChangeLevelNow, minus the transition volume: only the player goes to the new map
	void ChangeLevelNow(Entity& self, Entity* activator)
	{
		ChangeLevelData* data = static_cast<ChangeLevelData*>(self.classData.get());
		if (!data)
			return;
		// Touched again in the same tick (several commands per tick): one request is enough
		if (data->firedAt == Entity_Time())
			return;
		if (data->map.empty())
		{
			Entity_Printf(1, "trigger_changelevel without a map; ignored");
			return;
		}
		data->firedAt = Entity_Time();
		if (self.touch)
		{
			// Should the change fail (a missing map), the player has to step out and in again
			// rather than asking for it on every tick
			data->armed = false;
			self.think = ChangeLevelArmThink;
			self.nextthink = Entity_Time() + kChangeLevelLeaveCheck;
		}
		Entity_UseTargets(self, activator, USE_TOGGLE, 0.0f);
		if (Entity_GetHost().changeLevel)
			Entity_GetHost().changeLevel(data->map.c_str(), data->landmark.c_str(), data->changeTarget.c_str(), data->changeDelay);
	}

	void TouchChangeLevel(Entity& self, Entity& other)
	{
		const ChangeLevelData* data = static_cast<const ChangeLevelData*>(self.classData.get());
		if (!(other.flags & FL_CLIENT) || !data || !data->armed)
			return;
		ChangeLevelNow(self, &other);
	}

	void UseChangeLevel(Entity& self, Entity* activator, Entity*, int, float)
	{
		ChangeLevelNow(self, activator);
	}

	void SpawnChangeLevel(Entity& self)
	{
		auto data = std::make_unique<ChangeLevelData>();
		if (const std::string* map = Entity_FindKey(self, "map"))
			data->map = *map;
		if (const std::string* landmark = Entity_FindKey(self, "landmark"))
			data->landmark = *landmark;
		if (const std::string* changeTarget = Entity_FindKey(self, "changetarget"))
			data->changeTarget = *changeTarget;
		data->changeDelay = Entity_KeyFloat(self, "changedelay", 0.0f);
		if (data->map.empty())
			Entity_Printf(1, "a trigger_changelevel doesn't have a map");
		else if (data->landmark.empty())
			Entity_Printf(1, "trigger_changelevel to %s doesn't have a landmark", data->map.c_str());

		InitTrigger(self, -1.0f);
		self.classData = std::move(data);
		// GoldSrc only lets a named trigger_changelevel be used. It is never toggled on and off.
		self.use = self.targetname.empty() ? nullptr : UseChangeLevel;
		if (self.spawnflags & SF_CHANGELEVEL_USEONLY)
		{
			self.touch = nullptr;
			return;
		}
		self.touch = TouchChangeLevel;
		self.think = ChangeLevelArmThink;
		self.nextthink = Entity_Time();
	}

	// GoldSrc's CFireAndDie: made on the new map after a level change, fires its target ("delay"
	// later, through Entity_UseTargets) and goes away
	void FireAndDieThink(Entity& self)
	{
		Entity_UseTargets(self, &self, USE_TOGGLE, 0.0f);
		Entity_Remove(self);
	}

	void SpawnFireAndDie(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		self.think = FireAndDieThink;
		// The first tick of the map, so every entity spawned and the player has arrived
		self.nextthink = Entity_Time();
	}

	// ---- trigger_relay ----

	struct RelayData : EntityClassData
	{
		int useType = USE_TOGGLE;
	};

	void UseRelay(Entity& self, Entity* activator, Entity*, int, float)
	{
		const RelayData* data = static_cast<const RelayData*>(self.classData.get());
		Entity_UseTargets(self, activator, data ? data->useType : USE_TOGGLE, 0.0f);
		if (self.spawnflags & SF_RELAY_FIREONCE)
			Entity_Remove(self);
	}

	void SpawnRelay(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		auto data = std::make_unique<RelayData>();
		// "triggerstate": 0 off, 1 on, 2 toggle (the default)
		switch (Entity_KeyInt(self, "triggerstate", 2))
		{
		case 0: data->useType = USE_OFF; break;
		case 1: data->useType = USE_ON; break;
		default: data->useType = USE_TOGGLE; break;
		}
		self.classData = std::move(data);
		self.use = UseRelay;
	}

	// ---- multi_manager ----

	struct MultiManagerData : EntityClassData
	{
		std::vector<std::pair<std::string, float>> targets; // sorted by delay
		size_t next = 0;
		double startTime = 0.0;
		EntityHandle activator = INVALID_HANDLE;
		bool running = false;
		bool clone = false; // made for a second run while the first was going, removed when done
	};

	void MultiManagerThink(Entity& self)
	{
		MultiManagerData* data = static_cast<MultiManagerData*>(self.classData.get());
		if (!data)
			return;
		const double time = Entity_Time();
		while (data->next < data->targets.size() && data->startTime + data->targets[data->next].second <= time)
		{
			const std::string name = data->targets[data->next].first;
			++data->next;
			Entity_FireTargets(name.c_str(), Entity_FromHandle(data->activator), &self, USE_TOGGLE, 0.0f);
		}
		if (data->next < data->targets.size())
		{
			self.nextthink = data->startTime + data->targets[data->next].second;
			return;
		}
		data->running = false;
		if (data->clone)
			Entity_Remove(self);
	}

	void StartMultiManager(Entity& self, Entity* activator)
	{
		MultiManagerData* data = static_cast<MultiManagerData*>(self.classData.get());
		data->running = true;
		data->next = 0;
		data->startTime = Entity_Time();
		data->activator = activator ? activator->Handle() : INVALID_HANDLE;
		self.think = MultiManagerThink;
		self.nextthink = data->startTime;
		// The targets due at once fire inside the use, as GoldSrc's first think does in the same frame
		MultiManagerThink(self);
	}

	void UseMultiManager(Entity& self, Entity* activator, Entity*, int, float)
	{
		MultiManagerData* data = static_cast<MultiManagerData*>(self.classData.get());
		if (!data)
			return;
		if (data->running)
		{
			if (!(self.spawnflags & SF_MULTIMAN_THREAD))
				return; // GoldSrc ignores a use while the targets are still being fired
			// Multithreaded: a copy fires the sequence again alongside the first
			Entity* clone = Entity_Alloc(self.classname.c_str());
			if (!clone)
				return;
			clone->spawnflags = self.spawnflags;
			Entity_SetOrigin(*clone, self.origin);
			auto cloneData = std::make_unique<MultiManagerData>();
			cloneData->targets = data->targets;
			cloneData->clone = true;
			clone->classData = std::move(cloneData);
			StartMultiManager(*clone, activator);
			return;
		}
		StartMultiManager(self, activator);
	}

	// Every key that is not one of the entity's own is a target, its value the delay in seconds.
	// Editors write a target used twice as "name#1", "name#2", since keys must be unique.
	void SpawnMultiManager(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		auto data = std::make_unique<MultiManagerData>();
		for (const auto& [key, value] : self.keyValues)
		{
			if (Entity_IsCommonKey(key.c_str()) || key.empty() || key[0] == '_')
				continue;
			std::string lower = key;
			for (char& c : lower)
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			if (lower == "wait" || lower == "master" || lower.rfind("zhlt_", 0) == 0)
				continue;
			std::string name = key;
			const size_t hash = name.find('#');
			if (hash != std::string::npos)
				name.resize(hash);
			char* end = nullptr;
			const float delay = std::strtof(value.c_str(), &end);
			data->targets.emplace_back(name, (end != value.c_str() && std::isfinite(delay)) ? (std::max)(delay, 0.0f) : 0.0f);
		}
		// Stable: targets with the same delay fire in the order the map lists them
		std::stable_sort(data->targets.begin(), data->targets.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
		self.classData = std::move(data);
		self.use = UseMultiManager;
	}

	// ---- func_door ----

	enum class DoorState
	{
		AtBottom,
		GoingUp,
		AtTop,
		GoingDown,
	};

	struct DoorData : EntityClassData
	{
		float closed[3] = {}; // GoldSrc's m_vecPosition1
		float open[3] = {};   // m_vecPosition2
		float wait = 4.0f;
		DoorState state = DoorState::AtBottom;
		float destination[3] = {};
		void (*moveDone)(Entity& self) = nullptr;
		EntityHandle activator = INVALID_HANDLE;
	};

	DoorData& Door(Entity& self)
	{
		return *static_cast<DoorData*>(self.classData.get());
	}

	void LinearMoveDone(Entity& self)
	{
		DoorData& door = Door(self);
		Entity_SetOrigin(self, door.destination);
		self.velocity[0] = self.velocity[1] = self.velocity[2] = 0.0f;
		self.nextthink = -1.0;
		self.think = nullptr;
		if (door.moveDone)
			door.moveDone(self);
	}

	// GoldSrc's LinearMove: velocity towards the destination and a think on the mover's own
	// clock (ltime) when it gets there, so the move ends exactly on it
	void LinearMove(Entity& self, const float destination[3], float speed, void (*moveDone)(Entity&))
	{
		DoorData& door = Door(self);
		std::memcpy(door.destination, destination, sizeof(door.destination));
		door.moveDone = moveDone;
		float delta[3];
		float length = 0.0f;
		for (int i = 0; i < 3; ++i)
		{
			delta[i] = destination[i] - self.origin[i];
			length += delta[i] * delta[i];
		}
		length = std::sqrt(length);
		if (length < 0.001f || speed <= 0.0f)
		{
			LinearMoveDone(self);
			return;
		}
		const float travelTime = length / speed;
		for (int i = 0; i < 3; ++i)
			self.velocity[i] = delta[i] / travelTime;
		self.think = LinearMoveDone;
		self.nextthink = self.ltime + travelTime;
	}

	void DoorGoDown(Entity& self);

	void DoorHitTop(Entity& self)
	{
		DoorData& door = Door(self);
		door.state = DoorState::AtTop;
		if (!(self.spawnflags & SF_DOOR_NO_AUTO_RETURN) && door.wait != -1.0f)
		{
			self.think = DoorGoDown;
			self.nextthink = self.ltime + door.wait;
		}
		Entity_UseTargets(self, Entity_FromHandle(door.activator), USE_TOGGLE, 0.0f);
	}

	void DoorHitBottom(Entity& self)
	{
		Door(self).state = DoorState::AtBottom;
	}

	void DoorGoUp(Entity& self)
	{
		DoorData& door = Door(self);
		door.state = DoorState::GoingUp;
		LinearMove(self, door.open, self.speed, DoorHitTop);
	}

	void DoorGoDown(Entity& self)
	{
		DoorData& door = Door(self);
		door.state = DoorState::GoingDown;
		LinearMove(self, door.closed, self.speed, DoorHitBottom);
	}

	// GoldSrc's DoorActivate: a toggle door that is open closes, anything else opens
	void DoorActivate(Entity& self, Entity* activator)
	{
		DoorData& door = Door(self);
		door.activator = activator ? activator->Handle() : INVALID_HANDLE;
		if ((self.spawnflags & SF_DOOR_NO_AUTO_RETURN) && door.state == DoorState::AtTop)
			DoorGoDown(self);
		else if (door.state == DoorState::AtBottom || door.state == DoorState::GoingDown)
			DoorGoUp(self);
	}

	void UseDoor(Entity& self, Entity* activator, Entity*, int, float)
	{
		const DoorState state = Door(self).state;
		if (state == DoorState::AtBottom || ((self.spawnflags & SF_DOOR_NO_AUTO_RETURN) && state == DoorState::AtTop))
			DoorActivate(self, activator);
	}

	// GoldSrc's CBaseDoor::Blocked: a door that comes back by itself turns back when something it
	// cannot push is in the way. One that stays open (wait -1) would never come back, so it waits
	// for the way to clear. (GoldSrc also hurts the blocker by "dmg"; nothing takes damage yet.)
	void DoorBlocked(Entity& self, Entity&)
	{
		const DoorData& door = Door(self);
		if (door.wait < 0.0f)
			return;
		if (door.state == DoorState::GoingDown)
			DoorGoUp(self);
		else
			DoorGoDown(self);
	}

	// Doors with a name only open when triggered; the others open when a player walks into them
	void TouchDoor(Entity& self, Entity& other)
	{
		if (!(other.flags & FL_CLIENT) || !self.targetname.empty())
			return;
		DoorActivate(self, &other);
	}

	void SpawnDoor(Entity& self)
	{
		auto data = std::make_unique<DoorData>();
		float direction[3];
		TakeMoveDirection(self, direction);
		self.solid = SOLID_BSP;
		self.movetype = MOVETYPE_PUSH;
		if (self.speed == 0.0f)
			self.speed = 100.0f;
		data->wait = Entity_KeyFloat(self, "wait", 4.0f);
		const float lip = Entity_KeyFloat(self, "lip", 0.0f);
		float size[3];
		for (int i = 0; i < 3; ++i)
			size[i] = self.maxs[i] - self.mins[i];
		// The door moves its own size along the direction (less 2 units overlap and the lip)
		const float distance = std::fabs(direction[0] * (size[0] - 2.0f)) + std::fabs(direction[1] * (size[1] - 2.0f)) +
			std::fabs(direction[2] * (size[2] - 2.0f)) - lip;
		for (int i = 0; i < 3; ++i)
		{
			data->closed[i] = self.origin[i];
			data->open[i] = self.origin[i] + direction[i] * distance;
		}
		if (self.spawnflags & SF_DOOR_START_OPEN)
		{
			Entity_SetOrigin(self, data->open);
			float swap[3];
			std::memcpy(swap, data->closed, sizeof(swap));
			std::memcpy(data->closed, data->open, sizeof(swap));
			std::memcpy(data->open, swap, sizeof(swap));
		}
		self.classData = std::move(data);
		self.use = UseDoor;
		self.blocked = DoorBlocked;
		if (!(self.spawnflags & SF_DOOR_USE_ONLY))
			self.touch = TouchDoor;
	}

	// ---- Sprites and models ----

	struct AnimationData : EntityClassData
	{
		int frameCount = 1;
		double lastTime = 0.0;
		float framerate = 0.0f; // kept while a cycler is stopped
	};

	AnimationData& Animation(Entity& self)
	{
		return *static_cast<AnimationData*>(self.classData.get());
	}

	int SpriteFrames(const Entity& self)
	{
		const EntityHost& host = Entity_GetHost();
		if (self.modelKind != EntityModelKind::Sprite || !host.spriteFrameCount)
			return 1;
		return (std::max)(host.spriteFrameCount(self.model.c_str()), 1);
	}

	void SpriteTurnOff(Entity& self)
	{
		self.effects |= EF_NODRAW;
		self.nextthink = 0.0;
	}

	// GoldSrc's CSprite::Animate: frame advances by framerate per second; at the end it wraps,
	// or switches the sprite off when it plays once
	void SpriteAnimateThink(Entity& self)
	{
		AnimationData& animation = Animation(self);
		const double time = Entity_Time();
		const int maxFrame = animation.frameCount - 1;
		self.frame += static_cast<float>(self.framerate * (time - animation.lastTime));
		if (self.frame > static_cast<float>(maxFrame))
		{
			if (self.spawnflags & SF_SPRITE_ONCE)
			{
				SpriteTurnOff(self);
				return;
			}
			if (maxFrame > 0)
				self.frame = std::fmod(self.frame, static_cast<float>(maxFrame));
		}
		animation.lastTime = time;
		self.nextthink = time + kAnimateInterval;
	}

	void SpriteTurnOn(Entity& self)
	{
		AnimationData& animation = Animation(self);
		self.effects &= ~EF_NODRAW;
		self.frame = 0.0f;
		if ((self.framerate != 0.0f && animation.frameCount > 2) || (self.spawnflags & SF_SPRITE_ONCE))
		{
			self.think = SpriteAnimateThink;
			self.nextthink = Entity_Time();
			animation.lastTime = Entity_Time();
		}
	}

	void UseSprite(Entity& self, Entity*, Entity*, int useType, float)
	{
		const bool on = IsOn(self);
		if (!Entity_ShouldToggle(useType, on))
			return;
		if (on)
			SpriteTurnOff(self);
		else
			SpriteTurnOn(self);
	}

	// env_sprite: "framerate" frames per second (0 holds the first), "scale", the render keys;
	// with a name and without spawnflag 1 it waits switched off for a use
	void SpawnEnvSprite(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		self.framerate = Entity_KeyFloat(self, "framerate", 0.0f);
		auto data = std::make_unique<AnimationData>();
		data->frameCount = SpriteFrames(self);
		self.classData = std::move(data);
		// Editors set only the yaw of sprites; an oriented sprite turns about its roll
		if (self.angles[1] != 0.0f && self.angles[2] == 0.0f)
		{
			self.angles[2] = self.angles[1];
			self.angles[1] = 0.0f;
		}
		self.use = UseSprite;
		if (!self.targetname.empty() && !(self.spawnflags & SF_SPRITE_STARTON))
			SpriteTurnOff(self);
		else
			SpriteTurnOn(self);
	}

	// cycler_sprite: an always animating sprite; a use stops and restarts it
	void CyclerSpriteThink(Entity& self)
	{
		AnimationData& animation = Animation(self);
		const double time = Entity_Time();
		self.frame += static_cast<float>(self.framerate * (time - animation.lastTime));
		if (animation.frameCount > 1 && self.frame >= static_cast<float>(animation.frameCount))
			self.frame = std::fmod(self.frame, static_cast<float>(animation.frameCount));
		animation.lastTime = time;
		self.nextthink = time + kAnimateInterval;
	}

	void UseCycler(Entity& self, Entity*, Entity*, int, float)
	{
		AnimationData& animation = Animation(self);
		if (self.framerate != 0.0f)
		{
			animation.framerate = self.framerate;
			self.framerate = 0.0f;
		}
		else
		{
			self.framerate = animation.framerate != 0.0f ? animation.framerate : 1.0f;
			animation.lastTime = Entity_Time();
		}
	}

	void SpawnCyclerSprite(Entity& self)
	{
		self.solid = SOLID_SLIDEBOX;
		self.movetype = MOVETYPE_NONE;
		self.framerate = Entity_KeyFloat(self, "framerate", 10.0f);
		auto data = std::make_unique<AnimationData>();
		data->frameCount = SpriteFrames(self);
		data->lastTime = Entity_Time();
		self.classData = std::move(data);
		self.use = UseCycler;
		self.think = CyclerSpriteThink;
		self.nextthink = Entity_Time() + kAnimateInterval;
	}

	// cycler: a studio model playing its sequence, solid as a monster would be. A use stops and
	// restarts the animation.
	void SpawnCycler(Entity& self)
	{
		self.solid = SOLID_SLIDEBOX;
		self.movetype = MOVETYPE_NONE;
		self.health = 80000.0f;
		if (self.maxs[0] == 0.0f && self.mins[0] == 0.0f)
			Entity_SetSize(self, kCyclerMins, kCyclerMaxs);
		self.classData = std::make_unique<AnimationData>();
		self.use = UseCycler;
	}

	void UseModel(Entity& self, Entity*, Entity*, int useType, float)
	{
		const bool on = IsOn(self);
		if (Entity_ShouldToggle(useType, on))
			SetVisible(self, !on);
	}

	// env_model: a studio model for scenery, never solid; a use shows or hides it
	void SpawnEnvModel(Entity& self)
	{
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		self.use = UseModel;
		SetVisible(self, (self.spawnflags & SF_MODEL_START_OFF) == 0);
	}
}

LINK_ENTITY_TO_CLASS(worldspawn, SpawnWorld);
LINK_ENTITY_TO_CLASS(player, SpawnPlayer);
LINK_ENTITY_TO_CLASS(info_player_start, SpawnPoint);
LINK_ENTITY_TO_CLASS(info_player_deathmatch, SpawnPoint);
LINK_ENTITY_TO_CLASS(info_target, SpawnPoint);
LINK_ENTITY_TO_CLASS(info_null, SpawnInfoNull);
LINK_ENTITY_TO_CLASS(light, SpawnLight);
LINK_ENTITY_TO_CLASS(light_spot, SpawnLight);
LINK_ENTITY_TO_CLASS(light_environment, SpawnLightEnvironment);
LINK_ENTITY_TO_CLASS(func_wall, SpawnWall);
LINK_ENTITY_TO_CLASS(func_illusionary, SpawnIllusionary);
LINK_ENTITY_TO_CLASS(func_wall_toggle, SpawnWallToggle);
LINK_ENTITY_TO_CLASS(func_door, SpawnDoor);
LINK_ENTITY_TO_CLASS(trigger_once, SpawnTriggerOnce);
LINK_ENTITY_TO_CLASS(trigger_multiple, SpawnTriggerMultiple);
LINK_ENTITY_TO_CLASS(trigger_relay, SpawnRelay);
LINK_ENTITY_TO_CLASS(trigger_changelevel, SpawnChangeLevel);
LINK_ENTITY_TO_CLASS(info_landmark, SpawnPoint);
LINK_ENTITY_TO_CLASS(fireanddie, SpawnFireAndDie);
LINK_ENTITY_TO_CLASS(multi_manager, SpawnMultiManager);
LINK_ENTITY_TO_CLASS(env_sprite, SpawnEnvSprite);
LINK_ENTITY_TO_CLASS(cycler_sprite, SpawnCyclerSprite);
LINK_ENTITY_TO_CLASS(cycler, SpawnCycler);
LINK_ENTITY_TO_CLASS(env_model, SpawnEnvModel);
