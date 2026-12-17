// What Half-Life's game code does with its monsters, items and weapons as they spawn, as far as
// a map shows it without any AI: the classes of the class defaults table (EntityDefaults.cpp)
// drop to the floor, face their angles and play an idle picked by activity, the way
// CBaseMonster's idle schedule and DROP_TO_FLOOR leave them. Moving, attacking and talking are
// game code: game.dll can register its own class for any of these names, which then spawns
// instead (it still gets the model and box from the defaults). scripted_sequence makes such a
// monster play a named sequence when it is used, without walking anywhere first.

#include "Entity.h"
#include "EntityDefaults.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
	// DROP_TO_FLOOR looks this far down
	constexpr float kDropDistance = 256.0f;

	// scripted_sequence (GoldSrc's CCineMonster)
	constexpr int SF_SCRIPT_REPEATABLE = 4;
	constexpr float kScriptDefaultRadius = 512.0f;
	// An unnamed script, or one with an idle, starts this long after the map, once its monster
	// spawned, and looks again this often while its monster is not there (CineThink)
	constexpr double kScriptStartDelay = 1.0;

	struct DefaultsData : EntityClassData
	{
		EntityClassDefaults defaults = {};
		u32 random = 0;
		std::vector<EntitySequenceInfo> sequences; // empty when the model could not be loaded
		bool dropPending = false; // drops on its first think, once every brush entity exists
		bool idles = false; // picks the next idle whenever one ends (PlayIdle)
		double sequenceEnd = 0.0; // entity time the current sequence ends at, 0 = never
		// The scripted_sequence holding the monster: playing its action (scriptPlaying), or
		// standing in its idle until it is used
		EntityHandle script = INVALID_HANDLE;
		bool scriptPlaying = false;
	};

	struct ScriptData : EntityClassData
	{
		std::string monster; // m_iszEntity: a targetname, else a classname within radius
		std::string idle; // m_iszIdle: played, looping, until the script is used
		std::string play; // m_iszPlay: the action
		float radius = kScriptDefaultRadius;
		bool playing = false;
		EntityHandle playingMonster = INVALID_HANDLE; // while playing
		bool reportedMissing = false; // the missing monster is logged once, not on every retry
	};

	void ScriptSequenceDone(Entity& script, Entity& monster);

	// Sequence names a model did not have, so each is reported once
	std::set<std::string> g_reportedSequences;

	std::string ToLower(std::string text)
	{
		for (char& c : text)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return text;
	}

	// Starts sequence from its first frame. withEnd: the sequence ends after one pass (a
	// non-looping idle) and the think runs then.
	void StartSequence(Entity& self, DefaultsData& data, int sequence, bool withEnd)
	{
		self.sequence = sequence;
		self.frame = 0.0f;
		++self.sequenceStarts;
		data.sequenceEnd = 0.0;
		if (withEnd && sequence >= 0 && static_cast<size_t>(sequence) < data.sequences.size())
		{
			const double duration = Entity_SequenceDuration(data.sequences[static_cast<size_t>(sequence)], self.framerate);
			if (duration > 0.0)
			{
				data.sequenceEnd = Entity_Time() + duration;
			}
		}
	}

	// GoldSrc's MonsterThink picks the next idle whenever one ends, a looping one at the end of
	// every pass: after a loop by LookupActivity, so the weighted pick may start a fidget, and
	// after a fidget (an idle that does not loop) LookupActivityHeaviest, back to the subtle
	// idle. endedAt: when the idle before ended, 0 for the first one.
	void PlayIdle(Entity& self, DefaultsData& data, double endedAt)
	{
		const size_t count = data.sequences.size();
		const bool afterIdle = endedAt > 0.0 && self.sequence >= 0 && static_cast<size_t>(self.sequence) < count;
		const bool afterFidget = afterIdle && !data.sequences[static_cast<size_t>(self.sequence)].looping;
		int idle = afterFidget ? Entity_LookupActivityHeaviest(data.sequences, ACT_IDLE) : -1;
		if (idle < 0)
			idle = Entity_ChooseIdle(data.sequences, data.random);
		const bool known = idle >= 0 && static_cast<size_t>(idle) < count;
		const bool looping = known && data.sequences[static_cast<size_t>(idle)].looping;
		if (afterIdle && looping && idle == self.sequence)
		{
			// The same loop again goes on from where it is rather than restarting the frame
			const double duration = Entity_SequenceDuration(data.sequences[static_cast<size_t>(idle)], self.framerate);
			data.sequenceEnd = duration > 0.0 ? endedAt + duration : 0.0;
			return;
		}
		// Only a pick by activity can change; an idle found by its name (or sequence 0) that
		// loops just loops
		const bool byActivity = known && data.sequences[static_cast<size_t>(idle)].activity == ACT_IDLE;
		StartSequence(self, data, idle, byActivity || !looping);
	}

	// A fixed sequence by name; with several names the "pose" key picks one (Half-Life's corpses)
	void PlayNamedSequence(Entity& self, DefaultsData& data)
	{
		std::vector<std::string> names;
		std::string current;
		for (const char* c = data.defaults.sequenceNames;; ++c)
		{
			if (*c == ',' || *c == '\0')
			{
				names.push_back(current);
				current.clear();
				if (*c == '\0')
					break;
			}
			else if (*c != ' ')
			{
				current += *c;
			}
		}
		int pick = names.size() > 1 ? Entity_KeyInt(self, "pose", 0) : 0;
		if (pick < 0 || static_cast<size_t>(pick) >= names.size())
			pick = 0;
		std::string name = names[static_cast<size_t>(pick)];
		// "name+N": the sitting scientist takes one of the five sit sequences that follow each
		// other in its model (CSittingScientist: m_baseSequence + RANDOM_LONG(0, 4))
		int following = 0;
		const size_t plus = name.find('+');
		if (plus != std::string::npos)
		{
			following = (std::max)(0, std::atoi(name.c_str() + plus + 1));
			name.erase(plus);
		}
		int sequence = Entity_LookupSequence(data.sequences, name.c_str());
		if (sequence < 0)
		{
			if (!data.sequences.empty() && g_reportedSequences.insert(ToLower(self.model + ":" + name)).second)
			{
				Entity_Printf(1, "%s: %s has no sequence \"%s\"; playing sequence 0", self.classname.c_str(), self.model.c_str(),
					name.c_str());
			}
			sequence = 0;
		}
		else if (following > 0)
		{
			const int last = static_cast<int>(data.sequences.size()) - 1;
			sequence = (std::min)(last, sequence + Entity_RandomInt(data.random, 0, following));
		}
		StartSequence(self, data, sequence, false);
	}

	// GoldSrc's DROP_TO_FLOOR: the box moves straight down onto whatever is below. Unlike
	// Half-Life, which removes an item that finds nothing ("fell out of level"), the entity
	// stays where the map put it, so a map with a misplaced entity still shows it.
	void DropToFloor(Entity& self)
	{
		const EntityHost& host = Entity_GetHost();
		if (!host.traceBox)
		{
			return;
		}
		// StartMonster lifts a monster one unit before it drops, so one whose box the map sank
		// slightly into the floor still lands on it instead of starting in solid. Items do not.
		float start[3] = { self.origin[0], self.origin[1], self.origin[2] };
		if (self.flags & FL_MONSTER)
			start[2] += 1.0f;
		const float end[3] = { start[0], start[1], start[2] - kDropDistance };
		EntityTrace trace;
		host.traceBox(start, end, self.mins, self.maxs, trace);
		if (trace.allSolid)
		{
			Entity_Printf(1, "%s at %g %g %g is stuck in solid; left where the map put it", self.classname.c_str(),
				self.origin[0], self.origin[1], self.origin[2]);
			return;
		}
		if (trace.fraction >= 1.0f)
		{
			Entity_Printf(1, "%s at %g %g %g has no floor within %g units; left where the map put it", self.classname.c_str(),
				self.origin[0], self.origin[1], self.origin[2], kDropDistance);
			return;
		}
		Entity_SetOrigin(self, trace.endPos);
	}

	void DefaultsThink(Entity& self)
	{
		DefaultsData* data = static_cast<DefaultsData*>(self.classData.get());
		if (data->dropPending)
		{
			data->dropPending = false;
			DropToFloor(self);
		}
		if (data->sequenceEnd > 0.0 && Entity_Time() >= data->sequenceEnd)
		{
			const double ended = data->sequenceEnd;
			data->sequenceEnd = 0.0;
			if (data->scriptPlaying)
			{
				// Back to its own idles, then the script hears it is over (which may start another)
				Entity* script = Entity_FromHandle(data->script);
				data->scriptPlaying = false;
				data->script = INVALID_HANDLE;
				data->idles = true;
				PlayIdle(self, *data, 0.0);
				if (script && !script->IsRemoved())
				{
					ScriptSequenceDone(*script, self);
				}
			}
			else if (data->idles)
			{
				PlayIdle(self, *data, ended);
			}
		}
		self.nextthink = data->dropPending ? Entity_Time() : data->sequenceEnd;
	}

	// ---- scripted_sequence ----

	// The class data of a monster this file animates, nullptr for anything else
	DefaultsData* MonsterData(Entity& entity)
	{
		if (!(entity.flags & FL_MONSTER) || entity.IsRemoved())
			return nullptr;
		return dynamic_cast<DefaultsData*>(entity.classData.get());
	}

	// GoldSrc's FindEntity: the monster named m_iszEntity, else the nearest monster of that class
	// within the radius
	Entity* FindScriptMonster(Entity& script, const ScriptData& data)
	{
		for (Entity* named = Entity_FindByTargetname(nullptr, data.monster.c_str()); named; named = Entity_FindByTargetname(named, data.monster.c_str()))
		{
			if (MonsterData(*named))
				return named;
		}
		Entity* nearest = nullptr;
		float nearestDistance = 0.0f;
		for (Entity* candidate = Entity_FindByClassname(nullptr, data.monster.c_str()); candidate;
			candidate = Entity_FindByClassname(candidate, data.monster.c_str()))
		{
			if (!MonsterData(*candidate))
				continue;
			float distance = 0.0f;
			for (int i = 0; i < 3; ++i)
				distance += (candidate->origin[i] - script.origin[i]) * (candidate->origin[i] - script.origin[i]);
			distance = std::sqrt(distance);
			if (distance <= data.radius && (!nearest || distance < nearestDistance))
			{
				nearest = candidate;
				nearestDistance = distance;
			}
		}
		return nearest;
	}

	Entity* ScriptMonster(Entity& script, ScriptData& data)
	{
		Entity* monster = FindScriptMonster(script, data);
		if (!monster && !data.reportedMissing)
		{
			data.reportedMissing = true;
			Entity_Printf(1, "%s \"%s\": no monster \"%s\" to play it", script.classname.c_str(), script.targetname.c_str(), data.monster.c_str());
		}
		return monster;
	}

	int ScriptSequence(const Entity& script, const Entity& monster, const DefaultsData& monsterData, const std::string& name)
	{
		const int sequence = Entity_LookupSequence(monsterData.sequences, name.c_str());
		if (sequence < 0 && !monsterData.sequences.empty() &&
			g_reportedSequences.insert(ToLower(monster.model + ":" + name)).second)
		{
			Entity_Printf(1, "%s \"%s\": %s has no sequence \"%s\"", script.classname.c_str(), script.targetname.c_str(),
				monster.model.c_str(), name.c_str());
		}
		return sequence;
	}

	// The monster stands in the script's idle until the script is used. False while there is no
	// monster for it, or only one busy with another script's action, so the caller tries again.
	bool HoldInScriptIdle(Entity& script, ScriptData& data)
	{
		Entity* monster = ScriptMonster(script, data);
		DefaultsData* monsterData = monster ? MonsterData(*monster) : nullptr;
		if (!monsterData)
			return false;
		if (monsterData->scriptPlaying)
			return monsterData->script == script.Handle();
		const int idle = ScriptSequence(script, *monster, *monsterData, data.idle);
		if (idle < 0)
			return true;
		monsterData->idles = false;
		monsterData->script = script.Handle();
		StartSequence(*monster, *monsterData, idle, false);
		monster->nextthink = monsterData->dropPending ? Entity_Time() : 0.0;
		return true;
	}

	// False while there is no monster free to play the action, as HoldInScriptIdle
	bool StartScript(Entity& script, ScriptData& data)
	{
		if (data.playing)
		{
			// A monster removed (killtarget) while it played the action never reports back that
			// it ended: the script is free again then, or a repeatable one would ignore every use
			Entity* playing = Entity_FromHandle(data.playingMonster);
			DefaultsData* playingData = playing ? MonsterData(*playing) : nullptr;
			if (playingData && playingData->scriptPlaying && playingData->script == script.Handle())
				return true;
			data.playing = false;
		}
		Entity* monster = ScriptMonster(script, data);
		DefaultsData* monsterData = monster ? MonsterData(*monster) : nullptr;
		if (!monsterData || monsterData->scriptPlaying)
			return false;
		const int sequence = ScriptSequence(script, *monster, *monsterData, data.play);
		data.playing = true;
		data.playingMonster = monster->Handle();
		monsterData->idles = false;
		monsterData->script = script.Handle();
		monsterData->scriptPlaying = true;
		// The action plays once through, looping or not, as GoldSrc ends a script on
		// m_fSequenceFinished; one that has no length (or does not exist) is over at once
		if (sequence >= 0)
			StartSequence(*monster, *monsterData, sequence, true);
		else
			monsterData->sequenceEnd = 0.0; // not when the idle it interrupts would have ended
		if (monsterData->sequenceEnd <= 0.0)
			monsterData->sequenceEnd = Entity_Time();
		monster->nextthink = monsterData->dropPending ? Entity_Time() : monsterData->sequenceEnd;
		return true;
	}

	void ScriptSequenceDone(Entity& script, Entity& monster)
	{
		ScriptData* data = static_cast<ScriptData*>(script.classData.get());
		data->playing = false;
		data->playingMonster = INVALID_HANDLE;
		Entity_UseTargets(script, &monster, USE_TOGGLE, 0.0f);
		if (!(script.spawnflags & SF_SCRIPT_REPEATABLE))
		{
			Entity_Remove(script);
		}
	}

	void ScriptThink(Entity& self)
	{
		ScriptData* data = static_cast<ScriptData*>(self.classData.get());
		bool found = true;
		if (self.targetname.empty())
			found = StartScript(self, *data);
		else if (!data->idle.empty())
			found = HoldInScriptIdle(self, *data);
		if (!found)
		{
			// CineThink looks again every second: the monster may spawn later or walk into range
			self.nextthink = Entity_Time() + kScriptStartDelay;
		}
	}

	void UseScript(Entity& self, Entity*, Entity*, int, float)
	{
		StartScript(self, *static_cast<ScriptData*>(self.classData.get()));
	}

	void SpawnScriptedSequence(Entity& self)
	{
		auto data = std::make_unique<ScriptData>();
		if (const std::string* value = Entity_FindKey(self, "m_iszEntity"))
			data->monster = *value;
		if (const std::string* value = Entity_FindKey(self, "m_iszIdle"))
			data->idle = *value;
		if (const std::string* value = Entity_FindKey(self, "m_iszPlay"))
			data->play = *value;
		const float radius = Entity_KeyFloat(self, "m_flRadius", 0.0f);
		data->radius = radius > 0.0f ? radius : kScriptDefaultRadius;
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		self.use = UseScript;
		// Without a name nothing can use it, so it starts by itself, as GoldSrc's does
		if (self.targetname.empty() || !data->idle.empty())
		{
			self.think = ScriptThink;
			self.nextthink = Entity_Time() + kScriptStartDelay;
		}
		self.classData = std::move(data);
	}

	u32 NextRandom(u32& state)
	{
		// xorshift32: the same numbers on every machine and build, unlike rand()
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		return state;
	}
}

