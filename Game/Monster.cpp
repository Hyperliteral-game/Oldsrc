#include "Monster.h"
#include "MonsterClasses.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern EngineAPI* api;

// The services every monster shares: spawning from a class description, thinking (senses, the
// brain on its own slower tick, walking, attacking), taking damage, flinching, dying and what
// is left afterwards. The decisions themselves are in AiBrain.cpp, the walking in AiMover.cpp.
namespace
{
	constexpr double kThinkInterval = 1.0 / 60.0; // the engine's fixed tick
	constexpr float kPlayerFeetBelowOrigin = 36.0f; // the player's origin is the middle of its box
	constexpr float kFadeSeconds = 1.5f;
	constexpr float kFacingToleranceDegrees = 25.0f;
	constexpr float kPathRefreshDistance = 48.0f;  // the goal moved this far: find a new path
	constexpr double kPathRefreshSeconds = 0.5;
	constexpr double kAnimationHoldSeconds = 0.2;  // stands still this long before the idle plays
	constexpr float kNeighbourReach = 120.0f;
	constexpr float kArriveInvestigate = 48.0f;
	constexpr float kGoalDropDistance = 256.0f; // how far below a goal the floor is looked for
	constexpr unsigned kEntityIndexMask = 8191; // an entity handle's slot number, for the log
	constexpr double kHolsterDelaySeconds = 5.0;   // a shooter puts the weapon away this long after the fight
	constexpr float kLeapHitReach = 40.0f;         // a leap hurts what it passes this close (horizontally)
	constexpr float kLeapTargetHeight = 24.0f;     // the leap aims this far above the target's feet
	constexpr double kCoverSearchInterval = 1.0;
	constexpr double kCoverRetrySeconds = 3.0;     // no hiding place found: fight on for this long before looking again
	constexpr float kRunAfterLeaderDistance = 260.0f;
	constexpr int kMaxSounds = 128;
	constexpr float kScriptArriveDistance = 20.0f;   // a scripted walk is over this close to the mark (horizontally)
	constexpr int kScriptMaxStuckEvents = 3;          // blocked this many times on the way: the walk is given up
	constexpr float kScriptFacingTolerance = 3.0f;    // degrees

	// The classes, kept where the caller made them so a config reload that changes a definition in
	// place changes every monster of the class at once
	const MonsterDef* g_defs[16] = {};
	int g_defCount = 0;
	MonsterInstance g_monsters[kMaxMonsters];

	// Sequence lists, one per model path, kept while the game runs
	struct ModelEntry
	{
		char path[96] = {};
		ModelHandle handle = INVALID_HANDLE;
		SequenceTable table;
		int bodyCount = 1;
	};
	ModelEntry g_models[16];
	int g_modelCount = 0;

	// Who is where this tick, for the senses and for steering around each other
	struct Candidate
	{
		EntityHandle handle = INVALID_HANDLE;
		float feet[3] = {};
		float center[3] = {};
		const char* relationClass = "";
		MonsterInstance* monster = nullptr; // null for the player
	};
	Candidate g_candidates[kMaxMonsters + 1];
	int g_candidateCount = 0;

	EntityHandle g_corpses[kMaxCorpses];
	int g_corpseCount = 0;

	// ---- Small helpers ----

	unsigned NextRandom(unsigned& state)
	{
		state = state * 1664525u + 1013904223u;
		return state >> 8;
	}

	float RandomUnit(unsigned& state)
	{
		return static_cast<float>(NextRandom(state) & 0xFFFFu) / 65536.0f;
	}

	Vec3f ToVec(const float v[3]) { return { v[0], v[1], v[2] }; }

	bool GetOrigin(EntityHandle handle, float out[3])
	{
		Vec3f origin = {};
		if (!api->GetEntityOrigin_a(handle, &origin))
			return false;
		out[0] = origin.x;
		out[1] = origin.y;
		out[2] = origin.z;
		return true;
	}

	float KeyFloat(EntityHandle handle, const char* key, float fallback)
	{
		char value[48] = {};
		if (!api->GetEntityKeyValue_a(handle, key, value, sizeof(value)) || value[0] == '\0')
			return fallback;
		return static_cast<float>(std::atof(value));
	}

	void SetKeyNumber(EntityHandle handle, const char* key, float value)
	{
		char text[32];
		std::snprintf(text, sizeof(text), "%g", value);
		api->SetEntityKeyValue_a(handle, key, text);
	}

	const MonsterDef* FindDef(const char* classname)
	{
		for (int i = 0; i < g_defCount; ++i)
		{
			if (_stricmp(g_defs[i]->classname, classname) == 0)
				return g_defs[i];
		}
		return nullptr;
	}

	MonsterInstance* FindFree()
	{
		for (MonsterInstance& m : g_monsters)
		{
			if (!m.used)
				return &m;
		}
		return nullptr;
	}

	// ---- Models ----

	const SequenceTable* LoadSequences(const char* path)
	{
		for (int i = 0; i < g_modelCount; ++i)
		{
			if (_stricmp(g_models[i].path, path) == 0)
				return &g_models[i].table;
		}
		if (g_modelCount >= static_cast<int>(sizeof(g_models) / sizeof(g_models[0])))
			return nullptr;
		const ModelHandle model = api->LoadModel_a(path);
		if (model == INVALID_HANDLE)
			return nullptr;
		ModelEntry& entry = g_models[g_modelCount++];
		strncpy_s(entry.path, path, _TRUNCATE);
		entry.handle = model;
		entry.table.Clear();
		ModelInfo info = {};
		if (api->GetModelInfo_a(model, &info))
		{
			entry.bodyCount = static_cast<int>(info.bodyCount);
			for (u32 i = 0; i < info.sequenceCount; ++i)
			{
				ModelSequenceInfo sequence = {};
				if (api->GetModelSequenceInfo_a(model, i, &sequence))
					entry.table.Add(sequence.name, static_cast<int>(sequence.frameCount), sequence.fps, sequence.looping != 0);
			}
		}
		return &entry.table;
	}

	int ModelBodyCount(const char* path)
	{
		for (int i = 0; i < g_modelCount; ++i)
		{
			if (_stricmp(g_models[i].path, path) == 0)
				return g_models[i].bodyCount;
		}
		return 1;
	}

	// ---- Sounds ----

	struct SoundEntry
	{
		char name[64] = {};
		SoundHandle handle = INVALID_HANDLE;
	};
	SoundEntry g_sounds[kMaxSounds];
	int g_soundCount = 0;

	// A sound by name, loaded the first time it is wanted. A name the game's data does not have is
	// remembered as missing (INVALID_HANDLE), so it is neither looked for again nor played.
	SoundHandle FindSound(const char* name)
	{
		for (int i = 0; i < g_soundCount; ++i)
		{
			if (_stricmp(g_sounds[i].name, name) == 0)
				return g_sounds[i].handle;
		}
		if (g_soundCount >= kMaxSounds)
			return INVALID_HANDLE;
		SoundEntry& entry = g_sounds[g_soundCount++];
		strncpy_s(entry.name, name, _TRUNCATE);
		entry.handle = api->PrecacheSound_a(name);
		return entry.handle;
	}

	void PlaySoundAt(const char* name, const float at[3])
	{
		const SoundHandle sound = FindSound(name);
		if (sound != INVALID_HANDLE)
			api->EmitSound_a(sound, ToVec(at), 1.0f, ATTN_NORM, SOUND_NONE);
	}

	// A line of speech for the situation, if the class has one and it is time to speak
	void Say(MonsterInstance& m, Speech situation, double now)
	{
		if (!m.def->speech)
			return;
		const char* name = Speech_Choose(*m.def->speech, m.speech, situation, now);
		if (!name)
			return;
		const float mouth[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + m.def->sense.eyeHeight };
		PlaySoundAt(name, mouth);
	}

	// ---- Animation ----

	void PlaySequence(MonsterInstance& m, int index)
	{
		if (index >= 0)
			SetKeyNumber(m.handle, "sequence", static_cast<float>(index));
	}

	// Starts the animation of an activity; returns its length in seconds (0 when the model has none)
	float PlayActivity(MonsterInstance& m, Activity activity, int hitGroup = 0)
	{
		if (!m.sequences)
			return 0.0f;
		const int index = Sequences_Pick(*m.sequences, activity, hitGroup, m.random);
		if (index < 0)
			return 0.0f;
		PlaySequence(m, index);
		m.activity = activity;
		m.activityValid = true;
		return Sequences_Duration(*m.sequences, index);
	}

	void UpdateLoopingAnimation(MonsterInstance& m, double now, bool running)
	{
		Activity wanted = Activity::Idle;
		if (now - m.lastMovedTime < kAnimationHoldSeconds)
			wanted = running ? Activity::Run : Activity::Walk;
		if (m.activityValid && m.activity == wanted)
			return;
		PlayActivity(m, wanted);
		m.activity = wanted; // also when the model has no sequence for it: do not ask every tick
		m.activityValid = true;
	}

