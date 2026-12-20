// What Half-Life's game code does with its monsters, items and weapons as they spawn, as far as
// a map shows it without any AI: the classes of the class defaults table (EntityDefaults.cpp)
// drop to the floor, face their angles and play an idle picked by activity, the way
// CBaseMonster's idle schedule and DROP_TO_FLOOR leave them. Moving, attacking and talking are
// game code: game.dll can register its own class for any of these names, which then spawns
// instead (it still gets the model and box from the defaults). A scripted sequence can take such
// a monster over: the functions at the end of this file are what EntityScripts.cpp calls to make
// it walk to a mark, turn, play a named sequence and go back to its idles.

#include "Entity.h"
#include "EntityDefaults.h"
#include "EntityScripts.h"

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

	// How fast a monster held by a script walks and runs when its class has no AI of its own: a
	// plain pace that looks right with the usual walk and run cycles
	constexpr float kScriptWalkSpeed = 70.0f;
	constexpr float kScriptRunSpeed = 150.0f;
	constexpr float kScriptTurnSpeed = 360.0f;    // degrees per second
	constexpr float kScriptArriveDistance = 4.0f; // horizontal, from the mark
	constexpr float kScriptStepHeight = 18.0f;
	constexpr float kScriptStuckSeconds = 1.0f;

	struct DefaultsData : EntityClassData
	{
		EntityClassDefaults defaults = {};
		u32 random = 0;
		std::vector<EntitySequenceInfo> sequences; // empty when the model could not be loaded
		bool dropPending = false; // drops on its first think, once every brush entity exists
		bool idles = false; // picks the next idle whenever one ends (PlayIdle)
		double sequenceEnd = 0.0; // entity time the current sequence ends at, 0 = never
		// The script entity holding the monster, whether it stands in an idle or plays its action
		EntityHandle scriptOwner = INVALID_HANDLE;
		bool scriptMoving = false;
		bool scriptRun = false;
		float scriptGoal[3] = {};
		float scriptStuck = 0.0f;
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
			if (data->idles)
				PlayIdle(self, *data, ended);
		}
		self.nextthink = data->dropPending ? Entity_Time() : data->sequenceEnd;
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

// ---- Scripted sequences ----

namespace
{
	DefaultsData* ActorData(Entity& entity)
	{
		if (!(entity.flags & FL_MONSTER) || entity.IsRemoved())
			return nullptr;
		return dynamic_cast<DefaultsData*>(entity.classData.get());
	}

	float NormalizeDegrees(float angle)
	{
		while (angle > 180.0f)
			angle -= 360.0f;
		while (angle < -180.0f)
			angle += 360.0f;
		return angle;
	}

	// Turns the entity towards yaw by at most degrees; true once it faces it
	bool TurnYaw(Entity& self, float yaw, float degrees)
	{
		const float difference = NormalizeDegrees(yaw - self.angles[1]);
		if (std::fabs(difference) <= degrees)
		{
			self.angles[1] = yaw;
			return true;
		}
		self.angles[1] += difference > 0.0f ? degrees : -degrees;
		return false;
	}
}

bool DefaultsActor_Is(Entity& entity)
{
	return ActorData(entity) != nullptr;
}

bool DefaultsActor_Claim(Entity& entity, EntityHandle script)
{
	DefaultsData* data = ActorData(entity);
	if (!data || entity.deadFlag)
		return false;
	if (data->scriptOwner == script)
		return true;
	// A script that was removed (or its entity slot reused) no longer holds anything
	const Entity* owner = Entity_FromHandle(data->scriptOwner);
	if (owner && !owner->IsRemoved())
		return false;
	data->scriptOwner = script;
	data->idles = false;
	data->sequenceEnd = 0.0;
	data->scriptMoving = false;
	// The first think drops it to the floor; after that nothing needs to think for it
	entity.nextthink = data->dropPending ? Entity_Time() : 0.0;
	return true;
}

void DefaultsActor_Release(Entity& entity, EntityHandle script, bool leaveCorpse)
{
	DefaultsData* data = ActorData(entity);
	if (!data || data->scriptOwner != script)
		return;
	data->scriptOwner = INVALID_HANDLE;
	data->scriptMoving = false;
	if (leaveCorpse)
	{
		// Stays in the last pose of its action, no longer a thing to bump into
		entity.deadFlag = 1;
		entity.solid = SOLID_NOT;
		data->idles = false;
		entity.nextthink = data->dropPending ? Entity_Time() : 0.0;
		return;
	}
	data->idles = true;
	PlayIdle(entity, *data, 0.0);
	entity.nextthink = data->dropPending ? Entity_Time() : data->sequenceEnd;
}