u32 Entity_RandomSeed(const Entity& entity)
{
	u32 seed = (entity.index + 1u) * 2654435761u;
	seed ^= seed >> 16;
	return seed != 0 ? seed : 1u;
}

int Entity_RandomInt(u32& state, int low, int high)
{
	if (state == 0)
	{
		state = 1; // xorshift never leaves 0
	}
	if (high <= low)
	{
		return low;
	}
	return low + static_cast<int>(NextRandom(state) % static_cast<u32>(high - low + 1));
}

int Entity_LookupActivity(const std::vector<EntitySequenceInfo>& sequences, int activity, u32& randomState)
{
	// As GoldSrc's LookupActivity: every sequence of the activity replaces the pick with odds
	// weight / (weights so far), so each ends up chosen with odds weight / total
	int weightTotal = 0;
	int sequence = -1;
	for (size_t i = 0; i < sequences.size(); ++i)
	{
		if (sequences[i].activity != activity)
			continue;
		const int weight = sequences[i].activityWeight;
		weightTotal += weight;
		if (weightTotal <= 0 || Entity_RandomInt(randomState, 0, weightTotal - 1) < weight)
			sequence = static_cast<int>(i);
	}
	return sequence;
}

int Entity_LookupActivityHeaviest(const std::vector<EntitySequenceInfo>& sequences, int activity)
{
	// As GoldSrc's: the first sequence with the highest weight; a weight of 0 never counts
	int weight = 0;
	int sequence = -1;
	for (size_t i = 0; i < sequences.size(); ++i)
	{
		if (sequences[i].activity == activity && sequences[i].activityWeight > weight)
		{
			weight = sequences[i].activityWeight;
			sequence = static_cast<int>(i);
		}
	}
	return sequence;
}