	// ---- Who is who ----

	void SetCandidate(Candidate& c, EntityHandle handle, const float feet[3], const float center[3], const char* relationClass, MonsterInstance* monster)
	{
		c.handle = handle;
		AiMath::Copy(c.feet, feet);
		AiMath::Copy(c.center, center);
		c.relationClass = relationClass;
		c.monster = monster;
	}

	// ---- Sight, hearing and the brain ----

	// Picks the enemy to look at: the one already being fought if it is still in sight, else the nearest
	// that is
	void LookForEnemies(MonsterInstance& m, const float eye[3], double now)
	{
		const MonsterDef& def = *m.def;
		const Candidate* best = nullptr;
		float bestDistance = 1.0e30f;
		for (int i = 0; i < g_candidateCount; ++i)
		{
			const Candidate& c = g_candidates[i];
			if (c.handle == m.handle)
				continue;
			if (Relation_Effective(Ai_Relations(), m.relationClass, c.relationClass, m.grudges, c.handle) != Relation::Enemy)
				continue;
			const float distance = AiMath::Distance(eye, c.center);
			if (distance > def.sense.viewRange)
				continue;
			const bool current = c.handle == m.enemy;
			if (!current && distance >= bestDistance)
				continue;
			if (!Perception_CanSee(def.sense, Ai_World(), eye, m.mover.yaw, c.center))
				continue;
			best = &c;
			bestDistance = current ? -1.0f : distance; // the current enemy beats any other in sight
		}
		if (best)
		{
			Memory_Sighted(m.memory, best->handle, best->feet, now);
			m.enemy = best->handle;
			m.enemyVisible = true;
			AiMath::Copy(m.enemyFeet, best->feet);
		}
		else
		{
			Memory_NotSeen(m.memory);
			m.enemyVisible = false;
			if (Memory_Expire(m.memory, now, def.brain.forgetSeconds))
				m.enemy = INVALID_HANDLE;
		}
	}

	bool ListenForNoises(MonsterInstance& m, const float eye[3], double now)
	{
		const MonsterDef& def = *m.def;
		bool heard = false;
		SoundBus& bus = Ai_Sounds();
		bus.ForEachAfter(m.lastSoundId, [&](const SoundEvent& event)
			{
				if (event.source == m.handle)
					return;
				const char* sourceClass = Monster_ClassOf(event.source);
				// Only noises made by something it is against are worth a look
				if (Relation_Effective(Ai_Relations(), m.relationClass, sourceClass, m.grudges, event.source) != Relation::Enemy)
					return;
				const float distance = AiMath::Distance(eye, event.origin);
				if (distance > Perception_HearingRange(def.sense, event, true))
					return;
				// Only a noise from the far end of its range needs the check for walls
				const bool carries = distance <= Perception_HearingRange(def.sense, event, false) || Perception_LineClear(Ai_World(), eye, event.origin);
				if (!carries)
					return;
				heard = true;
				AiMath::Copy(m.heardPosition, event.origin);
				m.heardTime = now;
			});
		m.lastSoundId = bus.LastId();
		return heard;
	}

	// Where a goal stands on the floor: a noise or a remembered eye position hangs well above the
	// walking graph, which only has nodes close to the floor
	void GroundUnder(const float point[3], float out[3])
	{
		AiMath::Copy(out, point);
		const AiWorld& world = Ai_World();
		if (!world.traceLine)
			return;
		const float below[3] = { point[0], point[1], point[2] - kGoalDropDistance };
		AiTrace trace;
		world.traceLine(world.user, point, below, trace);
		if (!trace.startSolid && !trace.allSolid && trace.fraction < 1.0f)
			AiMath::Copy(out, trace.endPos);
	}

	void LogPath(const MonsterInstance& m, const float from[3], const NavPath& path)
	{
		char text[320];
		int length = std::snprintf(text, sizeof(text), "AI %s (entity %u): path from %.0f %.0f", m.def->classname, m.handle & kEntityIndexMask, from[0], from[1]);
		for (int i = 0; i < path.count && length > 0 && length < static_cast<int>(sizeof(text)) - 24; ++i)
			length += std::snprintf(text + length, sizeof(text) - static_cast<size_t>(length), " > %.0f %.0f", path.points[i][0], path.points[i][1]);
		api->Print_a(text, SYS_OK);
	}

	void RequestPath(MonsterInstance& m, const float rawGoal[3], double now)
	{
		float goal[3];
		GroundUnder(rawGoal, goal);
		const bool moved = !m.hasPathGoal || AiMath::Distance(goal, m.pathGoal) > kPathRefreshDistance;
		if (Mover_HasTarget(m.mover) && !moved)
			return;
		if (now < m.nextRepath && Mover_HasTarget(m.mover))
			return;
		m.nextRepath = now + kPathRefreshSeconds;
		AiMath::Copy(m.pathGoal, goal);
		m.hasPathGoal = true;

		const float* position = m.mover.position;
		NavPath path;
		const NavGrid* grid = Ai_Nav();
		// Close and in the open: no need for the graph
		if (AiMath::Distance(position, goal) < 160.0f && Nav_WalkClear(Ai_World(), grid ? grid->config : NavConfig(), position, goal, 24.0f))
		{
			AiMath::Copy(path.points[0], goal);
			path.count = 1;
			Mover_SetPath(m.mover, path);
			return;
		}
		if (grid && Ai_NavQuery().FindPath(*grid, Ai_World(), position, goal, path) == NavResult::Found && path.count > 0)
		{
			Mover_SetPath(m.mover, path);
			if (Ai_DebugLog())
				LogPath(m, position, path);
			return;
		}
		// No way found: walk straight at it and let the movement slide along what is in the way
		AiMath::Copy(path.points[0], goal);
		path.count = 1;
		Mover_SetPath(m.mover, path);
	}

	// A point away from the enemy to run to: the first of a few directions that has a path
	bool FleeGoal(MonsterInstance& m, float out[3])
	{
		const float awayYaw = AiMath::YawTo(m.enemyFeet, m.mover.position);
		static const float kOffsets[] = { 0.0f, 45.0f, -45.0f, 90.0f, -90.0f, 135.0f, -135.0f };
		const NavGrid* grid = Ai_Nav();
		for (float offset : kOffsets)
		{
			float direction[3];
			AiMath::YawVector(awayYaw + offset, direction);
			for (float distance = 400.0f; distance >= 128.0f; distance -= 136.0f)
			{
				const float candidate[3] = { m.mover.position[0] + direction[0] * distance, m.mover.position[1] + direction[1] * distance, m.mover.position[2] };
				if (!grid)
				{
					AiMath::Copy(out, candidate);
					return true;
				}
				NavPath path;
				if (Ai_NavQuery().FindPath(*grid, Ai_World(), m.mover.position, candidate, path) == NavResult::Found)
				{
					AiMath::Copy(out, path.points[path.count - 1]);
					return true;
				}
			}
		}
		return false;
	}

	void LogDecision(const MonsterInstance& m, const BrainDecision& decision)
	{
		if (!Ai_DebugLog() || (!decision.moodChanged && !decision.intentChanged))
			return;
		char text[160];
		std::snprintf(text, sizeof(text), "AI %s (entity %u): mood %s, intent %s%s", m.def->classname, m.handle & kEntityIndexMask,
			Brain_MoodName(decision.mood), Brain_IntentName(decision.intent), m.enemyVisible ? ", enemy in sight" : "");
		api->Print_a(text, SYS_OK);
	}

	// Where the leader stands (its feet); false when there is none to follow any more
	bool LeaderFeet(MonsterInstance& m, float out[3])
	{
		if (!m.follow.active)
			return false;
		const bool isPlayer = m.follow.leader == Ai_PlayerHandle();
		if (!api->IsEntityValid_a(m.follow.leader) || (isPlayer && Ai_PlayerDead()) || !GetOrigin(m.follow.leader, out))
		{
			Follow_Drop(m.follow);
			return false;
		}
		if (isPlayer)
			out[2] -= kPlayerFeetBelowOrigin;
		return true;
	}

	// A place to hide at or run to, with the way there, set as the monster's path. False when none was found.
	bool FindRefuge(MonsterInstance& m, CoverPreference preference, bool allowOpenSpot)
	{
		CoverQuery request;
		AiMath::Copy(request.position, m.mover.position);
		AiMath::Copy(request.enemyFeet, m.enemyVisible || !m.memory.valid ? m.enemyFeet : m.memory.position);
		request.preference = preference;
		request.allowOpenSpot = allowOpenSpot;
		const CoverResult result = Cover_Find(Ai_World(), Ai_Nav(), &Ai_NavQuery(), request);
		if (!result.found)
			return false;
		Mover_SetPath(m.mover, result.path);
		AiMath::Copy(m.coverSpot, result.spot);
		m.hasCoverSpot = true;
		m.hasPathGoal = false;
		return true;
	}

