// Test for the monster AI (Game/Ai*.cpp), compiled from the game's own sources and run without the
// engine, a window or files: the relationship table, what a monster sees and hears, the brain's
// moods and intents, picking animations by name, the walking graph with its path queries, and the
// walking itself (turning, gravity, steps, steering round other monsters). The worlds are made of
// a few boxes (BoxWorld below). With a map argument the walking graph is also built on that map's
// real collision hulls (tools/make_test_bsp.py --ai-map writes test_ai.bsp).
//
// Usage: AiTest [test_ai.bsp [test_box.bsp]]
// Exit code 0 = every check passed.

#include "../../Game/AiBrain.h"
#include "../../Game/AiMover.h"
#include "../../Game/AiNav.h"
#include "../../Game/AiPerception.h"
#include "../../Game/AiRelations.h"
#include "../../Game/AiSequences.h"
#include "../../Game/AiWorld.h"

#include "BspGS.h"
#include "Collision.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;
	int g_checks = 0;

#define CHECK(cond) \
	do { ++g_checks; if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	// ---- A world of boxes ----

	struct Box3
	{
		float mins[3];
		float maxs[3];
	};

	// Solid boxes; the floor is a box too. A trace moves a box through them by growing every solid by
	// the box's size and sending a point through the result, the way the map's clip hulls work.
	struct BoxWorld
	{
		std::vector<Box3> solids;
		void Add(float x0, float y0, float z0, float x1, float y1, float z1) { solids.push_back({ { x0, y0, z0 }, { x1, y1, z1 } }); }
	};

	void BoxTrace(void* user, const float start[3], const float end[3], const float mins[3], const float maxs[3], AiTrace& out)
	{
		const BoxWorld& world = *static_cast<BoxWorld*>(user);
		out = AiTrace();
		for (int i = 0; i < 3; ++i)
			out.endPos[i] = end[i];
		float dir[3];
		for (int i = 0; i < 3; ++i)
			dir[i] = end[i] - start[i];
		float best = 1.0f;
		float bestNormal[3] = { 0.0f, 0.0f, 1.0f };
		for (const Box3& solid : world.solids)
		{
			float lo[3], hi[3];
			for (int i = 0; i < 3; ++i)
			{
				lo[i] = solid.mins[i] - maxs[i];
				hi[i] = solid.maxs[i] - mins[i];
			}
			bool inside = true;
			for (int i = 0; i < 3; ++i)
				inside = inside && start[i] > lo[i] + 1e-4f && start[i] < hi[i] - 1e-4f;
			if (inside)
			{
				out.startSolid = true;
				out.fraction = 0.0f;
				for (int i = 0; i < 3; ++i)
					out.endPos[i] = start[i];
				return;
			}
			float tEnter = -1e9f, tExit = 1.0f; // a start that touches a surface and moves into it enters at 0
			int axisHit = -1;
			float sign = 0.0f;
			bool miss = false;
			for (int i = 0; i < 3 && !miss; ++i)
			{
				if (std::fabs(dir[i]) < 1e-9f)
				{
					if (start[i] <= lo[i] || start[i] >= hi[i])
						miss = true;
					continue;
				}
				float t0 = (lo[i] - start[i]) / dir[i];
				float t1 = (hi[i] - start[i]) / dir[i];
				float s = -1.0f; // entering through the low side: the surface faces -axis
				if (t0 > t1)
				{
					std::swap(t0, t1);
					s = 1.0f;
				}
				if (t0 > tEnter)
				{
					tEnter = t0;
					axisHit = i;
					sign = s;
				}
				tExit = std::min(tExit, t1);
				if (tEnter > tExit)
					miss = true;
			}
			if (miss || axisHit < 0 || tEnter < -1e-5f || tEnter >= best)
				continue;
			best = tEnter;
			bestNormal[0] = bestNormal[1] = bestNormal[2] = 0.0f;
			bestNormal[axisHit] = sign;
		}
		if (best < 1.0f)
		{
			// Stop a little short of the surface so the next trace does not start in it
			const float length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
			const float back = length > 0.0f ? 0.03125f / length : 0.0f;
			out.fraction = std::max(0.0f, best - back);
			for (int i = 0; i < 3; ++i)
			{
				out.endPos[i] = start[i] + dir[i] * out.fraction;
				out.normal[i] = bestNormal[i];
			}
		}
	}

	void BoxLine(void* user, const float start[3], const float end[3], AiTrace& out)
	{
		const float zero[3] = {};
		BoxTrace(user, start, end, zero, zero, out);
	}

	AiWorld MakeWorld(BoxWorld& boxes)
	{
		AiWorld world;
		world.user = &boxes;
		world.traceBox = BoxTrace;
		world.traceLine = BoxLine;
		return world;
	}

	// A room 800 x 400 with a floor at z = 0 and a ceiling at 128
	void AddRoom(BoxWorld& boxes)
	{
		boxes.Add(-1000, -1000, -100, 1000, 1000, 0);   // floor
		boxes.Add(-1000, -1000, 128, 1000, 1000, 300);  // ceiling
		boxes.Add(-1000, -1000, 0, -400, 1000, 128);    // west
		boxes.Add(400, -1000, 0, 1000, 1000, 128);      // east
		boxes.Add(-400, -1000, 0, 400, -200, 128);      // south
		boxes.Add(-400, 200, 0, 400, 1000, 128);        // north
	}

	const float kBoundsMin[3] = { -400.0f, -200.0f, 0.0f };
	const float kBoundsMax[3] = { 400.0f, 200.0f, 128.0f };

	// ---- Relationships ----

	void TestRelations()
	{
		RelationTable table;
		CHECK(table.Get("a", "b") == Relation::Neutral); // nothing known
		CHECK(table.Get("a", "a") == Relation::Ally);    // a class is its own ally by default
		CHECK(table.Set("Guard", "Player", Relation::Ally, true));
		CHECK(table.Get("guard", "PLAYER") == Relation::Ally); // names ignore case
		CHECK(table.Get("player", "guard") == Relation::Neutral); // and a rule is one way
		CHECK(table.TurnsHostile("guard", "player"));
		CHECK(!table.TurnsHostile("player", "guard"));

		// Precedence: the pair, then (from, *), then (*, to), then (*, *)
		table.Set("zombie", "*", Relation::Enemy);
		table.Set("*", "scientist", Relation::Ally);
		table.Set("*", "*", Relation::Neutral);
		table.Set("zombie", "headcrab", Relation::Ally);
		CHECK(table.Get("zombie", "headcrab") == Relation::Ally);
		CHECK(table.Get("zombie", "scientist") == Relation::Enemy); // (zombie, *) beats (*, scientist)
		CHECK(table.Get("guard", "scientist") == Relation::Ally);
		CHECK(table.Get("guard", "cow") == Relation::Neutral);
		CHECK(table.Get("zombie", "zombie") == Relation::Ally); // a "*" rule never turns a class on itself
		// Setting a pair again replaces it
		CHECK(table.Set("zombie", "headcrab", Relation::Enemy));
		CHECK(table.Get("zombie", "headcrab") == Relation::Enemy);
		const int before = table.RuleCount();
		table.Set("zombie", "headcrab", Relation::Enemy);
		CHECK(table.RuleCount() == before);
		// Bad names
		CHECK(!table.Set("", "x", Relation::Ally));
		CHECK(!table.Set("x", nullptr, Relation::Ally));
		CHECK(!table.Set("a_class_name_that_is_much_too_long_to_keep", "x", Relation::Ally));
		// Full table
		RelationTable full;
		bool allAdded = true;
		for (int i = 0; i < kRelationMaxRules; ++i)
		{
			char name[16];
			std::snprintf(name, sizeof(name), "c%d", i);
			allAdded = allAdded && full.Set(name, "x", Relation::Enemy);
		}
		CHECK(allAdded);
		CHECK(!full.Set("overflow", "x", Relation::Enemy));
		CHECK(full.Get("c5", "x") == Relation::Enemy);

		// Turning hostile after being attacked: only that attacker, and only where the table says so
		RelationTable people;
		Relations_SetDefaults(people);
		GrudgeList grudges;
		CHECK(people.Get("guard", "player") == Relation::Ally);
		CHECK(Relation_Effective(people, "guard", "player", grudges, 7) == Relation::Ally);
		CHECK(Relation_Attacked(people, "guard", "player", 7, grudges));
		CHECK(Relation_Effective(people, "guard", "player", grudges, 7) == Relation::Enemy);
		CHECK(Relation_Effective(people, "guard", "player", grudges, 8) == Relation::Ally); // another party is not held to it
		CHECK(!Relation_Attacked(people, "guard", "player", 7, grudges)); // already held
		CHECK(!Relation_Attacked(people, "zombie", "guard", 9, grudges)); // no "turns hostile" rule: nothing to record
		CHECK(!Relation_Attacked(people, "guard", "player", 0, grudges)); // an unknown attacker
		// A full grudge list forgets the oldest
		GrudgeList small;
		for (unsigned id = 1; id <= GrudgeList::kCapacity + 2; ++id)
			small.Add(id);
		CHECK(small.count == GrudgeList::kCapacity && !small.Has(1) && !small.Has(2) && small.Has(GrudgeList::kCapacity + 2));
		// The defaults
		CHECK(people.Get("zombie", "player") == Relation::Enemy);
		CHECK(people.Get("headcrab", "zombie") == Relation::Ally);
		CHECK(people.Get("scientist", "zombie") == Relation::Enemy);
		CHECK(people.Get("scientist", "guard") == Relation::Ally);

		// The text form
		RelationTable parsed;
		int rejected = 0;
		const int added = Relations_Parse(parsed,
			"# who likes whom\n"
			"guard player ally hostile   // forgives nothing\n"
			"zombie * enemy\r\n"
			"\n"
			"bad line\n"
			"guard player maybe\n"
			"a b ally hostile extra\n"
			"cow barn neutral\n", &rejected);
		CHECK(added == 3 && rejected == 3);
		CHECK(parsed.Get("guard", "player") == Relation::Ally && parsed.TurnsHostile("guard", "player"));
		CHECK(parsed.Get("zombie", "anything") == Relation::Enemy);
		CHECK(parsed.Get("cow", "barn") == Relation::Neutral);
		CHECK(Relations_Parse(parsed, nullptr, &rejected) == 0 && rejected == 0);
	}

	// ---- Senses ----

	void TestSight()
	{
		SenseConfig sense;
		sense.fieldOfView = 120.0f; // 60 degrees each side
		sense.viewRange = 500.0f;
		const float eye[3] = { 0.0f, 0.0f, 64.0f };
		const float ahead[3] = { 200.0f, 0.0f, 64.0f };
		const float side50[3] = { 200.0f * std::cos(50.0f * AiMath::kPi / 180.0f), 200.0f * std::sin(50.0f * AiMath::kPi / 180.0f), 64.0f };
		const float side70[3] = { 200.0f * std::cos(70.0f * AiMath::kPi / 180.0f), 200.0f * std::sin(70.0f * AiMath::kPi / 180.0f), 64.0f };
		const float behind[3] = { -200.0f, 0.0f, 64.0f };
		CHECK(Perception_InCone(eye, 0.0f, 120.0f, ahead));
		CHECK(Perception_InCone(eye, 0.0f, 120.0f, side50));
		CHECK(!Perception_InCone(eye, 0.0f, 120.0f, side70));
		CHECK(!Perception_InCone(eye, 0.0f, 120.0f, behind));
		CHECK(Perception_InCone(eye, 180.0f, 120.0f, behind));   // turned round
		CHECK(Perception_InCone(eye, -170.0f, 120.0f, behind));  // angles wrap
		CHECK(Perception_InCone(eye, 0.0f, 360.0f, behind));     // all round
		CHECK(Perception_InCone(eye, 0.0f, 120.0f, eye));        // on top of the eye

		BoxWorld boxes;
		AddRoom(boxes);
		const AiWorld world = MakeWorld(boxes);
		CHECK(Perception_CanSee(sense, world, eye, 0.0f, ahead));
		CHECK(!Perception_CanSee(sense, world, eye, 0.0f, behind));
		const float far[3] = { 600.0f, 0.0f, 64.0f };
		CHECK(!Perception_CanSee(sense, world, eye, 0.0f, far)); // out of range (and the room ends at 400)
		const float edgeOfRange[3] = { 390.0f, 0.0f, 64.0f };
		CHECK(Perception_CanSee(sense, world, eye, 0.0f, edgeOfRange));
		boxes.Add(100, -50, 0, 120, 50, 128); // a wall between
		CHECK(!Perception_CanSee(sense, world, eye, 0.0f, ahead));
		// A low barrier does not hide a head above it
		BoxWorld low;
		AddRoom(low);
		low.Add(100, -50, 0, 120, 50, 40);
		const AiWorld lowWorld = MakeWorld(low);
		CHECK(Perception_CanSee(sense, lowWorld, eye, 0.0f, ahead));
		const float feet[3] = { 200.0f, 0.0f, 10.0f };
		CHECK(!Perception_CanSee(sense, lowWorld, eye, 0.0f, feet));
		// A world that cannot trace lines sees everything in range
		AiWorld blind;
		CHECK(Perception_LineClear(blind, eye, far));
	}

	void TestHearing()
	{
		SenseConfig sense;
		SoundBus bus;
		const float origin[3] = { 100.0f, 0.0f, 0.0f };
		const float ear[3] = { 0.0f, 0.0f, 64.0f };
		CHECK(bus.Emit(SoundKind::Gunshot, origin, 0.0f, 1.0, 5) == 0); // nothing to hear
		const unsigned id = bus.Emit(SoundKind::Footstep, origin, 200.0f, 1.0, 5);
		CHECK(id == 1 && bus.LastId() == 1);
		SoundEvent event;
		bus.ForEachAfter(0, [&](const SoundEvent& e) { event = e; });
		CHECK(event.id == 1 && event.source == 5 && event.kind == SoundKind::Footstep && event.radius == 200.0f);
		CHECK(Perception_CanHear(sense, event, ear, true));  // 100 away, range 200
		const float far[3] = { 350.0f, 0.0f, 64.0f };
		CHECK(!Perception_CanHear(sense, event, far, true));
		// Through a wall the range halves: 100 away, range 100 at the edge
		CHECK(Perception_HearingRange(sense, event, false) == 100.0f);
		const float edge[3] = { 0.0f, 0.0f, 0.0f };
		CHECK(Perception_CanHear(sense, event, edge, false));  // exactly 100 away
		const float beyond[3] = { -1.0f, 0.0f, 0.0f };
		CHECK(!Perception_CanHear(sense, event, beyond, false));
		SenseConfig sharp = sense;
		sharp.hearingScale = 2.0f;
		CHECK(Perception_CanHear(sharp, event, far, true));
		SenseConfig deaf = sense;
		deaf.hearingScale = 0.0f;
		CHECK(!Perception_CanHear(deaf, event, ear, true));
		const float nan[3] = { NAN, 0.0f, 0.0f };
		CHECK(bus.Emit(SoundKind::Combat, nan, 100.0f, 1.0, 0) == 0);

		// Only the noises after a given id, oldest first; the ring forgets the oldest
		SoundBus ring;
		for (int i = 0; i < SoundBus::kCapacity + 10; ++i)
			ring.Emit(SoundKind::Combat, origin, 50.0f, 2.0 + i, static_cast<unsigned>(i));
		std::vector<unsigned> ids;
		ring.ForEachAfter(0, [&](const SoundEvent& e) { ids.push_back(e.id); });
		CHECK(static_cast<int>(ids.size()) == SoundBus::kCapacity);
		CHECK(ids.front() == 11 && ids.back() == SoundBus::kCapacity + 10);
		CHECK(std::is_sorted(ids.begin(), ids.end()));
		ids.clear();
		ring.ForEachAfter(ring.LastId() - 2, [&](const SoundEvent& e) { ids.push_back(e.id); });
		CHECK(ids.size() == 2);
		ids.clear();
		ring.ForEachAfter(ring.LastId(), [&](const SoundEvent& e) { ids.push_back(e.id); });
		CHECK(ids.empty());
		ring.Clear();
		CHECK(ring.LastId() == 0);
	}

	void TestMemory()
	{
		EnemyMemory memory;
		CHECK(!memory.valid);
		const float at[3] = { 10.0f, 20.0f, 0.0f };
		Memory_Sighted(memory, 42, at, 5.0);
		CHECK(memory.valid && memory.visible && memory.enemy == 42 && memory.position[1] == 20.0f);
		Memory_NotSeen(memory);
		CHECK(memory.valid && !memory.visible && memory.position[0] == 10.0f); // the place is kept
		CHECK(!Memory_Expire(memory, 10.0, 15.0f));
		CHECK(std::fabs(Memory_Age(memory, 8.0) - 3.0f) < 1e-4f);
		CHECK(Memory_Expire(memory, 21.0, 15.0f));
		CHECK(!memory.valid && memory.enemy == 0);
		CHECK(Memory_Age(memory, 30.0) == 0.0f);
	}

	// ---- The brain ----

	BrainInputs At(double now)
	{
		BrainInputs in;
		in.now = now;
		return in;
	}

	void TestBrainMoods()
	{
		BrainConfig config;
		BrainState state;
		// Nothing happening
		BrainDecision d = Brain_Think(state, config, At(1.0));
		CHECK(d.mood == Mood::Idle && d.intent == Intent::Stand && !d.moodChanged);

		// A noise: alert, and it goes to look
		const float noise[3] = { 100.0f, 0.0f, 0.0f };
		BrainInputs in = At(2.0);
		in.heardSound = true;
		Brain_NoteSound(state, noise, 2.0);
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Alert && d.moodChanged);
		CHECK(d.intent == Intent::Investigate && d.intentChanged);
		// Still going next tick, no new noise
		d = Brain_Think(state, config, At(2.1));
		CHECK(d.mood == Mood::Alert && d.intent == Intent::Investigate && !d.intentChanged);
		// Arriving ends it
		in = At(5.0);
		in.investigateReached = true;
		d = Brain_Think(state, config, in);
		CHECK(d.intent == Intent::Stand && !state.investigating);
		// Alert for alertSeconds after the last sign, then idle again
		d = Brain_Think(state, config, At(2.0 + config.alertSeconds - 0.1));
		CHECK(d.mood == Mood::Alert);
		d = Brain_Think(state, config, At(2.0 + config.alertSeconds + 0.1));
		CHECK(d.mood == Mood::Idle && d.moodChanged);

		// Giving up on a noise after investigateSeconds
		BrainState patient;
		in = At(0.0);
		in.heardSound = true;
		Brain_NoteSound(patient, noise, 0.0);
		Brain_Think(patient, config, in);
		d = Brain_Think(patient, config, At(config.investigateSeconds - 0.5));
		CHECK(d.intent == Intent::Investigate || d.intent == Intent::Stand); // alert may already have ended
		d = Brain_Think(patient, config, At(config.investigateSeconds + 0.5));
		CHECK(d.intent == Intent::Stand);
	}

	void TestBrainCombat()
	{
		BrainConfig config;
		BrainState state;
		// First sight: alert only until the reaction time has passed
		BrainInputs in = At(10.0);
		in.enemyVisible = true;
		in.hasMemory = true;
		BrainDecision d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Alert);
		in.now = 10.0 + config.reactionSeconds * 0.5;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Alert);
		in.now = 10.0 + config.reactionSeconds + 0.01;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Combat && d.moodChanged);
		CHECK(d.intent == Intent::Chase); // not in reach
		// In reach: attack
		in.now += 0.1;
		in.enemyInAttackRange = true;
		d = Brain_Think(state, config, in);
		CHECK(d.intent == Intent::Attack);
		// It steps out of reach again
		in.now += 0.1;
		in.enemyInAttackRange = false;
		d = Brain_Think(state, config, in);
		CHECK(d.intent == Intent::Chase);
		// Out of sight: chases where it was seen last, while the memory is fresh
		in.now += 0.1;
		in.enemyVisible = false;
		in.memoryAge = 1.0f;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Combat && d.intent == Intent::Chase);
		// The memory is gone: nothing to chase
		in.now += 0.1;
		in.hasMemory = false;
		d = Brain_Think(state, config, in);
		CHECK(d.intent != Intent::Chase);
		// Combat lasts combatSeconds after the last sight, then alert, then idle
		const double lastSeen = in.now - 0.1;
		in.now = lastSeen + config.combatSeconds + 0.5;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Alert);
		const double alertFrom = in.now;
		in.now = alertFrom + config.alertSeconds - 0.5;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Alert);
		in.now = alertFrom + config.alertSeconds + 0.5;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Idle);

		// A glimpse shorter than the reaction time is forgotten
		BrainState glimpse;
		in = At(50.0);
		in.enemyVisible = true;
		Brain_Think(glimpse, config, in);
		in.now = 50.1;
		in.enemyVisible = false;
		Brain_Think(glimpse, config, in);
		in.now = 50.2;
		in.enemyVisible = true;
		d = Brain_Think(glimpse, config, in);
		CHECK(d.mood == Mood::Alert); // the clock started again
		// Being hit makes it fight at once, seen or not
		BrainState hit;
		in = At(60.0);
		in.damaged = true;
		in.hasMemory = true;
		in.memoryAge = 0.0f;
		d = Brain_Think(hit, config, in);
		CHECK(d.mood == Mood::Combat && d.intent == Intent::Chase);
	}

	void TestBrainChoices()
	{
		BrainConfig config;
		config.fleeBelowHealth = 0.3f;
		BrainState state;
		BrainInputs in = At(1.0);
		in.enemyVisible = true;
		in.hasMemory = true;
		Brain_Think(state, config, in);
		in.now = 1.5;
		BrainDecision d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Combat);
		// Hurt badly with the enemy near: runs
		in.now = 2.0;
		in.healthFraction = 0.2f;
		in.enemyInAttackRange = true;
		d = Brain_Think(state, config, in);
		CHECK(d.intent == Intent::Flee);
		// Nothing to run from: no flee
		BrainState lonely;
		BrainInputs quiet = At(3.0);
		quiet.healthFraction = 0.1f;
		d = Brain_Think(lonely, config, quiet);
		CHECK(d.intent == Intent::Stand);
		// A monster that never flees
		BrainConfig brave = config;
		brave.fleeBelowHealth = 0.0f;
		BrainState steady;
		in = At(1.0);
		in.enemyVisible = true;
		in.hasMemory = true;
		in.healthFraction = 0.05f;
		Brain_Think(steady, brave, in);
		in.now = 1.5;
		d = Brain_Think(steady, brave, in);
		CHECK(d.intent == Intent::Chase);

		// The scores themselves: attack beats chase in reach, aggression raises them
		BrainState scoring;
		scoring.mood = Mood::Combat;
		BrainInputs near = At(1.0);
		near.enemyVisible = true;
		near.enemyInAttackRange = true;
		near.hasMemory = true;
		float scores[7];
		Brain_Scores(scoring, config, near, scores);
		CHECK(scores[static_cast<int>(Intent::Attack)] > scores[static_cast<int>(Intent::Chase)]);
		BrainConfig timid = config;
		timid.aggression = 0.0f;
		float timidScores[7];
		Brain_Scores(scoring, timid, near, timidScores);
		CHECK(timidScores[static_cast<int>(Intent::Attack)] < scores[static_cast<int>(Intent::Attack)]);
		// A trail going cold scores less than a fresh one, and a forgotten one nothing
		BrainInputs trail = At(1.0);
		trail.hasMemory = true;
		trail.memoryAge = 1.0f;
		float fresh[7], cold[7], gone[7];
		Brain_Scores(scoring, config, trail, fresh);
		trail.memoryAge = 12.0f;
		Brain_Scores(scoring, config, trail, cold);
		trail.memoryAge = config.forgetSeconds + 1.0f;
		Brain_Scores(scoring, config, trail, gone);
		CHECK(fresh[static_cast<int>(Intent::Chase)] > cold[static_cast<int>(Intent::Chase)] && cold[static_cast<int>(Intent::Chase)] > 0.0f);
		CHECK(gone[static_cast<int>(Intent::Chase)] == 0.0f);

		// The bonus for the current intent keeps two close scores from flipping every tick
		BrainState sticky;
		sticky.mood = Mood::Alert;
		sticky.intent = Intent::Investigate;
		sticky.investigating = true;
		sticky.investigateSince = 1.0;
		BrainInputs oddly = At(1.5);
		d = Brain_Think(sticky, config, oddly);
		CHECK(d.intent == Intent::Investigate);
	}

	void TestBrainSpecialMoods()
	{
		BrainConfig config;
		BrainState state;
		BrainInputs in = At(1.0);
		in.enemyVisible = true;
		in.damaged = true;
		in.heardSound = true;
		in.scripted = true;
		BrainDecision d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Scripted && d.intent == Intent::Script); // senses are ignored
		in.scripted = false;
		in.now = 1.1;
		in.enemyVisible = false;
		in.damaged = false;
		in.heardSound = false;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Idle && d.intent == Intent::Stand); // and it carries on afterwards
		in.dead = true;
		in.now = 2.0;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Dead && d.intent == Intent::None);
		// Dead stays dead whatever it senses
		in.enemyVisible = true;
		in.now = 3.0;
		d = Brain_Think(state, config, in);
		CHECK(d.mood == Mood::Dead && d.intent == Intent::None);
		CHECK(std::strcmp(Brain_MoodName(Mood::Combat), "combat") == 0 && std::strcmp(Brain_IntentName(Intent::Flee), "flee") == 0);
	}

	// ---- Picking animations ----

	void TestSequences()
	{
		SequenceTable npc;
		npc.Add("idle", 13, 8.0f, true);
		npc.Add("walk", 9, 10.0f, true);
		npc.Add("run", 9, 14.0f, true);
		npc.Add("attack", 8, 14.0f, false);
		npc.Add("flinch", 6, 12.0f, false);
		npc.Add("die_simple", 12, 12.0f, false);
		npc.Add("die_headshot", 12, 12.0f, false);
		unsigned random = 7;
		CHECK(Sequences_Pick(npc, Activity::Idle, 0, random) == 0);
		CHECK(Sequences_Pick(npc, Activity::Walk, 0, random) == 1);
		CHECK(Sequences_Pick(npc, Activity::Run, 0, random) == 2);
		CHECK(Sequences_Pick(npc, Activity::Attack, 0, random) == 3);
		CHECK(Sequences_Pick(npc, Activity::Flinch, 0, random) == 4);
		CHECK(Sequences_Pick(npc, Activity::Die, 0, random) == 5 || Sequences_Pick(npc, Activity::Die, 0, random) == 6);
		CHECK(Sequences_Pick(npc, Activity::Die, 1, random) == 6); // head
		CHECK(Sequences_Pick(npc, Activity::Die, 2, random) == 5 || Sequences_Pick(npc, Activity::Die, 2, random) == 6); // chest: only the generic ones
		CHECK(Sequences_Pick(npc, Activity::Die, 99, random) >= 5); // an unknown group is the generic death

		// Several candidates: all get picked, and the same seed gives the same pick
		SequenceTable many;
		many.Add("idle1", 10, 8.0f, true);
		many.Add("idle2", 10, 8.0f, true);
		many.Add("idle3", 10, 8.0f, true);
		many.Add("idle_fidget", 10, 8.0f, false); // does not loop: not chosen as long as a looping idle exists
		bool seen[4] = {};
		for (unsigned seed = 1; seed < 200; ++seed)
		{
			unsigned r = seed;
			const int pick = Sequences_Pick(many, Activity::Idle, 0, r);
			CHECK(pick >= 0 && pick < 3);
			if (pick >= 0 && pick < 4)
				seen[pick] = true;
		}
		CHECK(seen[0] && seen[1] && seen[2] && !seen[3]);
		unsigned a = 99, b = 99;
		CHECK(Sequences_Pick(many, Activity::Idle, 0, a) == Sequences_Pick(many, Activity::Idle, 0, b));

		// A model with only one kind of idle that does not loop still gets it
		SequenceTable odd;
		odd.Add("idle_once", 5, 10.0f, false);
		CHECK(Sequences_Pick(odd, Activity::Idle, 0, random) == 0);
		// Fallbacks: no run, so the walk; nothing for the rest
		SequenceTable walker;
		walker.Add("Walk_Slow", 9, 10.0f, true);
		CHECK(Sequences_Pick(walker, Activity::Run, 0, random) == 0);
		CHECK(Sequences_Pick(walker, Activity::Attack, 0, random) == -1);
		CHECK(Sequences_Pick(walker, Activity::Die, 0, random) == -1);
		SequenceTable empty;
		CHECK(Sequences_Pick(empty, Activity::Idle, 0, random) == -1);

		// A model with a hit group word that is not a death ("head_turn") is not taken for a head shot
		SequenceTable decoys;
		decoys.Add("head_turn", 8, 10.0f, true);
		decoys.Add("diesimple", 10, 12.0f, false);
		CHECK(Sequences_Pick(decoys, Activity::Die, 1, random) == 1);
		SequenceTable legs;
		legs.Add("die_forward", 10, 12.0f, false);
		legs.Add("die_simple", 10, 12.0f, false);
		CHECK(Sequences_Pick(legs, Activity::Die, 6, random) == 0); // a leg shot falls forward
		CHECK(Sequences_Pick(legs, Activity::Die, 7, random) == 0);

		CHECK(Sequences_NameHas("DIE_Headshot", "headshot"));
		CHECK(!Sequences_NameHas("idle", "walk"));
		CHECK(!Sequences_NameHas("idle", ""));
		CHECK(std::fabs(Sequences_Duration(npc, 3) - 7.0f / 14.0f) < 1e-5f);
		CHECK(Sequences_Duration(npc, -1) == 0.0f && Sequences_Duration(npc, 99) == 0.0f);
		SequenceTable pose;
		pose.Add("pose", 1, 10.0f, false);
		CHECK(Sequences_Duration(pose, 0) == 1.0f);
		SequenceTable full;
		bool added = true;
		for (int i = 0; i < kMaxSequences; ++i)
			added = added && full.Add("s", 2, 1.0f, false);
		CHECK(added && !full.Add("overflow", 2, 1.0f, false));
	}

	// ---- The walking graph ----

	// A room with a wall across the middle and a gap at the north end
	void AddWallWithGap(BoxWorld& boxes, float gapFromY, float gapToY)
	{
		if (gapFromY > -200.0f)
			boxes.Add(-16, -200, 0, 16, gapFromY, 128);
		if (gapToY < 200.0f)
			boxes.Add(-16, gapToY, 0, 16, 200, 128);
	}

	float PathLength(const float from[3], const NavPath& path)
	{
		float length = 0.0f;
		const float* previous = from;
		for (int i = 0; i < path.count; ++i)
		{
			length += AiMath::Distance(previous, path.points[i]);
			previous = path.points[i];
		}
		return length;
	}

	void TestNavBuild()
	{
		BoxWorld boxes;
		AddRoom(boxes);
		AiWorld world = MakeWorld(boxes);
		world.pointContents = nullptr;
		NavGrid grid;
		NavConfig config;
		CHECK(Nav_Build(grid, world, kBoundsMin, kBoundsMax, config));
		CHECK(grid.built && grid.stats.nodes > 0 && grid.stats.edges > 0 && grid.stats.traces > 0);
		// 800 x 400 at 16: 50 x 25 columns, a node in every column that fits the box
		CHECK(grid.columnsX == 50 && grid.columnsY == 25);
		// Every node stands on the floor with the box clear of the walls
		bool onFloor = true, clear = true;
		for (const NavNode& node : grid.nodes)
		{
			onFloor = onFloor && std::fabs(node.position[2]) < 0.1f;
			AiTrace t;
			BoxTrace(&boxes, node.position, node.position, config.mins, config.maxs, t);
			clear = clear && !t.startSolid;
		}
		CHECK(onFloor && clear);
		// Nodes near a wall are kept back by half the box's width
		float minX = 1e9f;
		for (const NavNode& node : grid.nodes)
			minX = std::min(minX, node.position[0]);
		CHECK(minX >= -400.0f + 16.0f - 0.1f && minX < -400.0f + 16.0f + config.cellSize);
		// Edges point both ways between neighbours on flat ground
		bool symmetric = true;
		for (size_t n = 0; n < grid.nodes.size(); ++n)
		{
			for (int d = 0; d < kNavDirections; ++d)
			{
				const int other = grid.nodes[n].edges[d];
				if (other >= 0)
					symmetric = symmetric && grid.nodes[static_cast<size_t>(other)].edges[(d + 4) % kNavDirections] == static_cast<int>(n);
			}
		}
		CHECK(symmetric);
		CHECK(Nav_FindNode(grid, kBoundsMin) >= 0);
		const float outside[3] = { 5000.0f, 0.0f, 0.0f };
		CHECK(Nav_FindNode(grid, outside) < 0);
		const float tooHigh[3] = { 0.0f, 0.0f, 400.0f };
		CHECK(Nav_FindNode(grid, tooHigh) < 0);

		// A bigger map gets bigger cells instead of too many columns
		NavConfig coarse;
		coarse.maxColumns = 200;
		NavGrid small;
		CHECK(Nav_Build(small, world, kBoundsMin, kBoundsMax, coarse));
		CHECK(small.columnsX * small.columnsY <= 260 && small.cell > 16.0f);
		// Bad input
		NavGrid bad;
		const float inverted[3] = { 10.0f, 10.0f, 10.0f };
		CHECK(!Nav_Build(bad, world, kBoundsMax, inverted, config) && !bad.built);
		AiWorld noTrace;
		CHECK(!Nav_Build(bad, noTrace, kBoundsMin, kBoundsMax, config));
		// A world with water: no nodes in it
		BoxWorld pool;
		AddRoom(pool);
		AiWorld wet = MakeWorld(pool);
		wet.pointContents = [](void*, const float p[3]) { return p[0] > 100.0f ? AiContents::Liquid : AiContents::Empty; };
		NavGrid wetGrid;
		CHECK(Nav_Build(wetGrid, wet, kBoundsMin, kBoundsMax, config));
		float maxX = -1e9f;
		for (const NavNode& node : wetGrid.nodes)
			maxX = std::max(maxX, node.position[0]);
		CHECK(maxX <= 100.0f + config.cellSize);
	}

	void TestNavPaths()
	{
		BoxWorld boxes;
		AddRoom(boxes);
		AddWallWithGap(boxes, 100.0f, 200.0f - 0.0f); // the wall stops at y = 100: the gap is 100..200? no: wall from -200 to 100
		AiWorld world = MakeWorld(boxes);
		NavGrid grid;
		NavConfig config;
		CHECK(Nav_Build(grid, world, kBoundsMin, kBoundsMax, config));
		NavQuery query;
		NavPath path;
		const float from[3] = { 200.0f, -100.0f, 0.0f };
		const float to[3] = { -200.0f, -100.0f, 0.0f };
		CHECK(query.FindPath(grid, world, from, to, path) == NavResult::Found);
		CHECK(path.count >= 2 && !path.partial);
		// It goes through the gap (y between 100 and 200 at x near 0) and ends at the goal's node
		bool throughGap = false;
		for (int i = 0; i < path.count; ++i)
			throughGap = throughGap || (std::fabs(path.points[i][0]) < 40.0f && path.points[i][1] > 100.0f);
		CHECK(throughGap);
		// The far end is within a cell of where we asked
		CHECK(AiMath::Distance2D(path.points[path.count - 1], to) < 16.0f);
		// Longer than the straight line, but not by much more than the detour
		const float direct = AiMath::Distance(from, to);
		const float length = PathLength(from, path);
		CHECK(length > direct + 100.0f && length < direct * 2.2f);
		// Straightened: far fewer points than cells crossed
		CHECK(path.count < 12);
		// Every leg is a walk that is really clear
		bool legsClear = Nav_WalkClear(world, grid.config, from, path.points[0], 8.0f);
		for (int i = 1; i < path.count; ++i)
			legsClear = legsClear && Nav_WalkClear(world, grid.config, path.points[i - 1], path.points[i], 8.0f);
		CHECK(legsClear);
		// And no leg crosses the wall
		bool crosses = false;
		const float* prev = from;
		for (int i = 0; i < path.count; ++i)
		{
			if ((prev[0] > 16.0f && path.points[i][0] < -16.0f) || (prev[0] < -16.0f && path.points[i][0] > 16.0f))
			{
				// Crossing the wall's x range is only fine where the wall is not
				const float t = (0.0f - prev[0]) / (path.points[i][0] - prev[0]);
				const float y = prev[1] + (path.points[i][1] - prev[1]) * t;
				crosses = crosses || y < 100.0f;
			}
			prev = path.points[i];
		}
		CHECK(!crosses);
		// The same query again gives the same path, and reuses the scratch space
		NavPath again;
		CHECK(query.FindPath(grid, world, from, to, again) == NavResult::Found && again.count == path.count);
		CHECK(query.LastExpanded() > 0);
		// Nothing to find: start or goal off the map
		const float off[3] = { 3000.0f, 0.0f, 0.0f };
		CHECK(query.FindPath(grid, world, off, to, path) == NavResult::NoStart && path.count == 0);
		CHECK(query.FindPath(grid, world, from, off, path) == NavResult::NoGoal);
		// A budget too small to get there
		NavQuery stingy;
		stingy.MaxExpansions = 5;
		CHECK(stingy.FindPath(grid, world, from, to, path) == NavResult::Budget);

		// Sealed: no gap at all
		BoxWorld sealed;
		AddRoom(sealed);
		sealed.Add(-16, -200, 0, 16, 200, 128);
		AiWorld sealedWorld = MakeWorld(sealed);
		NavGrid sealedGrid;
		CHECK(Nav_Build(sealedGrid, sealedWorld, kBoundsMin, kBoundsMax, config));
		NavQuery sealedQuery;
		CHECK(sealedQuery.FindPath(sealedGrid, sealedWorld, from, to, path) == NavResult::NoPath);
		const float sameSide[3] = { 300.0f, 100.0f, 0.0f };
		CHECK(sealedQuery.FindPath(sealedGrid, sealedWorld, from, sameSide, path) == NavResult::Found);
		// A start on the goal: a path of at most one point
		CHECK(query.FindPath(grid, world, from, from, path) == NavResult::Found && path.count <= 1);
		CHECK(std::strcmp(Nav_ResultName(NavResult::NoPath), "no path") == 0);
	}

	void TestNavSteps()
	{
		BoxWorld boxes;
		AddRoom(boxes);
		// Stairs of 16 up to a landing at 48 in the east; a ledge 30 high (too high to step) on the south side
		boxes.Add(100, -200, 0, 132, 200, 16);
		boxes.Add(132, -200, 0, 164, 200, 32);
		boxes.Add(164, -200, 0, 400, 200, 48);
		AiWorld world = MakeWorld(boxes);
		NavGrid grid;
		NavConfig config;
		CHECK(Nav_Build(grid, world, kBoundsMin, kBoundsMax, config));
		// The landing's height needs 72 of headroom: 48 + 72 = 120 < 128, so it is walkable
		NavQuery query;
		NavPath path;
		const float floorPoint[3] = { -200.0f, 0.0f, 0.0f };
		const float landing[3] = { 300.0f, 0.0f, 48.0f };
		CHECK(query.FindPath(grid, world, floorPoint, landing, path) == NavResult::Found);
		CHECK(path.count > 0 && std::fabs(path.points[path.count - 1][2] - 48.0f) < 1.0f);
		// and back down again
		CHECK(query.FindPath(grid, world, landing, floorPoint, path) == NavResult::Found);
		CHECK(std::fabs(path.points[path.count - 1][2]) < 1.0f);

		// A 30-high ledge cannot be stepped onto, and a 70-high drop is too far to walk off
		BoxWorld ledges;
		AddRoom(ledges);
		ledges.Add(100, -200, 0, 400, 200, 30);
		AiWorld ledgeWorld = MakeWorld(ledges);
		NavGrid ledgeGrid;
		CHECK(Nav_Build(ledgeGrid, ledgeWorld, kBoundsMin, kBoundsMax, config));
		const float top[3] = { 300.0f, 0.0f, 30.0f };
		NavQuery ledgeQuery;
		CHECK(ledgeQuery.FindPath(ledgeGrid, ledgeWorld, floorPoint, top, path) == NavResult::NoPath);
		CHECK(ledgeQuery.FindPath(ledgeGrid, ledgeWorld, top, floorPoint, path) == NavResult::Found); // 30 down is a drop it takes
		BoxWorld cliff;
		AddRoom(cliff);
		cliff.Add(100, -200, 0, 400, 200, 50); // 50 + 72 headroom = 122: fits
		AiWorld cliffWorld = MakeWorld(cliff);
		NavConfig shortDrop = config;
		shortDrop.maxDrop = 40.0f;
		NavGrid cliffGrid;
		CHECK(Nav_Build(cliffGrid, cliffWorld, kBoundsMin, kBoundsMax, shortDrop));
		const float cliffTop[3] = { 300.0f, 0.0f, 50.0f };
		NavQuery cliffQuery;
		CHECK(cliffQuery.FindPath(cliffGrid, cliffWorld, cliffTop, floorPoint, path) == NavResult::NoPath);
		CHECK(cliffQuery.FindPath(cliffGrid, cliffWorld, floorPoint, cliffTop, path) == NavResult::NoPath);

		// Walking in a straight line over the stairs is clear; into the ledge is not
		const float stairsFrom[3] = { 60.0f, 0.0f, 0.0f };
		const float stairsTo[3] = { 200.0f, 0.0f, 48.0f };
		CHECK(Nav_WalkClear(world, grid.config, stairsFrom, stairsTo, 4.0f));
		const float ledgeFrom[3] = { 60.0f, 0.0f, 0.0f };
		const float ledgeTo[3] = { 200.0f, 0.0f, 30.0f };
		CHECK(!Nav_WalkClear(ledgeWorld, ledgeGrid.config, ledgeFrom, ledgeTo, 4.0f));
		CHECK(!Nav_WalkClear(ledgeWorld, ledgeGrid.config, ledgeFrom, ledgeFrom, 4.0f) == false);
	}

	// ---- Walking ----

	struct Walker
	{
		MoverState state;
		MoverConfig config;
	};

	Walker MakeWalker(float x, float y, float z, float yaw)
	{
		Walker w;
		w.state.position[0] = x;
		w.state.position[1] = y;
		w.state.position[2] = z;
		w.state.yaw = yaw;
		return w;
	}

	NavPath PathOf(std::initializer_list<std::array<float, 3>> points)
	{
		NavPath path;
		for (const auto& p : points)
		{
			path.points[path.count][0] = p[0];
			path.points[path.count][1] = p[1];
			path.points[path.count][2] = p[2];
			++path.count;
		}
		return path;
	}

	void TestMoverBasics()
	{
		BoxWorld boxes;
		AddRoom(boxes);
		const AiWorld world = MakeWorld(boxes);
		const float dt = 1.0f / 60.0f;

		// It turns at a limited speed, whatever the angle asked for
		Walker w = MakeWalker(0, 0, 0, 0.0f);
		w.config.turnSpeed = 120.0f;
		bool limited = true;
		float previous = w.state.yaw;
		for (int i = 0; i < 90; ++i)
		{
			Mover_Turn(w.state, w.config, dt, 180.0f);
			limited = limited && std::fabs(AiMath::NormalizeAngle(w.state.yaw - previous)) <= 120.0f * dt + 1e-3f;
			previous = w.state.yaw;
		}
		CHECK(limited);
		CHECK(std::fabs(std::fabs(w.state.yaw) - 180.0f) < 1.0f); // 90 ticks at 2 degrees a tick turn it right round
		Walker still = MakeWalker(0, 0, 0, 0.0f);
		bool facing = false;
		for (int i = 0; i < 120 && !facing; ++i)
			facing = Mover_Turn(still.state, still.config, dt, 90.0f);
		CHECK(facing && std::fabs(still.state.yaw - 90.0f) < 1.0f);

		// Walks a path and arrives
		Walker walker = MakeWalker(-300, -100, 0, 0.0f);
		Mover_SetPath(walker.state, PathOf({ { -100, -100, 0 }, { -100, 100, 0 }, { 100, 100, 0 } }));
		CHECK(Mover_HasTarget(walker.state));
		bool arrived = false;
		float maxStep = 0.0f;
		int ticks = 0;
		for (; ticks < 60 * 20 && !arrived; ++ticks)
		{
			const float before[3] = { walker.state.position[0], walker.state.position[1], walker.state.position[2] };
			const MoveResult r = Mover_Step(walker.state, walker.config, world, dt, 120.0f, nullptr, 0, NAN);
			arrived = r.arrived;
			maxStep = std::max(maxStep, AiMath::Distance(before, walker.state.position));
		}
		CHECK(arrived && !Mover_HasTarget(walker.state));
		CHECK(AiMath::Distance2D(walker.state.position, PathOf({ { 100, 100, 0 } }).points[0]) <= walker.config.arriveRadius + 1.0f);
		CHECK(maxStep <= 120.0f * dt + 0.01f); // never faster than the speed it was given
		// 200 + 200 + 200 units at 120 a second takes at least 5 seconds
		CHECK(ticks > 60 * 5 && ticks < 60 * 10);
		CHECK(walker.state.onGround && std::fabs(walker.state.position[2]) < 0.1f);

		// A path made of one point behind it: it turns first and does not move while it does
		Walker turner = MakeWalker(0, 0, 0, 0.0f);
		turner.config.turnSpeed = 90.0f;
		Mover_SetPath(turner.state, PathOf({ { -200, 0, 0 } }));
		Mover_Step(turner.state, turner.config, world, dt, 100.0f, nullptr, 0, NAN);
		CHECK(std::fabs(turner.state.position[0]) < 0.5f); // still turning, 180 degrees away
		for (int i = 0; i < 150; ++i)
			Mover_Step(turner.state, turner.config, world, dt, 100.0f, nullptr, 0, NAN);
		CHECK(turner.state.position[0] < -20.0f);

		// With no path it only faces where it is told, and stays put
		Walker watcher = MakeWalker(50, 50, 0, 0.0f);
		for (int i = 0; i < 120; ++i)
			Mover_Step(watcher.state, watcher.config, world, dt, 100.0f, nullptr, 0, 90.0f);
		CHECK(std::fabs(watcher.state.yaw - 90.0f) < 1.0f && AiMath::Distance(watcher.state.position, PathOf({ { 50, 50, 0 } }).points[0]) < 0.1f);
		// A non finite yaw means "no opinion"
		const float yawBefore = watcher.state.yaw;
		Mover_Step(watcher.state, watcher.config, world, dt, 100.0f, nullptr, 0, NAN);
		CHECK(watcher.state.yaw == yawBefore);
		// No time passed: nothing happens
		const MoveResult none = Mover_Step(watcher.state, watcher.config, world, 0.0f, 100.0f, nullptr, 0, NAN);
		CHECK(!none.moved && !none.arrived);
		Mover_ClearPath(walker.state);
		CHECK(!Mover_HasTarget(walker.state));
	}

	void TestMoverGround()
	{
		BoxWorld boxes;
		AddRoom(boxes);
		boxes.Add(100, -200, 0, 132, 200, 16);  // a step
		boxes.Add(132, -200, 0, 400, 200, 32);  // a second one, then a landing
		boxes.Add(-300, -200, 0, -250, 200, 30); // a ledge too high to step onto
		const AiWorld world = MakeWorld(boxes);
		const float dt = 1.0f / 60.0f;

		// Falls under gravity and lands, never going through the floor
		Walker faller = MakeWalker(0, 0, 40, 0.0f);
		float lowest = 1e9f;
		bool wasFalling = false;
		for (int i = 0; i < 120; ++i)
		{
			Mover_Step(faller.state, faller.config, world, dt, 0.0f, nullptr, 0, NAN);
			lowest = std::min(lowest, faller.state.position[2]);
			wasFalling = wasFalling || !faller.state.onGround;
		}
		CHECK(wasFalling && faller.state.onGround && lowest > -0.1f && std::fabs(faller.state.position[2]) < 0.1f);
		// Falling 40 takes about sqrt(2 * 40 / 800) = 0.32 s (and the box must stay under the ceiling at 128)
		Walker timed = MakeWalker(0, 0, 40, 0.0f);
		int landedAt = -1;
		for (int i = 0; i < 120 && landedAt < 0; ++i)
		{
			Mover_Step(timed.state, timed.config, world, dt, 0.0f, nullptr, 0, NAN);
			if (timed.state.onGround)
				landedAt = i;
		}
		CHECK(landedAt > 60 * 0.25 && landedAt < 60 * 0.45);

		// Climbs steps of 16, stays on them, and comes down the same way
		Walker climber = MakeWalker(0, 0, 0, 0.0f);
		Mover_SetPath(climber.state, PathOf({ { 300, 0, 32 } }));
		bool arrived = false;
		float highest = 0.0f;
		for (int i = 0; i < 60 * 8 && !arrived; ++i)
		{
			arrived = Mover_Step(climber.state, climber.config, world, dt, 150.0f, nullptr, 0, NAN).arrived;
			highest = std::max(highest, climber.state.position[2]);
		}
		CHECK(arrived && std::fabs(climber.state.position[2] - 32.0f) < 0.2f && climber.state.onGround);
		Mover_SetPath(climber.state, PathOf({ { 0, 0, 0 } }));
		climber.state.yaw = 0.0f;
		arrived = false;
		float lowestZ = 1e9f;
		for (int i = 0; i < 60 * 8 && !arrived; ++i)
		{
			arrived = Mover_Step(climber.state, climber.config, world, dt, 150.0f, nullptr, 0, NAN).arrived;
			lowestZ = std::min(lowestZ, climber.state.position[2]);
		}
		CHECK(arrived && std::fabs(climber.state.position[2]) < 0.2f && lowestZ > -0.1f);

		// A ledge of 30 stops it, and after a second it says it is stuck
		Walker blocked = MakeWalker(-100, 0, 0, 180.0f);
		Mover_SetPath(blocked.state, PathOf({ { -400, 0, 30 } }));
		bool stuck = false;
		for (int i = 0; i < 60 * 4 && !stuck; ++i)
			stuck = Mover_Step(blocked.state, blocked.config, world, dt, 150.0f, nullptr, 0, NAN).stuck;
		CHECK(stuck);
		CHECK(blocked.state.position[0] > -250.0f - 16.0f - 0.5f && blocked.state.position[2] < 1.0f); // stopped at the ledge, not on it

		// Walking into a wall is blocked, never through it; a diagonal run slides along it
		Walker slider = MakeWalker(300, 150, 0, 45.0f);
		Mover_SetPath(slider.state, PathOf({ { 390, 190, 0 } }));
		float maxY = -1e9f;
		for (int i = 0; i < 60 * 3; ++i)
		{
			Mover_Step(slider.state, slider.config, world, dt, 150.0f, nullptr, 0, NAN);
			maxY = std::max(maxY, slider.state.position[1]);
		}
		CHECK(maxY <= 200.0f - 16.0f + 0.1f);
		// Dropping off an edge of 40 (stepped down onto the floor below) lands cleanly
		Walker dropper = MakeWalker(150, 0, 32, 180.0f);
		Mover_SetPath(dropper.state, PathOf({ { 50, 0, 0 } }));
		arrived = false;
		for (int i = 0; i < 60 * 5 && !arrived; ++i)
			arrived = Mover_Step(dropper.state, dropper.config, world, dt, 150.0f, nullptr, 0, NAN).arrived;
		CHECK(arrived && std::fabs(dropper.state.position[2]) < 0.2f);
	}

	void TestMoverAvoidance()
	{
		BoxWorld boxes;
		AddRoom(boxes);
		const AiWorld world = MakeWorld(boxes);
		const float dt = 1.0f / 60.0f;

		// Another monster stands on the way: it walks past without going through it
		Walker walker = MakeWalker(-200, 0, 0, 0.0f);
		Mover_SetPath(walker.state, PathOf({ { 200, 0, 0 } }));
		MoverNeighbour other;
		other.position[0] = 0.0f;
		other.position[1] = 2.0f; // a little off to one side, so it knows which way to go
		other.position[2] = 0.0f;
		bool arrived = false;
		float closest = 1e9f;
		for (int i = 0; i < 60 * 8 && !arrived; ++i)
		{
			arrived = Mover_Step(walker.state, walker.config, world, dt, 150.0f, &other, 1, NAN).arrived;
			closest = std::min(closest, AiMath::Distance2D(walker.state.position, other.position));
		}
		CHECK(arrived);
		CHECK(closest > 28.0f); // two boxes of 32 never overlap (centres 32 apart; allow a little for the path's curve)
		// Without the other monster it goes straight
		Walker straight = MakeWalker(-200, 0, 0, 0.0f);
		Mover_SetPath(straight.state, PathOf({ { 200, 0, 0 } }));
		float widest = 0.0f;
		for (int i = 0; i < 60 * 4; ++i)
		{
			Mover_Step(straight.state, straight.config, world, dt, 150.0f, nullptr, 0, NAN);
			widest = std::max(widest, std::fabs(straight.state.position[1]));
		}
		CHECK(widest < 0.01f);
		// One behind it does not matter
		Walker leaving = MakeWalker(0, 0, 0, 0.0f);
		Mover_SetPath(leaving.state, PathOf({ { 200, 0, 0 } }));
		MoverNeighbour behind;
		behind.position[0] = -20.0f;
		behind.position[1] = 0.0f;
		behind.position[2] = 0.0f;
		for (int i = 0; i < 60; ++i)
			Mover_Step(leaving.state, leaving.config, world, dt, 150.0f, &behind, 1, NAN);
		CHECK(std::fabs(leaving.state.position[1]) < 0.01f && leaving.state.position[0] > 50.0f);
	}

	// A monster set loose at the far side of a room with a wall: finds the path and walks it
	void TestWalkAroundWall()
	{
		BoxWorld boxes;
		AddRoom(boxes);
		AddWallWithGap(boxes, 100.0f, 200.0f);
		const AiWorld world = MakeWorld(boxes);
		NavGrid grid;
		CHECK(Nav_Build(grid, world, kBoundsMin, kBoundsMax, NavConfig()));
		NavQuery query;
		NavPath path;
		const float start[3] = { 300.0f, -100.0f, 0.0f };
		const float goal[3] = { -300.0f, -100.0f, 0.0f };
		CHECK(query.FindPath(grid, world, start, goal, path) == NavResult::Found);
		Walker walker = MakeWalker(start[0], start[1], start[2], 180.0f);
		Mover_SetPath(walker.state, path);
		const float dt = 1.0f / 60.0f;
		bool arrived = false;
		bool insideWall = false;
		for (int i = 0; i < 60 * 30 && !arrived; ++i)
		{
			arrived = Mover_Step(walker.state, walker.config, world, dt, 200.0f, nullptr, 0, NAN).arrived;
			AiTrace t;
			BoxTrace(&boxes, walker.state.position, walker.state.position, walker.config.mins, walker.config.maxs, t);
			insideWall = insideWall || t.startSolid;
		}
		CHECK(arrived && !insideWall);
		CHECK(AiMath::Distance2D(walker.state.position, goal) < 24.0f);
	}

	// ---- On a real map's collision hulls ----

	struct BspWorld
	{
		BspFile bsp;
		std::vector<CollisionSolid> solids;
	};

	bool LoadBsp(const char* path, BspWorld& world)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
			return false;
		const std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		std::string error;
		std::optional<BspFile> bsp = ParseBsp(data.data(), data.size(), &error);
		if (!bsp)
		{
			std::printf("%s: %s\n", path, error.c_str());
			return false;
		}
		world.bsp = std::move(*bsp);
		CollisionSolid solid;
		solid.model = 0; // the world only: the map's brush entities are not part of the graph
		world.solids.push_back(solid);
		return true;
	}

	void BspTraceBox(void* user, const float start[3], const float end[3], const float mins[3], const float maxs[3], AiTrace& out)
	{
		const BspWorld& world = *static_cast<BspWorld*>(user);
		float offset[3];
		const int hull = Collision_HullForBox(mins, maxs, offset);
		const float s[3] = { start[0] + offset[0], start[1] + offset[1], start[2] + offset[2] };
		const float e[3] = { end[0] + offset[0], end[1] + offset[1], end[2] + offset[2] };
		CollisionTrace trace;
		Collision_Trace(world.bsp, world.solids.data(), world.solids.size(), hull, s, e, trace);
		out = AiTrace();
		out.allSolid = trace.allSolid;
		out.startSolid = trace.startSolid;
		out.fraction = trace.fraction;
		for (int i = 0; i < 3; ++i)
		{
			out.endPos[i] = trace.endPos[i] - offset[i];
			out.normal[i] = trace.planeNormal[i];
		}
	}

	void BspTraceLine(void* user, const float start[3], const float end[3], AiTrace& out)
	{
		const BspWorld& world = *static_cast<BspWorld*>(user);
		CollisionTrace trace;
		Collision_Trace(world.bsp, world.solids.data(), world.solids.size(), COLLISION_HULL_POINT, start, end, trace);
		out = AiTrace();
		out.allSolid = trace.allSolid;
		out.startSolid = trace.startSolid;
		out.fraction = trace.fraction;
		for (int i = 0; i < 3; ++i)
		{
			out.endPos[i] = trace.endPos[i];
			out.normal[i] = trace.planeNormal[i];
		}
	}

	AiContents BspContents(void* user, const float point[3])
	{
		const BspWorld& world = *static_cast<BspWorld*>(user);
		const int32_t contents = Collision_PointContents(world.bsp, world.solids.data(), world.solids.size(), COLLISION_HULL_POINT, point);
		if (contents == BSP_CONTENTS_EMPTY)
			return AiContents::Empty;
		if (contents == BSP_CONTENTS_WATER || contents == BSP_CONTENTS_SLIME || contents == BSP_CONTENTS_LAVA)
			return AiContents::Liquid;
		return AiContents::Solid;
	}

	AiWorld MakeBspWorld(BspWorld& bsp)
	{
		AiWorld world;
		world.user = &bsp;
		world.traceBox = BspTraceBox;
		world.traceLine = BspTraceLine;
		world.pointContents = BspContents;
		return world;
	}

	void TestAiMap(const char* mapPath)
	{
		BspWorld bsp;
		if (!LoadBsp(mapPath, bsp))
		{
			++g_checks;
			++g_failures;
			std::printf("FAIL: cannot load %s\n", mapPath);
			return;
		}
		const AiWorld world = MakeBspWorld(bsp);
		const BspModel& model = bsp.bsp.models[0];
		const float mins[3] = { model.mins.x, model.mins.y, model.mins.z };
		const float maxs[3] = { model.maxs.x, model.maxs.y, model.maxs.z };
		NavGrid grid;
		CHECK(Nav_Build(grid, world, mins, maxs, NavConfig()));
		std::printf("  test_ai: %d nodes, %d links, %d traces, %.1f ms\n", grid.stats.nodes, grid.stats.edges, grid.stats.traces, grid.stats.milliseconds);
		CHECK(grid.stats.nodes > 500);
		// Nodes keep out of the wall (x 140..172, y -128..32) by half the box
		bool inWall = false;
		for (const NavNode& node : grid.nodes)
		{
			inWall = inWall || (node.position[0] > 140.0f - 16.0f + 0.5f && node.position[0] < 172.0f + 16.0f - 0.5f && node.position[1] < 32.0f + 16.0f - 0.5f);
		}
		CHECK(!inWall);
		NavQuery query;
		NavPath path;
		const float npc[3] = { 380.0f, -70.0f, 0.0f };
		const float player[3] = { 20.0f, -70.0f, 0.0f };
		CHECK(query.FindPath(grid, world, npc, player, path) == NavResult::Found);
		bool throughGap = false;
		for (int i = 0; i < path.count; ++i)
			throughGap = throughGap || (path.points[i][0] > 120.0f && path.points[i][0] < 190.0f && path.points[i][1] > 32.0f);
		CHECK(throughGap);
		const float direct = AiMath::Distance(npc, player);
		const float length = PathLength(npc, path);
		std::printf("  path: %d points, %.0f units against %.0f in a straight line, %d nodes expanded\n", path.count, length, direct, query.LastExpanded());
		CHECK(length > direct + 60.0f);
		// The line between the two is blocked for sight and for walking
		const float eyeNpc[3] = { 380.0f, -70.0f, 64.0f };
		const float eyePlayer[3] = { 20.0f, -70.0f, 64.0f };
		CHECK(!Perception_LineClear(world, eyeNpc, eyePlayer));
		CHECK(!Nav_WalkClear(world, grid.config, npc, player, 4.0f));
		// Walk it: the monster ends up beside the player and never inside the wall
		Walker walker = MakeWalker(npc[0], npc[1], npc[2], 180.0f);
		Mover_SetPath(walker.state, path);
		const float dt = 1.0f / 60.0f;
		bool arrived = false, stuck = false, insideSolid = false;
		int ticks = 0;
		for (; ticks < 60 * 20 && !arrived && !stuck; ++ticks)
		{
			const MoveResult r = Mover_Step(walker.state, walker.config, world, dt, 200.0f, nullptr, 0, NAN);
			arrived = r.arrived;
			stuck = r.stuck;
			AiTrace t;
			BspTraceBox(&bsp, walker.state.position, walker.state.position, walker.config.mins, walker.config.maxs, t);
			insideSolid = insideSolid || t.startSolid;
		}
		std::printf("  walked it in %.1f s, ended at %.1f %.1f %.1f\n", ticks * dt, walker.state.position[0], walker.state.position[1], walker.state.position[2]);
		CHECK(arrived && !stuck && !insideSolid);
		CHECK(AiMath::Distance2D(walker.state.position, player) < 32.0f);
		CHECK(std::fabs(walker.state.position[2]) < 1.0f);

		// Round the wall's end and on to the player, from a few places beside the corner (the
		// walk must not catch on it): ask for a fresh path each time, as a monster does
		const float corner[3][3] = { { 138.5f, 48.03f, 0.0f }, { 150.0f, 60.0f, 0.0f }, { 118.0f, 44.0f, 0.0f } };
		for (const auto& start : corner)
		{
			Walker round = MakeWalker(start[0], start[1], start[2], 200.0f);
			NavPath roundPath;
			CHECK(query.FindPath(grid, world, round.state.position, player, roundPath) == NavResult::Found);
			Mover_SetPath(round.state, roundPath);
			bool done = false;
			for (int i = 0; i < 60 * 10 && !done; ++i)
				done = Mover_Step(round.state, round.config, world, dt, 200.0f, nullptr, 0, NAN).arrived;
			std::printf("  from %.1f %.1f: %s, ended at %.1f %.1f\n", start[0], start[1], done ? "arrived" : "stuck", round.state.position[0], round.state.position[1]);
			CHECK(done);
		}
	}

	void TestBoxRoomMap(const char* mapPath)
	{
		BspWorld bsp;
		if (!LoadBsp(mapPath, bsp))
		{
			++g_checks;
			++g_failures;
			std::printf("FAIL: cannot load %s\n", mapPath);
			return;
		}
		const AiWorld world = MakeBspWorld(bsp);
		const BspModel& model = bsp.bsp.models[0];
		const float mins[3] = { model.mins.x, model.mins.y, model.mins.z };
		const float maxs[3] = { model.maxs.x, model.maxs.y, model.maxs.z };
		NavGrid grid;
		CHECK(Nav_Build(grid, world, mins, maxs, NavConfig()));
		NavQuery query;
		NavPath path;
		// The course: stairs of 16 up to a landing at 48 are walkable, the ledge of 40 and the plateau
		// reached by the walkable ramp too; the steep ramp (normal under 0.7) is not a floor
		const float floorPoint[3] = { -300.0f, 100.0f, 0.0f };
		const float landing[3] = { -540.0f, 100.0f, 48.0f };
		CHECK(query.FindPath(grid, world, floorPoint, landing, path) == NavResult::Found);
		const float ramp[3] = { -520.0f, -100.0f, 32.0f }; // the plateau
		CHECK(query.FindPath(grid, world, floorPoint, ramp, path) == NavResult::Found);
		// The ledge (40 high) is too high to step onto from the floor south of it
		const float southOfLedge[3] = { -512.0f, -10.0f, 0.0f };
		const float onLedge[3] = { -512.0f, 30.0f, 40.0f };
		CHECK(!Nav_WalkClear(world, grid.config, southOfLedge, onLedge, 4.0f));
		// Under the beam (40 clearance) there is no room for the standing box
		const float underBeam[3] = { -464.0f, -32.0f, 0.0f };
		const int beam = Nav_FindNode(grid, underBeam, 8.0f);
		CHECK(beam < 0 || grid.nodes[static_cast<size_t>(beam)].position[0] < -480.0f || grid.nodes[static_cast<size_t>(beam)].position[0] > -448.0f ||
			grid.nodes[static_cast<size_t>(beam)].position[1] < -64.0f || grid.nodes[static_cast<size_t>(beam)].position[1] > 0.0f);
	}

	// ---- A stress run with random worlds ----

	void TestNavFuzz()
	{
		unsigned seed = 20261216u;
		auto next = [&]()
			{
				seed = seed * 1664525u + 1013904223u;
				return static_cast<float>(seed >> 8) / 16777216.0f;
			};
		int found = 0, failed = 0;
		for (int round = 0; round < 25; ++round)
		{
			BoxWorld boxes;
			AddRoom(boxes);
			for (int i = 0; i < 12; ++i)
			{
				const float x = -380.0f + next() * 700.0f, y = -180.0f + next() * 340.0f;
				boxes.Add(x, y, 0, x + 20.0f + next() * 60.0f, y + 20.0f + next() * 60.0f, 20.0f + next() * 108.0f);
			}
			AiWorld world = MakeWorld(boxes);
			NavGrid grid;
			if (!Nav_Build(grid, world, kBoundsMin, kBoundsMax, NavConfig()))
			{
				++failed;
				continue;
			}
			NavQuery query;
			for (int q = 0; q < 6; ++q)
			{
				const float from[3] = { -380.0f + next() * 760.0f, -180.0f + next() * 360.0f, 0.0f };
				const float to[3] = { -380.0f + next() * 760.0f, -180.0f + next() * 360.0f, 0.0f };
				NavPath path;
				const NavResult r = query.FindPath(grid, world, from, to, path);
				if (r != NavResult::Found)
					continue;
				++found;
				// Whatever was found must be walkable leg by leg and end near the goal's node
				bool clear = true;
				const float* prev = from;
				for (int i = 0; i < path.count; ++i)
				{
					const float start[3] = { prev[0], prev[1], prev[2] };
					clear = clear && (i == 0 || Nav_WalkClear(world, grid.config, start, path.points[i], 8.0f));
					prev = path.points[i];
				}
				CHECK(clear);
			}
		}
		CHECK(found > 40 && failed == 0);
	}
}

int main(int argc, char** argv)
{
	TestRelations();
	TestSight();
	TestHearing();
	TestMemory();
	TestBrainMoods();
	TestBrainCombat();
	TestBrainChoices();
	TestBrainSpecialMoods();
	TestSequences();
	TestNavBuild();
	TestNavPaths();
	TestNavSteps();
	TestMoverBasics();
	TestMoverGround();
	TestMoverAvoidance();
	TestWalkAroundWall();
	TestNavFuzz();
	if (argc > 1)
		TestAiMap(argv[1]);
	if (argc > 2)
		TestBoxRoomMap(argv[2]);
	if (g_failures == 0)
		std::printf("AiTest: all %d checks passed\n", g_checks);
	else
		std::printf("AiTest: %d of %d checks failed\n", g_failures, g_checks);
	return g_failures == 0 ? 0 : 1;
}