double DefaultsActor_Play(Entity& entity, const char* name)
{
	DefaultsData* data = ActorData(entity);
	if (!data)
		return -1.0;
	const int sequence = Entity_LookupSequence(data->sequences, name);
	if (sequence < 0)
	{
		if (!data->sequences.empty() && g_reportedSequences.insert(ToLower(entity.model + ":" + name)).second)
			Entity_Printf(1, "%s has no sequence \"%s\"", entity.model.c_str(), name);
		return -1.0;
	}
	StartSequence(entity, *data, sequence, false);
	return Entity_SequenceDuration(data->sequences[static_cast<size_t>(sequence)], entity.framerate);
}

bool DefaultsActor_MoveTo(Entity& entity, const float goal[3], bool run)
{
	DefaultsData* data = ActorData(entity);
	if (!data)
		return false;
	data->scriptMoving = true;
	data->scriptRun = run;
	data->scriptStuck = 0.0f;
	for (int i = 0; i < 3; ++i)
		data->scriptGoal[i] = goal[i];
	// The walk cycle, or the run cycle (the walk one when the model has no run); a model with
	// neither slides along in whatever it was playing
	int cycle = run ? Entity_LookupSequence(data->sequences, "run") : -1;
	if (cycle < 0)
		cycle = Entity_LookupSequence(data->sequences, "walk");
	if (cycle >= 0)
		StartSequence(entity, *data, cycle, false);
	return true;
}

int DefaultsActor_MoveStep(Entity& entity, double dt)
{
	DefaultsData* data = ActorData(entity);
	if (!data || !data->scriptMoving)
		return 2;
	const float dx = data->scriptGoal[0] - entity.origin[0];
	const float dy = data->scriptGoal[1] - entity.origin[1];
	const float distance = std::sqrt(dx * dx + dy * dy);
	if (distance <= kScriptArriveDistance)
	{
		data->scriptMoving = false;
		return 1;
	}
	const float yaw = std::atan2(dy, dx) * 57.29578f;
	TurnYaw(entity, yaw, kScriptTurnSpeed * static_cast<float>(dt));
	const float speed = data->scriptRun ? kScriptRunSpeed : kScriptWalkSpeed;
	const float step = (std::min)(speed * static_cast<float>(dt), distance);
	float next[3] = { entity.origin[0] + dx / distance * step, entity.origin[1] + dy / distance * step, entity.origin[2] };
	const EntityHost& host = Entity_GetHost();
	if (host.traceBox)
	{
		// One step forward at ledge height, then back down onto whatever is below
		const float from[3] = { entity.origin[0], entity.origin[1], entity.origin[2] + kScriptStepHeight };
		const float to[3] = { next[0], next[1], next[2] + kScriptStepHeight };
		EntityTrace ahead;
		host.traceBox(from, to, entity.mins, entity.maxs, ahead);
		if (ahead.allSolid || ahead.startSolid || ahead.fraction < 1.0f)
		{
			data->scriptStuck += static_cast<float>(dt);
			return data->scriptStuck >= kScriptStuckSeconds ? 2 : 0;
		}
		data->scriptStuck = 0.0f;
		const float down[3] = { to[0], to[1], to[2] - kScriptStepHeight - kDropDistance };
		EntityTrace floor;
		host.traceBox(to, down, entity.mins, entity.maxs, floor);
		next[2] = (!floor.allSolid && floor.fraction < 1.0f) ? floor.endPos[2] : entity.origin[2];
	}
	Entity_SetOrigin(entity, next);
	return 0;
}

bool DefaultsActor_TurnTo(Entity& entity, float yaw, double dt)
{
	if (!ActorData(entity))
		return true;
	return TurnYaw(entity, yaw, kScriptTurnSpeed * static_cast<float>(dt));
}

void DefaultsActor_Place(Entity& entity, const float origin[3], float yaw)
{
	DefaultsData* data = ActorData(entity);
	if (!data)
		return;
	data->scriptMoving = false;
	entity.angles[1] = yaw;
	Entity_SetOrigin(entity, origin);
	// The mark may hang in the air a little, or sink into the floor: stand on what is below it
	DropToFloor(entity);
}