	void BrainTick(MonsterInstance& m, double now)
	{
		const MonsterDef& def = *m.def;
		const float eye[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + def.sense.eyeHeight };
		LookForEnemies(m, eye, now);
		const bool heard = ListenForNoises(m, eye, now);
		if (heard && !m.enemyVisible)
			Brain_NoteSound(m.brain, m.heardPosition, now);

		BrainInputs in;
		in.now = now;
		in.healthFraction = def.health > 0.0f ? std::clamp(KeyFloat(m.handle, "health", def.health) / def.health, 0.0f, 1.0f) : 1.0f;
		in.scripted = m.scripted;
		in.dead = m.dead;
		in.damaged = m.damaged;
		in.enemyVisible = m.enemyVisible;
		in.hasMemory = m.memory.valid;
		in.memoryAge = Memory_Age(m.memory, now);
		in.heardSound = heard;
		if (m.enemyVisible || m.memory.valid)
		{
			const float distance = AiMath::Distance2D(m.mover.position, m.memory.position);
			const float height = std::fabs(m.memory.position[2] - m.mover.position[2]);
			in.enemyInAttackRange = m.enemyVisible && distance <= def.brain.attackRange && height <= 72.0f;
		}
		if (m.brain.investigating)
			in.investigateReached = AiMath::Distance2D(m.mover.position, m.brain.investigatePosition) < kArriveInvestigate;
		float leaderFeet[3] = {};
		in.followActive = LeaderFeet(m, leaderFeet);
		if (in.followActive)
			in.leaderDistance = m.leaderDistance = AiMath::Distance2D(m.mover.position, leaderFeet);
		in.coverAvailable = now >= m.coverUnavailableUntil;
		m.damaged = false;

		const BrainDecision decision = Brain_Think(m.brain, def.brain, in);
		LogDecision(m, decision);
		// What it says when the situation changes
		if (decision.moodChanged && decision.mood == Mood::Combat && m.enemyVisible)
			Say(m, Speech::Alert, now);
		if (decision.intentChanged && decision.intent == Intent::Cover)
			Say(m, Speech::Cover, now);

		if (decision.intent != Intent::Flee && decision.intent != Intent::Cover)
			m.hasCoverSpot = false;

		switch (decision.intent)
		{
		case Intent::Chase:
			RequestPath(m, m.memory.position, now);
			break;
		case Intent::Investigate:
			RequestPath(m, m.brain.investigatePosition, now);
			break;
		case Intent::Follow:
			RequestPath(m, leaderFeet, now);
			break;
		case Intent::Cover:
			// At the hiding place it waits; it looks for another when the enemy has found it there
			if (!Mover_HasTarget(m.mover) && (m.enemyVisible || !m.hasCoverSpot) && now >= m.nextCoverSearch)
			{
				m.nextCoverSearch = now + kCoverSearchInterval;
				if (!FindRefuge(m, CoverPreference::Near, false))
					m.coverUnavailableUntil = now + kCoverRetrySeconds; // none: the brain goes on fighting meanwhile
			}
			break;
		case Intent::Flee:
		{
			if (Mover_HasTarget(m.mover) || (m.hasCoverSpot && !m.enemyVisible) || now < m.nextCoverSearch)
				break;
			m.nextCoverSearch = now + kCoverSearchInterval;
			// A safe spot out of the enemy's sight; failing that, straight away from it
			if (FindRefuge(m, CoverPreference::Far, true))
				break;
			float goal[3];
			if (FleeGoal(m, goal))
			{
				NavPath path;
				AiMath::Copy(path.points[0], goal);
				path.count = 1;
				const NavGrid* grid = Ai_Nav();
				if (grid)
					Ai_NavQuery().FindPath(*grid, Ai_World(), m.mover.position, goal, path);
				if (path.count == 0)
				{
					AiMath::Copy(path.points[0], goal);
					path.count = 1;
				}
				Mover_SetPath(m.mover, path);
			}
			break;
		}
		default:
			if (Mover_HasTarget(m.mover))
				Mover_ClearPath(m.mover);
			m.hasPathGoal = false;
			break;
		}
	}

	// ---- Attacking ----

	// The middle of an enemy's body given where its feet are: halfway up the box of a monster (a headcrab is
	// shot at 12 units, a guard at 36), 36 up for the player
	void BodyCenter(EntityHandle handle, const float feet[3], float out[3])
	{
		float height = 36.0f;
		if (const MonsterInstance* other = Monster_Find(handle))
			height = (other->def->mins[2] + other->def->maxs[2]) * 0.5f;
		out[0] = feet[0];
		out[1] = feet[1];
		out[2] = feet[2] + height;
	}

	// Hurts the enemy of a monster that is still in reach of it: the same call for a claw, a bite and a shot
	void DamageTarget(MonsterInstance& m, EntityHandle target, const float direction[3], const float point[3], DamageKind kind, int hitGroup, float amount, float knockback)
	{
		DamageInfo info = {};
		info.attacker = m.handle;
		info.inflictor = m.handle;
		info.amount = amount;
		info.kind = kind;
		info.direction = ToVec(direction);
		info.point = ToVec(point);
		info.hitGroup = hitGroup;
		info.knockback = knockback;
		const float applied = api->DamageEntity_a(target, &info);
		if (Ai_DebugLog())
		{
			char text[160];
			std::snprintf(text, sizeof(text), "AI %s (entity %u) hurt entity %u for %g (%s)", m.def->classname, m.handle & kEntityIndexMask, target & kEntityIndexMask,
				applied, kind == DAMAGEKIND_BULLET ? "shot" : "blow");
			api->Print_a(text, SYS_OK);
		}
	}

	const PistolSettings& GuardPistol()
	{
		return MonsterClasses_GuardPistol();
	}

	// One round from the weapon at the enemy. It hurts whoever it hits that the shooter is against, and
	// never a friend that stands in the way.
	void FireWeaponShot(MonsterInstance& m, double now)
	{
		const MonsterDef& def = *m.def;
		const PistolSettings& pistol = GuardPistol();
		const float from[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + def.sense.eyeHeight };
		float center[3];
		BodyCenter(m.enemy, m.enemyFeet, center);
		if (m.enemy != INVALID_HANDLE && api->IsEntityValid_a(m.enemy))
		{
			float feet[3];
			if (GetOrigin(m.enemy, feet))
			{
				if (m.enemy == Ai_PlayerHandle())
					feet[2] -= kPlayerFeetBelowOrigin;
				BodyCenter(m.enemy, feet, center);
			}
		}
		float aim[3] = { center[0] - from[0], center[1] - from[1], center[2] - from[2] };
		const float length = AiMath::Length(aim);
		if (length < 1e-3f)
			return;
		const float spread = def.attack.spread > 0.0f ? def.attack.spread : pistol.spread;
		for (float& v : aim)
			v = v / length + (RandomUnit(m.random) * 2.0f - 1.0f) * spread;
		const float aimLength = AiMath::Length(aim);
		for (float& v : aim)
			v /= aimLength;
		const float end[3] = { from[0] + aim[0] * pistol.range, from[1] + aim[1] * pistol.range, from[2] + aim[2] * pistol.range };

		Ai_EmitSound(SoundKind::Gunshot, ToVec(from), Ai_NoiseRadius(SoundKind::Gunshot), m.handle);
		PlaySoundAt("weapons/pl_gun3.wav", from);
		BulletTraceInfo hit = {};
		if (!api->TraceBullet_a(ToVec(from), ToVec(end), m.handle, &hit) || hit.trace.fraction >= 1.0f || hit.trace.hitEntity == INVALID_HANDLE)
			return;
		const float point[3] = { hit.trace.endPos.x, hit.trace.endPos.y, hit.trace.endPos.z };
		if (hit.trace.hitEntity == api->GetEntityByIndex_a(0))
		{
			api->AddDecal_a(DECAL_BULLET_HOLE, hit.trace.endPos, hit.trace.planeNormal, 4.0f);
			return;
		}
		const EntityHandle target = hit.trace.hitEntity;
		const bool against = target == m.enemy ||
			Relation_Effective(Ai_Relations(), m.relationClass, Monster_ClassOf(target), m.grudges, target) == Relation::Enemy;
		if (!against)
			return;
		const int group = hit.hitGroup >= 0 && hit.hitGroup < 8 ? hit.hitGroup : 0;
		DamageTarget(m, target, aim, point, DAMAGEKIND_BULLET, hit.hitGroup, pistol.damage * pistol.hitGroupMultiplier[group], pistol.knockback);
		(void)now;
	}

