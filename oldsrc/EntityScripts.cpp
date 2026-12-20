// The script entities of a map: scripted_sequence and aiscripted_sequence (a monster plays an
// action, perhaps after walking to a mark) and scripted_sentence (a monster says something).
// The rules of a sequence's life are in ScriptMachine.cpp; this file connects them to entities:
// it reads the keys, finds the monster, and turns what the machine asks into calls on the monster,
// either one the engine animates from class defaults (EntityMonsters.cpp) or one of game.dll
// (ScriptActorOps). docs/scripted-sequences.md lists every key and flag.

#include "Entity.h"
#include "EntityScripts.h"
#include "ScriptMachine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
	constexpr float kScriptDefaultRadius = 512.0f;
	// An unnamed script, or one with an idle, starts this long after the map, once its monster
	// spawned, and looks again this often while its monster is not there
	constexpr double kScriptStartDelay = 1.0;
	constexpr double kMaxMoveStep = 0.1;
	constexpr float kSeenFieldOfViewCosine = 0.5f; // the player sees what is within 60 degrees of the view direction
	constexpr float kRadiansToDegrees = 57.29578f;

	std::string ToLower(std::string text)
	{
		for (char& c : text)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return text;
	}

	// A class name against a pattern that may hold * for any run of characters ("monster_*")
	bool MatchesPattern(const std::string& pattern, const std::string& text)
	{
		const std::string p = ToLower(pattern);
		const std::string t = ToLower(text);
		size_t pi = 0, ti = 0;
		size_t star = std::string::npos, mark = 0;
		while (ti < t.size())
		{
			if (pi < p.size() && p[pi] == '*')
			{
				star = pi++;
				mark = ti;
			}
			else if (pi < p.size() && p[pi] == t[ti])
			{
				++pi;
				++ti;
			}
			else if (star != std::string::npos)
			{
				pi = star + 1;
				ti = ++mark;
			}
			else
			{
				return false;
			}
		}
		while (pi < p.size() && p[pi] == '*')
			++pi;
		return pi == p.size();
	}

	float Distance(const Entity& a, const Entity& b)
	{
		float sum = 0.0f;
		for (int i = 0; i < 3; ++i)
			sum += (a.origin[i] - b.origin[i]) * (a.origin[i] - b.origin[i]);
		return std::sqrt(sum);
	}

	// ---- Actors: a monster of the class defaults or of game.dll ----

	bool IsActor(Entity& entity)
	{
		if (entity.IsRemoved() || !(entity.flags & FL_MONSTER))
			return false;
		if (entity.gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			return ops && ops->IsActor && ops->IsActor(entity.Handle());
		}
		return DefaultsActor_Is(entity);
	}

	Vec3f ToVec(const float v[3]) { return { v[0], v[1], v[2] }; }

	bool ClaimActor(Entity& actor, EntityHandle script, int scriptFlags)
	{
		if (actor.gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			u32 flags = 0;
			if (scriptFlags & SCRIPT_OVERRIDE_AI)
				flags |= SCRIPT_ACTOR_OVERRIDE_AI;
			if (scriptFlags & SCRIPT_NO_INTERRUPTION)
				flags |= SCRIPT_ACTOR_NO_INTERRUPTION;
			return ops && ops->Claim && ops->Claim(actor.Handle(), script, flags);
		}
		return DefaultsActor_Claim(actor, script);
	}

	// ---- scripted_sequence ----

	struct ScriptData : EntityClassData, ScriptActorPort
	{
		EntityHandle self = INVALID_HANDLE;
		std::string monster;    // m_iszEntity: a targetname, else a class name (with * allowed) within radius
		std::string idle;       // m_iszIdle: held in this, looping, until the script is used
		std::string play;       // m_iszPlay: the action
		std::string moveTarget; // m_iszMoveTarget: an entity to walk to instead of the script itself
		std::string fireOnBegin;
		std::string fireOnCancel;
		float radius = kScriptDefaultRadius;
		ScriptMachine machine;
		EntityHandle actor = INVALID_HANDLE;
		EntityHandle lastActor = INVALID_HANDLE; // who the end and cancel targets see as the activator
		double lastMoveTime = 0.0;
		bool reportedMissing = false; // the missing monster is logged once, not on every retry

		Entity* Self() const { return Entity_FromHandle(self); }
		Entity* Actor() const
		{
			Entity* entity = Entity_FromHandle(actor);
			return entity && !entity->IsRemoved() ? entity : nullptr;
		}
		// The place the actor goes to and stands on: the move target, else the script itself
		const Entity* Mark() const
		{
			if (!moveTarget.empty())
			{
				for (Entity* named = Entity_FindByTargetname(nullptr, moveTarget.c_str()); named; named = Entity_FindByTargetname(named, moveTarget.c_str()))
					return named;
			}
			return Self();
		}

		bool Acquire(bool) override;
		bool Present() override { return Actor() != nullptr; }
		bool Alive() override;
		bool TakeHurt() override;
		bool SeenByPlayer() override;
		void Release(bool leaveCorpse) override;
		bool BeginMove(bool run) override;
		ScriptMoveResult PollMove(double now) override;
		void PlaceOnMark() override;
		bool TurnToMark(double now) override;
		double Play(ScriptClip clip) override;
		void Fire(ScriptEvent event) override;

		bool TryClaim(Entity& candidate)
		{
			Entity* script = Self();
			if (!script || !IsActor(candidate) || !ClaimActor(candidate, self, machine.Settings().flags))
				return false;
			actor = candidate.Handle();
			lastActor = actor;
			return true;
		}
	};

	bool ScriptData::Acquire(bool)
	{
		Entity* script = Self();
		if (!script)
			return false;
		if (Entity* held = Actor())
		{
			if (TryClaim(*held))
				return true;
			actor = INVALID_HANDLE;
		}
		// The monster named m_iszEntity, else the nearest one of that class within the radius
		for (Entity* named = Entity_FindByTargetname(nullptr, monster.c_str()); named; named = Entity_FindByTargetname(named, monster.c_str()))
		{
			if (TryClaim(*named))
				return true;
		}
		std::vector<std::pair<float, Entity*>> candidates;
		Entity_ForEach([&](Entity& candidate)
			{
				if (candidate.IsRemoved() || candidate.index == script->index || !IsActor(candidate))
					return;
				if (!MatchesPattern(monster, candidate.classname))
					return;
				const float distance = Distance(*script, candidate);
				if (distance <= radius)
					candidates.emplace_back(distance, &candidate);
			});
		std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		for (const auto& candidate : candidates)
		{
			if (TryClaim(*candidate.second))
				return true;
		}
		if (!reportedMissing)
		{
			reportedMissing = true;
			Entity_Printf(1, "%s \"%s\": no monster \"%s\" to play it", script->classname.c_str(), script->targetname.c_str(), monster.c_str());
		}
		return false;
	}

	bool ScriptData::Alive()
	{
		Entity* entity = Actor();
		if (!entity)
			return false;
		if (entity->deadFlag)
			return false;
		if (entity->gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			return !ops || !ops->IsAlive || ops->IsAlive(entity->Handle());
		}
		return true;
	}

	bool ScriptData::TakeHurt()
	{
		Entity* entity = Actor();
		if (!entity || !entity->gameClass)
			return false;
		const ScriptActorOps* ops = Entity_GetScriptActorOps();
		return ops && ops->TakeHurt && ops->TakeHurt(entity->Handle());
	}

	bool ScriptData::SeenByPlayer()
	{
		Entity* entity = Actor();
		Entity* player = Entity_ByIndex(ENTITY_PLAYER);
		if (!entity || !player)
			return false;
		float eye[3], target[3];
		for (int i = 0; i < 3; ++i)
		{
			eye[i] = player->origin[i];
			target[i] = (entity->absmin[i] + entity->absmax[i]) * 0.5f;
		}
		const float dx = target[0] - eye[0];
		const float dy = target[1] - eye[1];
		const float flat = std::sqrt(dx * dx + dy * dy);
		if (flat > 1.0f)
		{
			const float yaw = player->angles[1] / kRadiansToDegrees;
			const float cosine = (dx * std::cos(yaw) + dy * std::sin(yaw)) / flat;
			if (cosine < kSeenFieldOfViewCosine)
				return false;
		}
		const EntityHost& host = Entity_GetHost();
		if (!host.traceBox)
			return true;
		const float zero[3] = {};
		EntityTrace trace;
		host.traceBox(eye, target, zero, zero, trace);
		return !trace.startSolid && trace.fraction >= 0.99f;
	}

	void ScriptData::Release(bool leaveCorpse)
	{
		Entity* entity = Actor();
		actor = INVALID_HANDLE;
		if (!entity)
			return;
		if (entity->gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			if (ops && ops->Release)
				ops->Release(entity->Handle(), self, leaveCorpse);
			return;
		}
		DefaultsActor_Release(*entity, self, leaveCorpse);
	}

	bool ScriptData::BeginMove(bool run)
	{
		Entity* entity = Actor();
		const Entity* mark = Mark();
		if (!entity || !mark)
			return false;
		lastMoveTime = Entity_Time();
		if (entity->gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			return ops && ops->MoveTo && ops->MoveTo(entity->Handle(), ToVec(mark->origin), run);
		}
		return DefaultsActor_MoveTo(*entity, mark->origin, run);
	}

	ScriptMoveResult ScriptData::PollMove(double now)
	{
		Entity* entity = Actor();
		if (!entity)
			return ScriptMoveResult::Failed;
		const double dt = std::clamp(now - lastMoveTime, 0.0, kMaxMoveStep);
		lastMoveTime = now;
		int state = 0;
		if (entity->gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			state = ops && ops->MoveState ? ops->MoveState(entity->Handle()) : SCRIPT_ACTOR_MOVE_FAILED;
		}
		else
		{
			state = DefaultsActor_MoveStep(*entity, dt);
		}
		if (state == SCRIPT_ACTOR_MOVE_ARRIVED)
			return ScriptMoveResult::Arrived;
		return state == SCRIPT_ACTOR_MOVE_FAILED ? ScriptMoveResult::Failed : ScriptMoveResult::Busy;
	}

	void ScriptData::PlaceOnMark()
	{
		Entity* entity = Actor();
		const Entity* mark = Mark();
		if (!entity || !mark)
			return;
		if (entity->gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			if (ops && ops->Place)
				ops->Place(entity->Handle(), ToVec(mark->origin), mark->angles[1]);
			return;
		}
		DefaultsActor_Place(*entity, mark->origin, mark->angles[1]);
	}

	bool ScriptData::TurnToMark(double now)
	{
		Entity* entity = Actor();
		const Entity* mark = Mark();
		if (!entity || !mark)
			return true;
		const double dt = std::clamp(now - lastMoveTime, 0.0, kMaxMoveStep);
		lastMoveTime = now;
		if (entity->gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			return !ops || !ops->TurnTo || ops->TurnTo(entity->Handle(), mark->angles[1]);
		}
		return DefaultsActor_TurnTo(*entity, mark->angles[1], dt);
	}

	double ScriptData::Play(ScriptClip clip)
	{
		Entity* entity = Actor();
		Entity* script = Self();
		const std::string& name = clip == ScriptClip::Idle ? idle : play;
		if (!entity || !script || name.empty())
			return clip == ScriptClip::Idle ? 0.0 : -1.0;
		double seconds = -1.0;
		if (entity->gameClass)
		{
			const ScriptActorOps* ops = Entity_GetScriptActorOps();
			if (ops && ops->Play)
				seconds = ops->Play(entity->Handle(), name.c_str());
		}
		else
		{
			seconds = DefaultsActor_Play(*entity, name.c_str());
		}
		if (seconds < 0.0 && clip == ScriptClip::Action)
			Entity_Printf(1, "%s \"%s\": %s has no sequence \"%s\"", script->classname.c_str(), script->targetname.c_str(), entity->model.c_str(), name.c_str());
		return seconds;
	}

	void ScriptData::Fire(ScriptEvent event)
	{
		Entity* script = Self();
		if (!script)
			return;
		Entity* activator = Entity_FromHandle(lastActor);
		switch (event)
		{
		case ScriptEvent::Begin:
			if (!fireOnBegin.empty())
				Entity_FireTargets(fireOnBegin.c_str(), activator, script, USE_TOGGLE, 0.0f);
			break;
		case ScriptEvent::Cancel:
			if (!fireOnCancel.empty())
				Entity_FireTargets(fireOnCancel.c_str(), activator, script, USE_TOGGLE, 0.0f);
			break;
		case ScriptEvent::End:
			Entity_UseTargets(*script, activator, USE_TOGGLE, 0.0f);
			break;
		}
	}

	// What follows every call into the machine: the script goes when it is over for good, and
	// thinks again when the machine wants to look
	void AfterMachine(Entity& script, ScriptData& data)
	{
		if (data.machine.Finished())
		{
			Entity_Remove(script);
			script.nextthink = 0.0;
			return;
		}
		script.nextthink = data.machine.NextThink(Entity_Time());
	}

	void ScriptThink(Entity& self)
	{
		ScriptData* data = static_cast<ScriptData*>(self.classData.get());
		data->machine.Update(Entity_Time(), *data);
		AfterMachine(self, *data);
	}

	void UseScript(Entity& self, Entity*, Entity*, int, float)
	{
		ScriptData* data = static_cast<ScriptData*>(self.classData.get());
		data->machine.Use(Entity_Time(), *data);
		AfterMachine(self, *data);
	}

	std::string KeyText(const Entity& self, const char* key)
	{
		const std::string* value = Entity_FindKey(self, key);
		return value ? *value : std::string();
	}

	void SpawnScriptedSequence(Entity& self)
	{
		auto data = std::make_unique<ScriptData>();
		data->self = self.Handle();
		data->monster = KeyText(self, "m_iszEntity");
		data->idle = KeyText(self, "m_iszIdle");
		data->play = KeyText(self, "m_iszPlay");
		data->moveTarget = KeyText(self, "m_iszMoveTarget");
		data->fireOnBegin = KeyText(self, "m_iszFireOnBegin");
		data->fireOnCancel = KeyText(self, "m_iszFireOnCancel");
		const float radius = Entity_KeyFloat(self, "m_flRadius", 0.0f);
		data->radius = radius > 0.0f ? radius : kScriptDefaultRadius;

		ScriptSettings settings;
		settings.flags = self.spawnflags;
		switch (Entity_KeyInt(self, "m_fMoveTo", 0))
		{
		case 1: settings.move = ScriptMove::Walk; break;
		case 2: settings.move = ScriptMove::Run; break;
		case 4: settings.move = ScriptMove::Instant; break;
		case 5: settings.move = ScriptMove::Turn; break;
		default: settings.move = ScriptMove::InPlace; break;
		}
		settings.repeat = (std::max)(0, Entity_KeyInt(self, "m_iRepeat", 1));
		settings.hasIdle = !data->idle.empty();
		settings.retrySeconds = kScriptStartDelay;
		data->machine.Configure(settings);

		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		self.use = UseScript;
		self.think = ScriptThink;
		// Without a name nothing can use it, so it starts by itself, as does one flagged to
		const bool startByItself = self.targetname.empty() || (self.spawnflags & SCRIPT_START_ON_SPAWN);
		data->machine.Arm(Entity_Time() + kScriptStartDelay, startByItself);
		self.nextthink = data->machine.NextThink(Entity_Time());
		self.classData = std::move(data);
	}

	// ---- scripted_sentence ----

	constexpr int SF_SENTENCE_FIRE_ONCE = 1;
	constexpr int SF_SENTENCE_INTERRUPT = 4;
	constexpr int SF_SENTENCE_CONCURRENT = 8;
	constexpr double kSentenceSpeakerWait = 0.5;   // looks for a free speaker this often
	constexpr double kSentenceGiveUp = 10.0;       // and gives up after this long
	constexpr float kSentenceDefaultRadius = 512.0f;

	// Until when each monster is speaking, so a second sentence waits for the first. Handles of
	// monsters that went are dropped when the table is looked at.
	std::map<EntityHandle, double>& SpeakingUntil()
	{
		static std::map<EntityHandle, double> table;
		return table;
	}

	bool IsSpeaking(EntityHandle who, double now)
	{
		auto& table = SpeakingUntil();
		for (auto it = table.begin(); it != table.end();)
		{
			if (it->second <= now)
				it = table.erase(it);
			else
				++it;
		}
		return table.count(who) != 0;
	}

	struct SentenceData : EntityClassData
	{
		std::string sample;
		std::string speaker;   // "entity": a targetname, else a class name within radius
		float duration = 3.0f;
		float radius = kSentenceDefaultRadius;
		float refire = 3.0f;
		float volume = 1.0f;
		float attenuation = 1.0f;
		bool pending = false;       // used, waiting for a speaker
		double pendingSince = 0.0;
		double speaksUntil = 0.0;   // the sentence is being said until then; the target fires at that time
		double lockedUntil = 0.0;   // cannot be used again before this
		EntityHandle speakerHandle = INVALID_HANDLE;
		EntityHandle activator = INVALID_HANDLE;
	};

	// FGD choices: 0 small radius, 1 medium, 2 large, 3 everywhere
	float AttenuationFor(int choice)
	{
		switch (choice)
		{
		case 0: return 1.5f;
		case 2: return 0.6f;
		case 3: return 0.0f;
		default: return 1.0f;
		}
	}

	Entity* FindSpeaker(const Entity& script, const SentenceData& data)
	{
		for (Entity* named = Entity_FindByTargetname(nullptr, data.speaker.c_str()); named; named = Entity_FindByTargetname(named, data.speaker.c_str()))
		{
			if ((named->flags & FL_MONSTER) && !named->IsRemoved() && !named->deadFlag)
				return named;
		}
		Entity* nearest = nullptr;
		float nearestDistance = 0.0f;
		Entity_ForEach([&](Entity& candidate)
			{
				if (candidate.IsRemoved() || !(candidate.flags & FL_MONSTER) || candidate.deadFlag)
					return;
				if (!MatchesPattern(data.speaker, candidate.classname))
					return;
				const float distance = Distance(script, candidate);
				if (distance <= data.radius && (!nearest || distance < nearestDistance))
				{
					nearest = &candidate;
					nearestDistance = distance;
				}
			});
		return nearest;
	}

	// Tries to start the sentence; false while no speaker is free
	bool StartSentence(Entity& self, SentenceData& data)
	{
		const double now = Entity_Time();
		Entity* speaker = FindSpeaker(self, data);
		if (!speaker)
			return false;
		const bool talkOver = (self.spawnflags & (SF_SENTENCE_INTERRUPT | SF_SENTENCE_CONCURRENT)) != 0;
		if (!talkOver && IsSpeaking(speaker->Handle(), now))
			return false;
		const EntityHost& host = Entity_GetHost();
		if (host.playSound)
		{
			// From the mouth: the top of the box
			const float mouth[3] = { speaker->origin[0], speaker->origin[1], speaker->absmax[2] };
			host.playSound(data.sample.c_str(), mouth, data.volume, data.attenuation);
		}
		SpeakingUntil()[speaker->Handle()] = now + data.duration;
		data.speakerHandle = speaker->Handle();
		data.speaksUntil = now + data.duration;
		data.pending = false;
		self.nextthink = data.speaksUntil;
		return true;
	}

	void SentenceThink(Entity& self)
	{
		SentenceData* data = static_cast<SentenceData*>(self.classData.get());
		const double now = Entity_Time();
		if (data->pending)
		{
			if (!StartSentence(self, *data))
			{
				if (now - data->pendingSince >= kSentenceGiveUp)
				{
					data->pending = false;
					Entity_Printf(1, "scripted_sentence \"%s\": no speaker \"%s\" free to say it", self.targetname.c_str(), data->speaker.c_str());
					self.nextthink = 0.0;
				}
				else
				{
					self.nextthink = now + kSentenceSpeakerWait;
				}
			}
			return;
		}
		if (data->speaksUntil > 0.0 && now >= data->speaksUntil)
		{
			data->speaksUntil = 0.0;
			data->lockedUntil = now + data->refire;
			self.nextthink = 0.0;
			Entity_UseTargets(self, Entity_FromHandle(data->speakerHandle), USE_TOGGLE, 0.0f);
			if (self.spawnflags & SF_SENTENCE_FIRE_ONCE)
				Entity_Remove(self);
		}
	}

	void UseSentence(Entity& self, Entity* activator, Entity*, int, float)
	{
		SentenceData* data = static_cast<SentenceData*>(self.classData.get());
		const double now = Entity_Time();
		// Said once at a time, and not again until the refire time has gone by
		if (data->pending || data->speaksUntil > 0.0 || now < data->lockedUntil)
			return;
		data->activator = activator ? activator->Handle() : INVALID_HANDLE;
		data->pendingSince = now;
		if (StartSentence(self, *data))
			return;
		data->pending = true;
		self.nextthink = now + kSentenceSpeakerWait;
	}

	void SpawnScriptedSentence(Entity& self)
	{
		auto data = std::make_unique<SentenceData>();
		data->sample = KeyText(self, "sentence");
		// A name without an extension is a WAV of that name
		if (!data->sample.empty() && data->sample.find('.') == std::string::npos)
			data->sample += ".wav";
		data->speaker = KeyText(self, "entity");
		data->duration = (std::max)(0.0f, Entity_KeyFloat(self, "duration", 3.0f));
		const float radius = Entity_KeyFloat(self, "radius", 0.0f);
		data->radius = radius > 0.0f ? radius : kSentenceDefaultRadius;
		data->refire = (std::max)(0.0f, Entity_KeyFloat(self, "refire", 3.0f));
		data->volume = std::clamp(Entity_KeyFloat(self, "volume", 10.0f) / 10.0f, 0.0f, 1.0f);
		data->attenuation = AttenuationFor(Entity_KeyInt(self, "attenuation", 1));
		self.solid = SOLID_NOT;
		self.movetype = MOVETYPE_NONE;
		self.use = UseSentence;
		self.think = SentenceThink;
		self.classData = std::move(data);
	}
}

LINK_ENTITY_TO_CLASS(scripted_sequence, SpawnScriptedSequence);
LINK_ENTITY_TO_CLASS(aiscripted_sequence, SpawnScriptedSequence);
LINK_ENTITY_TO_CLASS(scripted_sentence, SpawnScriptedSentence);
