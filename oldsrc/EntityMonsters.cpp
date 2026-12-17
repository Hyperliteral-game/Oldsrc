// What Half-Life's game code does with its monsters, items and weapons as they spawn, as far as
// a map shows it without any AI: the classes of the class defaults table (EntityDefaults.cpp)
// drop to the floor, face their angles and play an idle picked by activity, the way
// CBaseMonster's idle schedule and DROP_TO_FLOOR leave them. Moving, attacking and talking are
// game code: game.dll can register its own class for any of these names, which then spawns
// instead (it still gets the model and box from the defaults).

#include "Entity.h"
#include "EntityDefaults.h"

#include <cctype>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
	// DROP_TO_FLOOR looks this far down
	constexpr float kDropDistance = 256.0f;

	struct DefaultsData : EntityClassData
	{
		EntityClassDefaults defaults = {};
		u32 random = 0;
		std::vector<EntitySequenceInfo> sequences; // empty when the model could not be loaded
		bool dropPending = false; // drops on its first think, once every brush entity exists
		bool idles = false; // picks a new idle whenever a non-looping one ends
		double sequenceEnd = 0.0; // entity time the current sequence ends at, 0 = never
	};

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

	void PlayIdle(Entity& self, DefaultsData& data)
	{
		const int idle = Entity_ChooseIdle(data.sequences, data.random);
		const bool looping = static_cast<size_t>(idle) < data.sequences.size() && data.sequences[static_cast<size_t>(idle)].looping;
		StartSequence(self, data, idle, !looping);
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
		int sequence = Entity_LookupSequence(data.sequences, names[static_cast<size_t>(pick)].c_str());
		if (sequence < 0)
		{
			if (!data.sequences.empty() && g_reportedSequences.insert(ToLower(self.model + ":" + names[static_cast<size_t>(pick)])).second)
			{
				Entity_Printf(1, "%s: %s has no sequence \"%s\"; playing sequence 0", self.classname.c_str(), self.model.c_str(),
					names[static_cast<size_t>(pick)].c_str());
			}
			sequence = 0;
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
		const float end[3] = { self.origin[0], self.origin[1], self.origin[2] - kDropDistance };
		EntityTrace trace;
		host.traceBox(self.origin, end, self.mins, self.maxs, trace);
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
			data->sequenceEnd = 0.0;
			if (data->idles)
			{
				PlayIdle(self, *data);
			}
		}
		self.nextthink = data->sequenceEnd;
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
		PlayIdle(self, data);
	}

	data.dropPending = drops;
	self.think = DefaultsThink;
	self.nextthink = drops ? Entity_Time() : data.sequenceEnd;
}