	// The moment of the blow of an attack that was started: a claw hits if the enemy is still in reach, a
	// shot has to reach it, a leap takes off
	void ApplyAttack(MonsterInstance& m, double now)
	{
		const MonsterDef& def = *m.def;
		m.hitPending = false;
		if (m.enemy == INVALID_HANDLE || !api->IsEntityValid_a(m.enemy))
			return;
		float feet[3];
		if (!GetOrigin(m.enemy, feet))
			return;
		const bool enemyIsPlayer = m.enemy == Ai_PlayerHandle();
		if (enemyIsPlayer)
			feet[2] -= kPlayerFeetBelowOrigin;
		if (def.attack.kind == AttackKind::Leap)
		{
			// Jump at where the enemy stands now; the arc cannot follow it if it moves
			const float aim[3] = { feet[0], feet[1], feet[2] + kLeapTargetHeight };
			float velocity[3];
			if (Leap_Velocity(m.mover.position, aim, def.attack.leapSpeed, m.moverConfig.gravity, velocity))
			{
				Leap_Start(m.leap, m.mover, velocity);
				m.leapHit = false;
			}
			return;
		}
		float center[3];
		BodyCenter(m.enemy, feet, center);
		const float from[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + def.sense.eyeHeight };
		float toward[3] = { center[0] - from[0], center[1] - from[1], center[2] - from[2] };
		const float length = AiMath::Length(toward);
		if (length < 1e-3f)
			return;
		for (float& v : toward)
			v /= length;

		if (def.attack.kind == AttackKind::Melee)
		{
			if (AiMath::Distance2D(m.mover.position, feet) > def.attack.range + 24.0f || std::fabs(m.mover.position[2] - feet[2]) > 72.0f)
				return; // it moved out of reach during the swing
			DamageTarget(m, m.enemy, toward, center, DAMAGEKIND_MELEE, HITGROUP_CHEST, def.attack.damage, def.attack.knockback);
		}
		else if (def.attack.kind == AttackKind::Hitscan)
		{
			float aim[3] = { toward[0] + (RandomUnit(m.random) * 2.0f - 1.0f) * def.attack.spread, toward[1] + (RandomUnit(m.random) * 2.0f - 1.0f) * def.attack.spread,
				toward[2] + (RandomUnit(m.random) * 2.0f - 1.0f) * def.attack.spread };
			const float aimLength = AiMath::Length(aim);
			for (float& v : aim)
				v /= aimLength;
			const float end[3] = { from[0] + aim[0] * def.attack.range, from[1] + aim[1] * def.attack.range, from[2] + aim[2] * def.attack.range };
			BulletTraceInfo hit = {};
			Ai_EmitSound(SoundKind::Combat, ToVec(from), Ai_NoiseRadius(SoundKind::Combat), m.handle);
			if (!api->TraceBullet_a(ToVec(from), ToVec(end), m.handle, &hit) || hit.trace.fraction >= 1.0f || hit.trace.hitEntity != m.enemy)
				return;
			const float point[3] = { hit.trace.endPos.x, hit.trace.endPos.y, hit.trace.endPos.z };
			DamageTarget(m, m.enemy, toward, point, DAMAGEKIND_BULLET, hit.hitGroup, def.attack.damage, def.attack.knockback);
		}
		(void)now;
	}

	void StartAttack(MonsterInstance& m, double now)
	{
		const MonsterDef& def = *m.def;
		const float length = PlayActivity(m, def.attack.kind == AttackKind::Leap ? Activity::Leap : Activity::Attack);
		m.nextAttack = now + def.attack.interval;
		m.hitTime = now + def.attack.delay;
		m.hitPending = true;
		m.busyUntil = now + std::max(length, def.attack.delay + 0.05f);
		Mover_ClearPath(m.mover);
		m.hasPathGoal = false;
		if (def.attack.kind == AttackKind::Melee)
			Ai_EmitSound(SoundKind::Combat, ToVec(m.mover.position), Ai_NoiseRadius(SoundKind::Combat) * 0.5f, m.handle);
	}

	// ---- Leaping ----

	// One tick of a jump in the air. Nothing steers it; it hurts the enemy the first time it comes close enough
	// and the monster rests for a moment when it lands.
	void StepLeap(MonsterInstance& m, double now, float dt)
	{
		const MonsterDef& def = *m.def;
		const bool inAir = Leap_Step(m.leap, m.mover, m.moverConfig, Ai_World(), dt);
		if (!m.leapHit && m.enemy != INVALID_HANDLE && api->IsEntityValid_a(m.enemy))
		{
			float feet[3];
			if (GetOrigin(m.enemy, feet))
			{
				if (m.enemy == Ai_PlayerHandle())
					feet[2] -= kPlayerFeetBelowOrigin;
				const float height = m.mover.position[2] - feet[2];
				if (AiMath::Distance2D(m.mover.position, feet) <= kLeapHitReach && height >= -24.0f && height <= 60.0f)
				{
					m.leapHit = true;
					const float point[3] = { feet[0], feet[1], feet[2] + 36.0f };
					float direction[3] = { feet[0] - m.mover.position[0], feet[1] - m.mover.position[1], 0.0f };
					const float length = AiMath::Length2D(direction);
					if (length > 1e-3f)
					{
						direction[0] /= length;
						direction[1] /= length;
					}
					DamageTarget(m, m.enemy, direction, point, DAMAGEKIND_MELEE, HITGROUP_HEAD, def.attack.damage, def.attack.knockback);
				}
			}
		}
		if (!inAir)
		{
			m.busyUntil = now + def.attack.recovery;
			m.activityValid = false;
		}
	}

	// ---- The weapon of a guard ----

	// The model's body shows the weapon in the hand or away, when the model has bodies for both
	void ShowWeapon(MonsterInstance& m, bool shown)
	{
		if (m.weaponShown == shown)
			return;
		m.weaponShown = shown;
		const int body = shown ? m.def->drawnBody : m.def->holsteredBody;
		if (body >= 0 && body < m.bodyCount)
			SetKeyNumber(m.handle, "body", static_cast<float>(body));
	}

	// Draws, holsters, shoots and reloads by the weapon rules (WeaponLogic.h). wantFire says it is time for a
	// shot: the enemy is in sight, in range and in front of it.
	void UpdateWeapon(MonsterInstance& m, double now, bool wantFire)
	{
		const MonsterDef& def = *m.def;
		const PistolSettings& pistol = GuardPistol();
		const bool fighting = m.brain.mood == Mood::Combat || (m.brain.mood == Mood::Alert && m.enemyVisible);
		if (fighting)
			m.lastCombatTime = now;
		unsigned events = WEAPON_EVENT_NONE;
		if (fighting && !Weapon_IsInHand(m.weapon))
			events |= Weapon_Draw(m.weapon, pistol.config, now);
		else if (!fighting && now - m.lastCombatTime > kHolsterDelaySeconds && m.weapon.phase == WeaponPhase::Ready)
			events |= Weapon_Holster(m.weapon, pistol.config, now);

		WeaponButtons buttons;
		buttons.attack = wantFire;
		// Loads an empty weapon at once, and tops it up when nobody is in sight
		buttons.reload = m.weapon.clip == 0 || (!m.enemyVisible && m.weapon.clip < pistol.config.clipSize);
		events |= Weapon_Update(m.weapon, pistol.config, now, buttons);
		// A guard does not run out of rounds
		if (m.weapon.reserve < pistol.config.clipSize)
			m.weapon.reserve = pistol.config.reserveMax;
		ShowWeapon(m, m.weapon.phase != WeaponPhase::Holstered);

		if (events & WEAPON_EVENT_PRIMARY)
		{
			FireWeaponShot(m, now);
			const float length = PlayActivity(m, Activity::Attack);
			m.nextAttack = now + def.attack.interval;
			m.busyUntil = now + std::min(length, 0.3f);
			Say(m, Speech::Attack, now);
		}
		if (events & WEAPON_EVENT_RELOAD_STARTED)
		{
			PlayActivity(m, Activity::Reload);
			m.busyUntil = now + pistol.config.reloadTime;
			Mover_ClearPath(m.mover);
			m.hasPathGoal = false;
			const float at[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + def.sense.eyeHeight };
			PlaySoundAt("weapons/clip_out.wav", at);
			Say(m, Speech::Reload, now);
		}
		if (events & WEAPON_EVENT_RELOAD_DONE)
		{
			const float at[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + def.sense.eyeHeight };
			PlaySoundAt("weapons/clip_in.wav", at);
		}
	}

	// ---- Walking ----

	void WriteBack(MonsterInstance& m, const float before[3], float yawBefore)
	{
		if (m.mover.position[0] != before[0] || m.mover.position[1] != before[1] || m.mover.position[2] != before[2])
			api->SetEntityOrigin_a(m.handle, ToVec(m.mover.position));
		if (m.mover.yaw != yawBefore)
			api->SetEntityAngles_a(m.handle, { 0.0f, m.mover.yaw, 0.0f });
	}