int Entity_LookupSequence(const std::vector<EntitySequenceInfo>& sequences, const char* name)
{
	const std::string wanted = ToLower(name ? name : "");
	for (size_t i = 0; i < sequences.size(); ++i)
	{
		if (ToLower(sequences[i].name) == wanted)
			return static_cast<int>(i);
	}
	return -1;
}

int Entity_ChooseIdle(const std::vector<EntitySequenceInfo>& sequences, u32& randomState)
{
	const int byActivity = Entity_LookupActivity(sequences, ACT_IDLE, randomState);
	if (byActivity >= 0)
		return byActivity;
	// Models compiled without activities still tend to name their idle so
	for (size_t i = 0; i < sequences.size(); ++i)
	{
		if (ToLower(sequences[i].name).find("idle") != std::string::npos)
			return static_cast<int>(i);
	}
	return 0;
}

double Entity_SequenceDuration(const EntitySequenceInfo& sequence, float framerate)
{
	if (!(framerate > 0.0f))
		return 0.0;
	// GoldSrc's StudioFrameAdvance runs a one-frame sequence at 256 cycles per second, so it
	// lasts a second; longer ones take their frames at fps
	if (sequence.frameCount <= 1)
		return 1.0 / framerate;
	if (!(sequence.fps > 0.0f))
		return 0.0;
	return static_cast<double>(sequence.frameCount - 1) / (static_cast<double>(sequence.fps) * framerate);
}

