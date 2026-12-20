#include "Monster.h"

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
	constexpr float kFlinchChance = 0.35f;        // a smaller hit than flinchDamage still sometimes flinches
	constexpr float kFadeSeconds = 1.5f;
	constexpr float kFacingToleranceDegrees = 25.0f;
	constexpr float kPathRefreshDistance = 48.0f;  // the goal moved this far: find a new path
	constexpr double kPathRefreshSeconds = 0.5;
	constexpr double kAnimationHoldSeconds = 0.2;  // stands still this long before the idle plays
	constexpr float kNeighbourReach = 120.0f;
	constexpr float kArriveInvestigate = 48.0f;
	constexpr float kGoalDropDistance = 256.0f; // how far below a goal the floor is looked for
	constexpr unsigned kEntityIndexMask = 8191; // an entity handle's slot number, for the log

	MonsterDef g_defs[16];
	int g_defCount = 0;
	MonsterInstance g_monsters[kMaxMonsters];

	// Sequence lists, one per model path, kept while the game runs
	struct ModelEntry
	{
		char path[96] = {};
		ModelHandle handle = INVALID_HANDLE;
		SequenceTable table;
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
			if (_stricmp(g_defs[i].classname, classname) == 0)
				return &g_defs[i];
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
			for (u32 i = 0; i < info.sequenceCount; ++i)
			{
				ModelSequenceInfo sequence = {};
				if (api->GetModelSequenceInfo_a(model, i, &sequence))
					entry.table.Add(sequence.name, static_cast<int>(sequence.frameCount), sequence.fps, sequence.looping != 0);
			}
		}
		return &entry.table;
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
			if (Relation_Effective(Ai_Relations(), def.relationClass, c.relationClass, m.grudges, c.handle) != Relation::Enemy)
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
				if (Relation_Effective(Ai_Relations(), def.relationClass, sourceClass, m.grudges, event.source) != Relation::Enemy)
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
		m.damaged = false;

		const BrainDecision decision = Brain_Think(m.brain, def.brain, in);
		LogDecision(m, decision);

		switch (decision.intent)
		{
		case Intent::Chase:
			RequestPath(m, m.memory.position, now);
			break;
		case Intent::Investigate:
			RequestPath(m, m.brain.investigatePosition, now);
			break;
		case Intent::Flee:
		{
			float goal[3];
			if (!Mover_HasTarget(m.mover) && FleeGoal(m, goal))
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
		const float center[3] = { feet[0], feet[1], feet[2] + 36.0f };
		const float from[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + def.sense.eyeHeight };
		float toward[3] = { center[0] - from[0], center[1] - from[1], center[2] - from[2] };
		const float length = AiMath::Length(toward);
		if (length < 1e-3f)
			return;
		for (float& v : toward)
			v /= length;

		DamageInfo info = {};
		info.attacker = m.handle;
		info.inflictor = m.handle;
		info.amount = def.attack.damage;
		info.direction = ToVec(toward);
		info.knockback = def.attack.knockback;
		if (def.attack.kind == AttackKind::Melee)
		{
			if (AiMath::Distance2D(m.mover.position, feet) > def.attack.range + 24.0f || std::fabs(m.mover.position[2] - feet[2]) > 72.0f)
				return; // it moved out of reach during the swing
			info.kind = DAMAGEKIND_MELEE;
			info.point = ToVec(center);
			info.hitGroup = HITGROUP_CHEST;
			api->DamageEntity_a(m.enemy, &info);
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
			Ai_EmitSound(SoundKind::Combat, ToVec(from), kCombatRadius, m.handle);
			if (!api->TraceBullet_a(ToVec(from), ToVec(end), m.handle, &hit) || hit.trace.fraction >= 1.0f || hit.trace.hitEntity != m.enemy)
				return;
			info.kind = DAMAGEKIND_BULLET;
			info.point = hit.trace.endPos;
			info.hitGroup = hit.hitGroup;
			api->DamageEntity_a(m.enemy, &info);
		}
		(void)now;
	}

	void StartAttack(MonsterInstance& m, double now)
	{
		const MonsterDef& def = *m.def;
		const float length = PlayActivity(m, Activity::Attack);
		m.nextAttack = now + def.attack.interval;
		m.hitTime = now + def.attack.delay;
		m.hitPending = true;
		m.busyUntil = now + std::max(length, def.attack.delay + 0.05f);
		Mover_ClearPath(m.mover);
		m.hasPathGoal = false;
		if (def.attack.kind == AttackKind::Melee)
			Ai_EmitSound(SoundKind::Combat, ToVec(m.mover.position), kCombatRadius * 0.5f, m.handle);
	}

	// ---- Walking ----

	void Locomote(MonsterInstance& m, double now, float dt)
	{
		const MonsterDef& def = *m.def;
		const bool busy = now < m.busyUntil;
		if (m.hitPending && now >= m.hitTime)
			ApplyAttack(m, now);

		float speed = 0.0f;
		bool running = false;
		float faceYaw = std::nanf("");
		const Intent intent = m.brain.intent;
		if (!busy && !m.scripted)
		{
			if (intent == Intent::Chase || intent == Intent::Flee)
			{
				speed = def.runSpeed;
				running = true;
			}
			else if (intent == Intent::Investigate)
				speed = def.walkSpeed;
		}
		// Face the enemy while fighting or while it is in sight and the monster is deciding
		if (m.enemyVisible && (intent == Intent::Attack || (m.brain.mood == Mood::Alert && intent == Intent::Stand)))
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

		const float before[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] };
		const float yawBefore = m.mover.yaw;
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
		}
		if (result.arrived)
			m.hasPathGoal = false;

		if (!m.scripted && !busy)
		{
			// Attack when it has the enemy in reach and faces it
			if (intent == Intent::Attack && def.attack.kind != AttackKind::None && m.enemyVisible && now >= m.nextAttack &&
				std::fabs(AiMath::NormalizeAngle(AiMath::YawTo(m.mover.position, m.enemyFeet) - m.mover.yaw)) <= kFacingToleranceDegrees)
				StartAttack(m, now);
			else
				UpdateLoopingAnimation(m, now, running);
		}
		else if (!busy)
		{
			m.activityValid = false; // a script has the animation: choose again once it lets go
		}

		if (m.mover.position[0] != before[0] || m.mover.position[1] != before[1] || m.mover.position[2] != before[2])
			api->SetEntityOrigin_a(m.handle, ToVec(m.mover.position));
		if (m.mover.yaw != yawBefore)
			api->SetEntityAngles_a(m.handle, { 0.0f, m.mover.yaw, 0.0f });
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
		m->damaged = true;
		// Whoever hurt it is remembered where it stood, and held against it if the table says so
		if (info->attacker != INVALID_HANDLE && info->attacker != self && api->IsEntityValid_a(info->attacker))
		{
			Relation_Attacked(Ai_Relations(), def.relationClass, Monster_ClassOf(info->attacker), info->attacker, m->grudges);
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
		Ai_EmitSound(SoundKind::Combat, ToVec(m->mover.position), kCombatRadius * 0.4f, self);

		// A big hit, or sometimes a small one, interrupts it for the length of a flinch
		const bool alive = KeyFloat(self, "health", 0.0f) > 0.0f;
		if (alive && now >= m->nextFlinch && !m->scripted &&
			(applied >= def.flinchDamage || RandomUnit(m->random) < kFlinchChance))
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
		Mover_ClearPath(m->mover);
		BrainInputs in;
		in.now = now;
		in.dead = true;
		Brain_Think(m->brain, def.brain, in);
		const float length = PlayActivity(*m, Activity::Die, info ? info->hitGroup : HITGROUP_GENERIC);
		m->deathEnd = now + length;
		m->corpseFadeStart = def.corpseSeconds > 0.0f ? now + length + def.corpseSeconds : 0.0;
		// A body does not block anyone and cannot be shot at again
		api->SetEntityKeyValue_a(self, "solid", "0");
		Ai_EmitSound(SoundKind::Combat, ToVec(m->mover.position), kCombatRadius * 0.6f, self);
		RegisterCorpse(self);
		if (Ai_DebugLog())
		{
			char text[128];
			std::snprintf(text, sizeof(text), "AI %s died, hit group %d, %.2f second death animation", def.classname, info ? info->hitGroup : 0, length);
			api->Print_a(text, SYS_OK);
		}
	}

	// ---- Spawning ----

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
		m->random = static_cast<unsigned>(self * 2654435761u) | 1u;

		char model[sizeof(def->model)] = {};
		api->GetEntityKeyValue_a(self, "model", model, sizeof(model));
		if (model[0] == '\0')
			strncpy_s(model, def->model, _TRUNCATE);
		api->SetEntityModel_a(self, model);
		m->sequences = LoadSequences(model);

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
	g_defs[g_defCount++] = def;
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
	if (player != INVALID_HANDLE && !Ai_PlayerDead() && GetOrigin(player, origin))
	{
		const float feet[3] = { origin[0], origin[1], origin[2] - kPlayerFeetBelowOrigin };
		SetCandidate(g_candidates[g_candidateCount++], player, feet, origin, "player", nullptr);
	}
	for (MonsterInstance& m : g_monsters)
	{
		if (!m.used || m.dead || g_candidateCount > kMaxMonsters)
			continue;
		const float center[3] = { m.mover.position[0], m.mover.position[1], m.mover.position[2] + (m.def->mins[2] + m.def->maxs[2]) * 0.5f };
		SetCandidate(g_candidates[g_candidateCount++], m.handle, m.mover.position, center, m.def->relationClass, &m);
	}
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
	return m ? m->def->relationClass : "";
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