	void Locomote(MonsterInstance& m, double now, float dt)
	{
		const MonsterDef& def = *m.def;
		const bool busy = now < m.busyUntil;
		if (m.hitPending && now >= m.hitTime)
			ApplyAttack(m, now);

		const float before[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] };
		const float yawBefore = m.mover.yaw;
		if (m.leap.active)
		{
			StepLeap(m, now, dt);
			WriteBack(m, before, yawBefore);
			return;
		}

		float speed = 0.0f;
		bool running = false;
		float faceYaw = std::nanf("");
		const Intent intent = m.brain.intent;
		if (m.scripted && m.script.moving)
		{
			// A scripted walk: the script's goal replaces the brain's, with the class's own speeds and paths
			speed = m.script.run ? def.runSpeed : def.walkSpeed;
			running = m.script.run;
			RequestPath(m, m.script.goal, now);
		}
		else if (!busy && !m.scripted)
		{
			if (intent == Intent::Chase || intent == Intent::Flee || intent == Intent::Cover ||
				(intent == Intent::Follow && m.leaderDistance > kRunAfterLeaderDistance))
			{
				speed = def.runSpeed;
				running = true;
			}
			else if (intent == Intent::Investigate || intent == Intent::Follow)
				speed = def.walkSpeed;
		}
		if (m.scripted && m.script.turning)
			faceYaw = m.script.faceYaw;
		// Face the enemy while fighting or while it is in sight and the monster is deciding
		else if (m.enemyVisible && (intent == Intent::Attack || (m.brain.mood == Mood::Alert && intent == Intent::Stand)))
			faceYaw = AiMath::YawTo(m.mover.position, m.enemyFeet);

		MoverNeighbour neighbours[8];
		int neighbourCount = 0;
		for (int i = 0; i < g_candidateCount && neighbourCount < 8; ++i)
		{
			const Candidate& c = g_candidates[i];
			if (c.handle == m.handle || AiMath::Distance2D(m.mover.position, c.feet) > kNeighbourReach)
				continue;
			AiMath::Copy(neighbours[neighbourCount].position, c.feet);
			neighbours[neighbourCount].radius = 16.0f;
			++neighbourCount;
		}

		MoveResult result = Mover_Step(m.mover, m.moverConfig, Ai_World(), dt, speed, neighbours, neighbourCount, faceYaw);
		if (result.moved)
			m.lastMovedTime = now;
		if (result.stuck)
		{
			// Blocked for a second: forget the path and ask again, then the monster tries another way
			if (Ai_DebugLog() && m.mover.pathIndex < m.mover.path.count)
			{
				char text[160];
				std::snprintf(text, sizeof(text), "AI %s (entity %u): stuck at %.1f %.1f, facing %.0f, on its way to %.0f %.0f", def.classname, m.handle & kEntityIndexMask,
					m.mover.position[0], m.mover.position[1], m.mover.yaw, m.mover.path.points[m.mover.pathIndex][0], m.mover.path.points[m.mover.pathIndex][1]);
				api->Print_a(text, SYS_WARNING);
			}
			Mover_ClearPath(m.mover);
			m.mover.stuckTime = 0.0f;
			m.mover.stuck = false;
			m.nextRepath = now;
			m.hasPathGoal = false;
			if (m.scripted && m.script.moving && ++m.script.stuckEvents >= kScriptMaxStuckEvents)
			{
				m.script.moving = false;
				m.script.failed = true;
			}
		}
		if (result.arrived)
			m.hasPathGoal = false;
		if (m.scripted && m.script.moving &&
			(result.arrived || AiMath::Distance2D(m.mover.position, m.script.goal) <= kScriptArriveDistance))
		{
			m.script.moving = false;
			m.script.arrived = true;
			Mover_ClearPath(m.mover);
			m.hasPathGoal = false;
		}

		const bool facing = m.enemyVisible && std::fabs(AiMath::NormalizeAngle(AiMath::YawTo(m.mover.position, m.enemyFeet) - m.mover.yaw)) <= kFacingToleranceDegrees;
		if (!m.scripted && def.armed)
		{
			UpdateWeapon(m, now, !busy && intent == Intent::Attack && facing && now >= m.nextAttack);
			if (now >= m.busyUntil)
				UpdateLoopingAnimation(m, now, running);
		}
		else if (!m.scripted && !busy)
		{
			// Attack when it has the enemy in reach and faces it
			if (intent == Intent::Attack && def.attack.kind != AttackKind::None && facing && now >= m.nextAttack)
				StartAttack(m, now);
			else
				UpdateLoopingAnimation(m, now, running);
		}
		else if (m.scripted && m.script.moving)
		{
			UpdateLoopingAnimation(m, now, m.script.run); // walks or runs as the script asked
		}
		else if (!busy)
		{
			m.activityValid = false; // a script has the animation: choose again once it lets go
		}