bool Entity_SpawnedWithDefaults(const Entity& entity)
{
	return dynamic_cast<const DefaultsData*>(entity.classData.get()) != nullptr;
}

void Entity_SpawnWithDefaults(Entity& self, const EntityClassDefaults& defaults)
{
	auto owned = std::make_unique<DefaultsData>();
	DefaultsData& data = *owned;
	self.classData = std::move(owned);
	data.defaults = defaults;
	data.random = Entity_RandomSeed(self);

	const bool monster = (defaults.flags & ENTITY_DEFAULTS_MONSTER) != 0;
	const bool drops = (defaults.flags & ENTITY_DEFAULTS_NO_DROP) == 0;
	if (monster)
	{
		self.flags |= FL_MONSTER;
		self.solid = SOLID_SLIDEBOX;
		self.movetype = drops ? MOVETYPE_STEP : MOVETYPE_FLY;
	}
	else
	{
		// Picked up by touch in the game, so a trigger rather than something that blocks
		self.solid = SOLID_TRIGGER;
		self.movetype = drops ? MOVETYPE_TOSS : MOVETYPE_NONE;
	}

	if (defaults.body >= 0)
	{
		self.body = defaults.body;
	}
	else if (self.body == -1)
	{
		// The scientist's "Random" head; other classes have no meaning for -1
		self.body = defaults.randomBodies > 0 ? Entity_RandomInt(data.random, 0, defaults.randomBodies - 1) : 0;
	}
	if (defaults.flags & ENTITY_DEFAULTS_SCIENTIST_SKIN)
	{
		// HEAD_LUTHER's skin also darkens the hands, which are on the body, not the head
		constexpr int kLutherHead = 2;
		self.skin = self.body == kLutherHead ? 1 : 0;
	}

	const EntityHost& host = Entity_GetHost();
	if (self.modelKind == EntityModelKind::Studio && host.studioSequences)
	{
		host.studioSequences(self.model.c_str(), data.sequences);
	}

	if (defaults.sequence >= 0)
	{
		StartSequence(self, data, defaults.sequence, false);
	}
	else if (defaults.sequenceNames[0] != '\0')
	{
		PlayNamedSequence(self, data);
	}
	else if (monster)
	{
		data.idles = true;
		PlayIdle(self, data, 0.0);
	}

	if (defaults.flags & ENTITY_DEFAULTS_FROZEN)
	{
		// Half-Life never advances these frames, so the renderer must not either
		self.framerate = 0.0f;
	}

	data.dropPending = drops;
	self.think = DefaultsThink;
	self.nextthink = drops ? Entity_Time() : data.sequenceEnd;
}

LINK_ENTITY_TO_CLASS(scripted_sequence, SpawnScriptedSequence);
LINK_ENTITY_TO_CLASS(aiscripted_sequence, SpawnScriptedSequence);