		WriteBack(m, before, yawBefore);
	}

	// ---- Corpses ----

	void RegisterCorpse(EntityHandle handle)
	{
		if (g_corpseCount >= kMaxCorpses)
		{
			// Too many bodies: the oldest goes now
			api->RemoveEntity_a(g_corpses[0]);
			std::memmove(g_corpses, g_corpses + 1, sizeof(EntityHandle) * (kMaxCorpses - 1));
			--g_corpseCount;
		}
		g_corpses[g_corpseCount++] = handle;
	}

	void ForgetCorpse(EntityHandle handle)
	{
		for (int i = 0; i < g_corpseCount; ++i)
		{
			if (g_corpses[i] == handle)
			{
				std::memmove(g_corpses + i, g_corpses + i + 1, sizeof(EntityHandle) * (g_corpseCount - i - 1));
				--g_corpseCount;
				return;
			}
		}
	}

	void MonsterThink(EntityHandle self);

	// A script that was removed while it held a monster (killtarget, a level reset of its own) never lets
	// go: without this the monster would stay under its brain-off state for good
	void FreeFromRemovedScript(MonsterInstance& m)
	{
		const bool hurt = m.script.hurt;
		m.script = ScriptHold();
		Mover_ClearPath(m.mover);
		m.hasPathGoal = false;
		m.scripted = false;
		m.activityValid = false;
		m.nextBrainTick = 0.0;
		m.damaged = hurt;
	}

	void ScheduleThink(MonsterInstance& m, double now)
	{
		api->SetEntityThink_a(m.handle, MonsterThink, now + (m.dead ? 0.1 : kThinkInterval));
	}

	void MonsterThink(EntityHandle self)
	{
		MonsterInstance* m = Monster_Find(self);
		if (!m)
			return;
		const double now = api->GetEntityTime_a();
		const float dt = static_cast<float>(std::clamp(now - m->lastThink, 0.001, 0.1));
		m->lastThink = now;

		if (m->dead)
		{
			if (m->def->corpseSeconds > 0.0f && m->corpseFadeStart > 0.0 && now >= m->corpseFadeStart)
			{
				const float t = static_cast<float>((now - m->corpseFadeStart) / kFadeSeconds);
				if (t >= 1.0f)
				{
					ForgetCorpse(self);
					api->RemoveEntity_a(self);
					return;
				}
				api->SetEntityKeyValue_a(self, "rendermode", "2");
				SetKeyNumber(self, "renderamt", 255.0f * (1.0f - t));
			}
			// A corpse that stays for good has nothing left to do
			if (m->corpseFadeStart > 0.0)
				ScheduleThink(*m, now);
			return;
		}

		if (m->scripted && m->script.owner != INVALID_HANDLE && !api->IsEntityValid_a(m->script.owner))
			FreeFromRemovedScript(*m);

		if (now >= m->nextBrainTick && Ai_ThinkEnabled() && !m->scripted)
		{
			m->nextBrainTick = now + kBrainTickSeconds;
			BrainTick(*m, now);
		}
		else if (m->scripted)
		{
			// A scripted sequence is in charge: the brain only keeps track of it
			BrainInputs in;
			in.now = now;
			in.scripted = true;
			Brain_Think(m->brain, m->def->brain, in);
		}
		Locomote(*m, now, dt);
		ScheduleThink(*m, now);
	}

	// ---- Damage ----

	void OnDamaged(EntityHandle self, const DamageInfo* info, f32 applied)
	{
		MonsterInstance* m = Monster_Find(self);
		if (!m || m->dead || !info)
			return;
		const double now = api->GetEntityTime_a();
		const MonsterDef& def = *m->def;
		if (m->scripted)
		{
			// The script hears of it; one that cannot be interrupted takes no notice at all
			m->script.hurt = true;
			if (m->script.noInterruption)
				return;
		}
		m->damaged = true;
		// Whoever hurt it is remembered where it stood, and held against it if the table says so
		if (info->attacker != INVALID_HANDLE && info->attacker != self && api->IsEntityValid_a(info->attacker))
		{
			Relation_Attacked(Ai_Relations(), m->relationClass, Monster_ClassOf(info->attacker), info->attacker, m->grudges);
			float feet[3];
			if (GetOrigin(info->attacker, feet))
			{
				if (info->attacker == Ai_PlayerHandle())
					feet[2] -= kPlayerFeetBelowOrigin;
				Memory_Sighted(m->memory, info->attacker, feet, now);
				m->memory.visible = false;
				m->enemy = info->attacker;
			}
		}
		Ai_EmitSound(SoundKind::Combat, ToVec(m->mover.position), Ai_NoiseRadius(SoundKind::Combat) * 0.4f, self);

		// A big hit, or sometimes a small one, interrupts it for the length of a flinch
		const bool alive = KeyFloat(self, "health", 0.0f) > 0.0f;
		if (alive)
			Say(*m, def.screamsWhenHurt ? Speech::Scream : Speech::Hurt, now);
		if (alive && now >= m->nextFlinch && !m->scripted &&
			(applied >= def.flinchDamage || RandomUnit(m->random) < def.flinchChance))
		{
			const float length = PlayActivity(*m, Activity::Flinch);
			if (length > 0.0f)
			{
				m->nextFlinch = now + def.flinchInterval;
				m->busyUntil = now + length;
				m->hitPending = false;
				Mover_ClearPath(m->mover);
				m->hasPathGoal = false;
			}
		}
	}

	void OnKilled(EntityHandle self, const DamageInfo* info)
	{
		MonsterInstance* m = Monster_Find(self);
		if (!m || m->dead)
			return;
		const double now = api->GetEntityTime_a();
		const MonsterDef& def = *m->def;
		m->dead = true;
		m->hitPending = false;
		m->leap.active = false;
		Follow_Drop(m->follow);
		Mover_ClearPath(m->mover);
		Say(*m, Speech::Death, now);
		BrainInputs in;
		in.now = now;
		in.dead = true;
		Brain_Think(m->brain, def.brain, in);
		const float length = PlayActivity(*m, Activity::Die, info ? info->hitGroup : HITGROUP_GENERIC);
		m->deathEnd = now + length;
		m->corpseFadeStart = def.corpseSeconds > 0.0f ? now + length + def.corpseSeconds : 0.0;
		// A body does not block anyone and cannot be shot at again
		api->SetEntityKeyValue_a(self, "solid", "0");
		Ai_EmitSound(SoundKind::Combat, ToVec(m->mover.position), Ai_NoiseRadius(SoundKind::Combat) * 0.6f, self);
		RegisterCorpse(self);
		if (Ai_DebugLog())
		{
			char text[128];
			std::snprintf(text, sizeof(text), "AI %s died, hit group %d, %.2f second death animation", def.classname, info ? info->hitGroup : 0, length);
			api->Print_a(text, SYS_OK);
		}
	}

	// ---- Being used ----

	// The use key, or a script, used a person: it follows the one who used it, or stops and waits where it
	// is when that one is already the leader. Only someone it counts as a friend can lead it.
	void MonsterUse(EntityHandle self, EntityHandle activator, EntityHandle, i32 useType, f32)
	{
		MonsterInstance* m = Monster_Find(self);
		if (!m || m->dead || m->scripted || !m->def->canBeUsed)
			return;
		const EntityHandle user = activator != INVALID_HANDLE && api->IsEntityValid_a(activator) ? activator : Ai_PlayerHandle();
		if (user == INVALID_HANDLE)
			return;
		if (Relation_Effective(Ai_Relations(), m->relationClass, Monster_ClassOf(user), m->grudges, user) != Relation::Ally)
			return;
		const double now = api->GetEntityTime_a();
		const bool wasFollowing = m->follow.active;
		if (useType == USE_ON)
		{
			m->follow.active = true;
			m->follow.leader = user;
		}
		else if (useType == USE_OFF)
			Follow_Drop(m->follow);
		else
			Follow_Use(m->follow, user);
		if (m->follow.active == wasFollowing)
			return;
		if (!m->follow.active)
		{
			Mover_ClearPath(m->mover);
			m->hasPathGoal = false;
		}
		Say(*m, m->follow.active ? Speech::Follow : Speech::Wait, now);
		if (Ai_DebugLog())
		{
			char text[160];
			std::snprintf(text, sizeof(text), "AI %s (entity %u): %s", m->def->classname, self & kEntityIndexMask,
				m->follow.active ? "follows whoever used it" : "waits where it is");
			api->Print_a(text, SYS_OK);
		}
	}

	// ---- Spawning ----

	// What the class defaults say about the body and skin that the engine only applies to its own
	// classes: a random head for a body of -1 (the scientist's four), and Luther's darker hands
	void ApplyBodyDefaults(EntityHandle self)
	{
		char classname[48] = {};
		api->GetEntityKeyValue_a(self, "classname", classname, sizeof(classname));
		EntityClassDefaults defaults = {};
		if (!api->GetEntityClassDefaults_a(classname, &defaults))
			return;
		unsigned seed = static_cast<unsigned>(self * 2654435761u) | 1u;
		int body = static_cast<int>(KeyFloat(self, "body", 0.0f));
		if (defaults.body >= 0)
			body = defaults.body;
		else if (body == -1)
			body = defaults.randomBodies > 0 ? static_cast<int>(NextRandom(seed) % static_cast<unsigned>(defaults.randomBodies)) : 0;
		SetKeyNumber(self, "body", static_cast<float>(body));
		if (defaults.flags & ENTITY_DEFAULTS_SCIENTIST_SKIN)
		{
			constexpr int kLutherHead = 2;
			SetKeyNumber(self, "skin", body == kLutherHead ? 1.0f : 0.0f);
		}
	}

	void MonsterSpawn(EntityHandle self)
	{
		char classname[48] = {};
		api->GetEntityKeyValue_a(self, "classname", classname, sizeof(classname));
		const MonsterDef* def = FindDef(classname);
		MonsterInstance* m = FindFree();
		if (!def || !m)
		{
			api->Print_a(def ? "Too many monsters: one was not started" : "Monster class without a description", SYS_WARNING);
			return;
		}
		*m = MonsterInstance();
		m->used = true;
		m->handle = self;
		m->def = def;
		strncpy_s(m->relationClass, def->relationClass, _TRUNCATE);
		if (def->hostileKey && def->hostileClass[0] != '\0' && KeyFloat(self, "hostile", 0.0f) != 0.0f)
			strncpy_s(m->relationClass, def->hostileClass, _TRUNCATE);
		m->random = static_cast<unsigned>(self * 2654435761u) | 1u;

		char model[sizeof(def->model)] = {};
		api->GetEntityKeyValue_a(self, "model", model, sizeof(model));
		if (model[0] == '\0')
			strncpy_s(model, def->model, _TRUNCATE);
		api->SetEntityModel_a(self, model);
		m->sequences = LoadSequences(model);
		m->bodyCount = ModelBodyCount(model);
		ApplyBodyDefaults(self);

		api->SetEntityKeyValue_a(self, "solid", "3"); // SOLID_SLIDEBOX
		api->SetEntityKeyValue_a(self, "movetype", "4"); // MOVETYPE_STEP: it moves itself
		char flags[32] = {};
		api->GetEntityKeyValue_a(self, "flags", flags, sizeof(flags));
		SetKeyNumber(self, "flags", static_cast<float>(static_cast<u32>(std::strtoul(flags, nullptr, 10)) | FL_MONSTER));
		char box[64];
		std::snprintf(box, sizeof(box), "%g %g %g", def->mins[0], def->mins[1], def->mins[2]);
		api->SetEntityKeyValue_a(self, "mins", box);
		std::snprintf(box, sizeof(box), "%g %g %g", def->maxs[0], def->maxs[1], def->maxs[2]);
		api->SetEntityKeyValue_a(self, "maxs", box);
		SetKeyNumber(self, "health", def->health);
		api->SetEntityKeyValue_a(self, "framerate", "1");
		api->SetEntityDamageHandlers_a(self, OnDamaged, OnKilled);
		if (def->canBeUsed)
			api->SetEntityUse_a(self, MonsterUse);
		if (def->armed)
		{
			// Starts with the weapon away and a full clip
			const PistolSettings& pistol = GuardPistol();
			m->weapon.phase = WeaponPhase::Holstered;
			m->weapon.clip = pistol.config.clipSize;
			m->weapon.reserve = pistol.config.reserveMax;
			if (def->holsteredBody >= 0 && def->holsteredBody < m->bodyCount)
				SetKeyNumber(self, "body", static_cast<float>(def->holsteredBody));
		}

		Vec3f origin = {}, angles = {};
		api->GetEntityOrigin_a(self, &origin);
		api->GetEntityAngles_a(self, &angles);
		m->mover.position[0] = origin.x;
		m->mover.position[1] = origin.y;
		m->mover.position[2] = origin.z;
		m->mover.yaw = angles.y;
		m->moverConfig.turnSpeed = def->turnSpeed;
		AiMath::Copy(m->moverConfig.mins, def->mins);
		AiMath::Copy(m->moverConfig.maxs, def->maxs);
		m->nextBrainTick = api->GetEntityTime_a() + (self % 10) * 0.01;
		m->lastThink = api->GetEntityTime_a();
		m->lastMovedTime = -1.0e9;
		m->lastSoundId = Ai_Sounds().LastId(); // noises from before it existed are not news
		PlayActivity(*m, Activity::Idle);
		m->activity = Activity::Idle;
		m->activityValid = true;
		api->SetEntityThink_a(self, MonsterThink, api->GetEntityTime_a() + kThinkInterval);
	}
}

// ---- Public ----

bool Monster_Register(const MonsterDef& def)
{
	if (g_defCount >= static_cast<int>(sizeof(g_defs) / sizeof(g_defs[0])) || def.classname[0] == '\0')
		return false;
	g_defs[g_defCount++] = &def;
	return api->RegisterEntityClass_a(def.classname, MonsterSpawn);
}

void Monster_Clear()
{
	for (MonsterInstance& m : g_monsters)
		m = MonsterInstance();
	g_corpseCount = 0;
	g_candidateCount = 0;
}

void Monster_FreeModels()
{
	for (int i = 0; i < g_modelCount; ++i)
	{
		if (g_models[i].handle != INVALID_HANDLE)
			api->FreeModel_a(g_models[i].handle);
		g_models[i] = ModelEntry();
	}
	g_modelCount = 0;
	for (MonsterInstance& m : g_monsters)
		m.sequences = nullptr;
}

void Monster_Purge()
{
	for (MonsterInstance& m : g_monsters)
	{
		if (m.used && !api->IsEntityValid_a(m.handle))
		{
			ForgetCorpse(m.handle);
			m = MonsterInstance();
		}
	}
}

void Monster_BeginTick(double)
{
	g_candidateCount = 0;
	const EntityHandle player = Ai_PlayerHandle();
	float origin[3];
	// notarget (the debug toggle) takes the player out of every monster's sight
	if (player != INVALID_HANDLE && !Ai_PlayerDead() && !Ai_NoTarget() && GetOrigin(player, origin))
	{
		const float feet[3] = { origin[0], origin[1], origin[2] - kPlayerFeetBelowOrigin };
		SetCandidate(g_candidates[g_candidateCount++], player, feet, origin, "player", nullptr);
	}
	for (MonsterInstance& m : g_monsters)
	{
		if (!m.used || m.dead || g_candidateCount > kMaxMonsters)
			continue;
		const float center[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + (m.def->mins[2] + m.def->maxs[2]) * 0.5f };
		SetCandidate(g_candidates[g_candidateCount++], m.handle, m.mover.position, center, m.relationClass, &m);
	}
}

void Monster_ConfigChanged()
{
	// The turn speed is copied into the mover when a monster spawns; the rest is read from the
	// definition each time
	for (MonsterInstance& m : g_monsters)
	{
		if (m.used && m.def)
			m.moverConfig.turnSpeed = m.def->turnSpeed;
	}
}

u32 Monster_DebugSlotCount()
{
	return static_cast<u32>(kMaxMonsters);
}

bool Monster_DebugInfo(u32 slot, MonsterDebugInfo* out)
{
	if (slot >= static_cast<u32>(kMaxMonsters) || !out)
		return false;
	const MonsterInstance& m = g_monsters[slot];
	if (!m.used || !m.def || !api->IsEntityValid_a(m.handle))
		return false;
	*out = MonsterDebugInfo();
	const double now = Ai_Now();
	out->handle = m.handle;
	out->enemy = api->IsEntityValid_a(m.enemy) ? m.enemy : INVALID_HANDLE;
	strncpy_s(out->classname, m.def->classname, _TRUNCATE);
	strncpy_s(out->mood, Brain_MoodName(m.brain.mood), _TRUNCATE);
	strncpy_s(out->intent, Brain_IntentName(m.brain.intent), _TRUNCATE);
	out->health = KeyFloat(m.handle, "health", 0.0f);
	out->memoryAge = m.memory.valid ? static_cast<float>(Memory_Age(m.memory, now)) : -1.0f;
	out->heardAge = m.heardTime > -1.0e8 ? static_cast<float>(now - m.heardTime) : -1.0f;
	out->eyeHeight = m.def->sense.eyeHeight;
	out->viewRange = m.def->sense.viewRange;
	out->fieldOfView = m.def->sense.fieldOfView;
	out->hearingScale = m.def->sense.hearingScale;
	out->occludedHearing = m.def->sense.occludedHearing;
	out->enemyVisible = m.enemyVisible ? 1u : 0u;
	out->scripted = m.scripted ? 1u : 0u;
	out->dead = m.dead ? 1u : 0u;
	float enemyOrigin[3];
	if (out->enemy != INVALID_HANDLE && GetOrigin(out->enemy, enemyOrigin))
		out->enemyDistance = AiMath::Distance(m.mover.position, enemyOrigin);
	return true;
}

int Monster_Count()
{
	int count = 0;
	for (const MonsterInstance& m : g_monsters)
		count += m.used ? 1 : 0;
	return count;
}

const MonsterInstance* Monster_At(int index)
{
	return index >= 0 && index < kMaxMonsters && g_monsters[index].used ? &g_monsters[index] : nullptr;
}

MonsterInstance* Monster_Find(EntityHandle handle)
{
	for (MonsterInstance& m : g_monsters)
	{
		if (m.used && m.handle == handle)
			return &m;
	}
	return nullptr;
}

bool Monster_SetScripted(EntityHandle handle, bool scripted)
{
	MonsterInstance* m = Monster_Find(handle);
	if (!m || m->dead)
		return false;
	m->scripted = scripted;
	if (scripted)
	{
		Mover_ClearPath(m->mover);
		m->hasPathGoal = false;
		m->hitPending = false;
	}
	m->activityValid = false;
	return true;
}

const char* Monster_ClassOf(EntityHandle handle)
{
	if (handle == INVALID_HANDLE)
		return "";
	if (handle == Ai_PlayerHandle())
		return "player";
	const MonsterInstance* m = Monster_Find(handle);
	return m ? m->relationClass : "";
}

bool Monster_PlayerUse()
{
	const EntityHandle player = Ai_PlayerHandle();
	ViewInfo view = {};
	if (player == INVALID_HANDLE || Ai_PlayerDead() || !api->GetView_a(&view))
		return false;
	UseCandidate candidates[kMaxMonsters];
	int count = 0;
	for (const MonsterInstance& m : g_monsters)
	{
		if (!m.used || m.dead || !m.def->canBeUsed || count >= kMaxMonsters)
			continue;
		// A hostile or hurt-and-angry person does not come along
		if (Relation_Effective(Ai_Relations(), m.relationClass, "player", m.grudges, player) != Relation::Ally)
			continue;
		UseCandidate& c = candidates[count++];
		c.id = m.handle;
		c.center[0] = m.mover.position[0];
		c.center[1] = m.mover.position[1];
		// The upper body: a player looks at a person's chest or face, not at the middle of their box
		c.center[2] = m.mover.position[2] + m.def->mins[2] + (m.def->maxs[2] - m.def->mins[2]) * 0.75f;
		c.usable = true;
	}
	const float eye[3] = { view.eye.x, view.eye.y, view.eye.z };
	const float forward[3] = { view.forward.x, view.forward.y, view.forward.z };
	const int picked = Follow_PickUseTarget(Ai_World(), eye, forward, candidates, count);
	if (picked < 0)
		return false;
	api->UseEntity_a(candidates[picked].id, player, player, USE_TOGGLE, 0.0f);
	return true;
}

void Monster_DebugDraw(bool senses, bool paths)
{
	const double now = Ai_Now();
	for (const MonsterInstance& m : g_monsters)
	{
		if (!m.used || m.dead)
			continue;
		const MonsterDef& def = *m.def;
		const float eyeZ = m.mover.position[2] + def.sense.eyeHeight;
		const Vec3f eye = { m.mover.position[0], m.mover.position[1], eyeZ };
		if (senses)
		{
			// The view cone, shortened so it stays readable; yellow, red once it has an enemy in sight
			const float length = std::min(def.sense.viewRange, 384.0f);
			const float half = def.sense.fieldOfView * 0.5f;
			const bool alarmed = m.enemyVisible;
			const float r = 1.0f, g = alarmed ? 0.15f : 0.9f, b = 0.1f;
			if (def.sense.fieldOfView < 359.0f)
			{
				for (int side = -1; side <= 1; side += 2)
				{
					float edge[3];
					AiMath::YawVector(m.mover.yaw + half * side, edge);
					Ai_DebugLine(eye, { eye.x + edge[0] * length, eye.y + edge[1] * length, eyeZ }, r, g, b);
				}
			}
			float forward[3];
			AiMath::YawVector(m.mover.yaw, forward);
			Ai_DebugLine(eye, { eye.x + forward[0] * length * 0.5f, eye.y + forward[1] * length * 0.5f, eyeZ }, r, g, b);
			if (m.enemyVisible)
				Ai_DebugLine(eye, { m.enemyFeet[0], m.enemyFeet[1], m.enemyFeet[2] + 36.0f }, 1.0f, 0.1f, 0.1f);
			// Where the enemy was last seen: a cross, orange
			if (m.memory.valid && !m.enemyVisible)
			{
				const Vec3f p = ToVec(m.memory.position);
				Ai_DebugLine({ p.x - 12, p.y, p.z + 4 }, { p.x + 12, p.y, p.z + 4 }, 1.0f, 0.5f, 0.0f);
				Ai_DebugLine({ p.x, p.y - 12, p.z + 4 }, { p.x, p.y + 12, p.z + 4 }, 1.0f, 0.5f, 0.0f);
				Ai_DebugLine({ p.x, p.y, p.z }, { p.x, p.y, p.z + 40 }, 1.0f, 0.5f, 0.0f);
			}
			// The last noise heard, for two seconds: a ring, blue
			if (now - m.heardTime < 2.0)
			{
				const Vec3f c = ToVec(m.heardPosition);
				for (int i = 0; i < 12; ++i)
				{
					const float a0 = static_cast<float>(i) * AiMath::kPi / 6.0f, a1 = static_cast<float>(i + 1) * AiMath::kPi / 6.0f;
					Ai_DebugLine({ c.x + std::cos(a0) * 24, c.y + std::sin(a0) * 24, c.z }, { c.x + std::cos(a1) * 24, c.y + std::sin(a1) * 24, c.z }, 0.2f, 0.4f, 1.0f);
				}
			}
		}
		if (paths && Mover_HasTarget(m.mover))
		{
			// The rest of the path, cyan, from where the monster stands
			Vec3f previous = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + 8.0f };
			for (int i = m.mover.pathIndex; i < m.mover.path.count; ++i)
			{
				const Vec3f next = { m.mover.path.points[i][0], m.mover.path.points[i][1], m.mover.path.points[i][2] + 8.0f };
				Ai_DebugLine(previous, next, 0.1f, 0.9f, 1.0f);
				Ai_DebugLine({ next.x, next.y, next.z }, { next.x, next.y, next.z + 16.0f }, 0.1f, 0.9f, 1.0f);
				previous = next;
			}
		}
	}
}

// ---- Scripted sequences ----
//
// The engine's script entities hold a monster through these (EngineAPI::SetScriptActorOps_a). While a
// monster is held its brain is off (the scripted mood); the script walks it, turns it and picks its
// animation, and gives it back when it is over.

namespace
{
	MonsterInstance* ScriptActor(EntityHandle handle)
	{
		MonsterInstance* m = Monster_Find(handle);
		return m && api->IsEntityValid_a(handle) ? m : nullptr;
	}

	bool ScriptIsActor(EntityHandle handle)
	{
		return Monster_Find(handle) != nullptr;
	}

	bool ScriptClaim(EntityHandle handle, EntityHandle script, u32 flags)
	{
		MonsterInstance* m = ScriptActor(handle);
		if (!m || m->dead || m->leap.active)
			return false;
		if (m->scripted)
		{
			// Held already: by this script that is fine, by another that still exists it is not. A
			// script that was removed let go of nothing, so its monster is free again.
			if (m->script.owner == script)
				return true;
			if (m->script.owner != INVALID_HANDLE && api->IsEntityValid_a(m->script.owner))
				return false;
		}
		if (!(flags & SCRIPT_ACTOR_OVERRIDE_AI) && m->brain.mood == Mood::Combat)
			return false;
		m->script = ScriptHold();
		m->script.owner = script;
		m->script.noInterruption = (flags & SCRIPT_ACTOR_NO_INTERRUPTION) != 0;
		m->busyUntil = 0.0;
		m->hitPending = false;
		return Monster_SetScripted(handle, true);
	}

	void ScriptRelease(EntityHandle handle, EntityHandle script, bool leaveCorpse)
	{
		MonsterInstance* m = ScriptActor(handle);
		if (!m || m->script.owner != script)
			return;
		const bool hurt = m->script.hurt;
		m->script = ScriptHold();
		Mover_ClearPath(m->mover);
		m->hasPathGoal = false;
		m->scripted = false;
		m->activityValid = false;
		if (m->dead)
			return;
		if (leaveCorpse)
		{
			// It stays in the last pose of the action: a body that cannot be hurt or bumped into
			m->dead = true;
			m->corpseFadeStart = 0.0;
			Follow_Drop(m->follow);
			BrainInputs in;
			in.now = api->GetEntityTime_a();
			in.dead = true;
			Brain_Think(m->brain, m->def->brain, in);
			api->SetEntityKeyValue_a(handle, "solid", "0");
			api->SetEntityKeyValue_a(handle, "takedamage", "0");
			api->SetEntityKeyValue_a(handle, "deadflag", "1");
			RegisterCorpse(handle);
			return;
		}
		// It decides again at the next brain tick; being hurt meanwhile is not forgotten
		m->nextBrainTick = 0.0;
		m->damaged = hurt;
	}

	bool ScriptIsAlive(EntityHandle handle)
	{
		const MonsterInstance* m = ScriptActor(handle);
		return m && !m->dead && KeyFloat(handle, "health", 0.0f) > 0.0f;
	}

	bool ScriptTakeHurt(EntityHandle handle)
	{
		MonsterInstance* m = ScriptActor(handle);
		if (!m)
			return false;
		const bool hurt = m->script.hurt;
		m->script.hurt = false;
		return hurt;
	}

	bool ScriptMoveTo(EntityHandle handle, Vec3f goal, bool run)
	{
		MonsterInstance* m = ScriptActor(handle);
		if (!m || !m->scripted)
			return false;
		m->script.moving = true;
		m->script.run = run;
		m->script.arrived = false;
		m->script.failed = false;
		m->script.turning = false;
		m->script.stuckEvents = 0;
		m->script.goal[0] = goal.x;
		m->script.goal[1] = goal.y;
		m->script.goal[2] = goal.z;
		Mover_ClearPath(m->mover);
		m->hasPathGoal = false;
		m->nextRepath = 0.0;
		return true;
	}

	i32 ScriptMoveState(EntityHandle handle)
	{
		const MonsterInstance* m = ScriptActor(handle);
		if (!m || m->script.failed)
			return SCRIPT_ACTOR_MOVE_FAILED;
		return m->script.arrived ? SCRIPT_ACTOR_MOVE_ARRIVED : SCRIPT_ACTOR_MOVE_BUSY;
	}

	bool ScriptTurnTo(EntityHandle handle, f32 yaw)
	{
		MonsterInstance* m = ScriptActor(handle);
		if (!m)
			return true;
		m->script.moving = false;
		if (std::fabs(AiMath::NormalizeAngle(yaw - m->mover.yaw)) <= kScriptFacingTolerance)
		{
			m->script.turning = false;
			return true;
		}
		m->script.turning = true;
		m->script.faceYaw = yaw;
		return false;
	}

	void ScriptPlace(EntityHandle handle, Vec3f origin, f32 yaw)
	{
		MonsterInstance* m = ScriptActor(handle);
		if (!m)
			return;
		m->script.moving = false;
		m->script.turning = false;
		Mover_ClearPath(m->mover);
		m->hasPathGoal = false;
		m->mover.position[0] = origin.x;
		m->mover.position[1] = origin.y;
		m->mover.position[2] = origin.z;
		m->mover.yaw = yaw;
		m->mover.fallSpeed = 0.0f;
		api->SetEntityOrigin_a(handle, origin);
		api->SetEntityAngles_a(handle, { 0.0f, yaw, 0.0f });
	}

	f32 ScriptPlay(EntityHandle handle, const char* name)
	{
		MonsterInstance* m = ScriptActor(handle);
		if (!m || !m->sequences)
			return -1.0f;
		const int index = Sequences_Find(*m->sequences, name);
		if (index < 0)
			return -1.0f;
		m->script.moving = false;
		m->script.turning = false;
		PlaySequence(*m, index);
		m->activityValid = false;
		return Sequences_Duration(*m->sequences, index);
	}

	const ScriptActorOps g_scriptOps = {
		ScriptIsActor, ScriptClaim, ScriptRelease, ScriptIsAlive, ScriptTakeHurt,
		ScriptMoveTo, ScriptMoveState, ScriptTurnTo, ScriptPlace, ScriptPlay,
	};
}

void Monster_RegisterScriptOps()
{
	if (api->SetScriptActorOps_a)
		api->SetScriptActorOps_a(&g_scriptOps);
}
