// Test for the entity system without a window, renderer or file system: the FGD parser
// (oldsrc/Fgd.cpp), the entity core (oldsrc/Entity.cpp) and the engine's entity classes
// (oldsrc/EntityClasses.cpp), compiled from the engine's own sources.
//
// Checks FGD parsing (inheritance, helpers, defaults, flags, @include, comments, error
// recovery), then feeds the parser every truncation and random byte changes (fixed seed) of a
// valid file and a few hostile ones: it may report errors but must never crash or hang.
// Then keyvalues, handles and slot reuse, target firing order (multi_manager, trigger_relay,
// killtarget), delayed use, triggers touched by a box, level changes (trigger_changelevel asking
// once, not firing for a player who arrived inside it until the player left, use only; fireanddie),
// a door's travel on its own clock, a door
// blocked by something it cannot push and FGD defaults applied at spawn. Last, the class defaults
// of Half-Life's monsters, items and weapons: which model wins (map, FGD, game.dll, built-in
// table), the idle picked by activity with a fixed seed per entity, and dropping to the floor
// onto a brush below, and scripted_sequence playing a monster's action when used. Then the
// script state machine on a made-up actor (arrive, play, repeat, end, interrupt, lose the actor),
// the script entities on class-defaults monsters (walking to a mark, targeting by name and by class,
// the events they fire), monstermaker, trigger_auto and scripted_sentence.
//
// Usage: EntityTest [path to tools/oldsrc_test.fgd]
//   With a path, that file is parsed too and must load without errors.
// Exit code 0 = every check passed.

#include "Entity.h"
#include "EntityDefaults.h"
#include "Fgd.h"
#include "ScriptMachine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;

	void Check(bool condition, const std::string& message)
	{
		if (!condition)
		{
			if (g_failures < 50)
			{
				printf("FAIL: %s\n", message.c_str());
			}
			++g_failures;
		}
	}

	bool Near(float a, float b, float tolerance = 1e-3f)
	{
		return std::fabs(a - b) <= tolerance;
	}

	constexpr float kTick = 1.0f / 60.0f;

	void RunFor(float seconds)
	{
		const int ticks = static_cast<int>(std::lround(seconds / kTick));
		for (int i = 0; i < ticks; ++i)
		{
			Entity_RunFrame(kTick);
		}
	}

	// ---------------------------------------------------------------------------------------
	// A recording class: every use appends its targetname, so the order targets fire in shows
	// ---------------------------------------------------------------------------------------

	std::vector<std::string> g_used;
	std::vector<int> g_useTypes;

	void RecorderUse(Entity& self, Entity*, Entity*, int useType, float)
	{
		g_used.push_back(self.targetname);
		g_useTypes.push_back(useType);
	}

	void RecorderSpawn(Entity& self)
	{
		self.use = RecorderUse;
	}

	LINK_ENTITY_TO_CLASS(test_recorder, RecorderSpawn);

	std::string UsedList()
	{
		std::string list;
		for (const std::string& name : g_used)
		{
			list += (list.empty() ? "" : ",") + name;
		}
		return list;
	}

	// The world and the two wall brush models of the test map, as make_test_bsp.py builds them
	bool BrushBounds(int model, float mins[3], float maxs[3])
	{
		static const float kBounds[3][6] = {
			{ -512, -256, 0, 512, 256, 256 },
			{ 100, -32, 0, 164, 32, 96 },
			{ -160, -96, 0, -156, 96, 112 },
		};
		if (model < 0 || model > 2)
		{
			return false;
		}
		for (int i = 0; i < 3; ++i)
		{
			mins[i] = kBounds[model][i];
			maxs[i] = kBounds[model][i + 3];
		}
		return true;
	}

	void Print(int, const char*)
	{
	}

	void BeginMap()
	{
		Entity_BeginMap("maps/test.bsp", 3);
		Entity_SpawnMapEntities({ { { "classname", "worldspawn" } } });
		g_used.clear();
		g_useTypes.clear();
	}

	Entity* Spawn(const EntityKeyValues& keys)
	{
		Entity* entity = Entity_SpawnFromKeys(keys);
		Check(entity != nullptr, "spawn " + (keys.empty() ? std::string() : keys[0].second));
		return entity;
	}

	// ---------------------------------------------------------------------------------------
	// FGD
	// ---------------------------------------------------------------------------------------

	const char* const kFgdText = R"FGD(
// A comment, then classes in the Valve format
@BaseClass = Targetname [ targetname(target_source) : "Name" ]
@BaseClass size(-8 -8 -8, 8 8 8) = Sized []
@BaseClass base(Targetname) = Rendered
[
	rendermode(choices) : "Render mode" : 0 : "How it is drawn" =
	[
		0 : "Normal"
		5 : "Additive"
	]
	renderamt(integer) : "Amount" : 255
]
@PointClass base(Rendered, Sized) studio("models/thing.mdl") color(255 128 0) = monster_thing : "A thing " +
	"over two lines"
[
	health(integer) : "Health" : 50
	spawnflags(flags) =
	[
		1 : "First" : 1
		2 : "Second" : 0
		8 : "Fourth" : 1
	]
	empty(string) : "No default"
]
@SolidClass base(Targetname) = func_thing : "Brush" []
@PointClass sprite() base(Rendered) = env_thing [ model(sprite) : "Sprite" : "sprites/glow.spr" ]
@PointClass iconsprite("sprites/icon.spr") = info_thing []
)FGD";

	const FgdKey* FindKey(const FgdClass& fgdClass, const char* name)
	{
		for (const FgdKey& key : fgdClass.keys)
		{
			if (key.name == name)
			{
				return &key;
			}
		}
		return nullptr;
	}

	void TestFgdParse()
	{
		FgdDatabase db;
		std::vector<std::string> errors;
		const size_t count = db.Parse(kFgdText, "test.fgd", {}, &errors);
		Check(count == 7, "FGD class count " + std::to_string(count));
		Check(errors.empty(), "FGD errors on a valid file: " + (errors.empty() ? std::string() : errors[0]));

		const FgdClass* thing = db.Find("MONSTER_THING");
		Check(thing && thing->type == FgdClassType::Point, "case-insensitive find");
		FgdClass resolved;
		Check(db.Resolve("monster_thing", resolved), "resolve");
		Check(resolved.model == "models/thing.mdl", "studio() model");
		Check(resolved.hasSize && Near(resolved.mins[0], -8) && Near(resolved.maxs[2], 8), "size() inherited from a base");
		Check(resolved.hasColor && resolved.color[0] == 255 && resolved.color[1] == 128, "color()");
		Check(resolved.description == "A thing over two lines", "description joined with +: \"" + resolved.description + "\"");
		const FgdKey* rendermode = FindKey(resolved, "rendermode");
		const FgdKey* health = FindKey(resolved, "health");
		const FgdKey* flags = FindKey(resolved, "spawnflags");
		const FgdKey* empty = FindKey(resolved, "empty");
		Check(FindKey(resolved, "targetname") != nullptr, "key from the base's base");
		Check(rendermode && rendermode->hasDefault && rendermode->defaultValue == "0" && rendermode->choices.size() == 2 &&
			rendermode->description == "How it is drawn", "choices key");
		Check(health && health->defaultValue == "50", "integer default");
		Check(flags && FgdFlagsDefault(*flags) == "9", "flags default 1 + 8");
		Check(empty && !empty->hasDefault, "key without a default");

		FgdClass sprite;
		Check(db.Resolve("env_thing", sprite) && sprite.spriteFromKey, "sprite() reads the model key");
		FgdClass icon;
		Check(db.Resolve("info_thing", icon) && icon.iconSprite == "sprites/icon.spr" && icon.model.empty() && icon.sprite.empty(),
			"iconsprite is not a model");
		Check(db.Find("func_thing") && db.Find("func_thing")->type == FgdClassType::Solid, "solid class");

		// A later definition replaces the earlier one
		db.Parse("@PointClass = monster_thing : \"Replaced\" []", "second.fgd", {}, &errors);
		Check(db.Find("monster_thing") && db.Find("monster_thing")->description == "Replaced", "redefinition replaces");

		// One broken entry does not lose the next ones
		FgdDatabase broken;
		errors.clear();
		broken.Parse("@PointClass = good_one []\n@PointClass base( = bad [ key(\n@PointClass = good_two [ a(string) : \"A\" ]\n",
			"broken.fgd", {}, &errors);
		Check(!errors.empty(), "broken entry reported");
		Check(broken.Find("good_one") && broken.Find("good_two"), "parsing resumes at the next @");
	}

	void TestFgdInclude()
	{
		auto loader = [](const std::string& path, const std::string&, std::string& outText, std::string& outResolved)
			{
				outResolved = path;
				if (path == "base.fgd")
				{
					outText = "@BaseClass = Shared [ shared(integer) : \"Shared\" : 7 ]";
					return true;
				}
				if (path == "self.fgd")
				{
					outText = "@include \"self.fgd\"\n@PointClass = in_self []";
					return true;
				}
				return false;
			};
		FgdDatabase db;
		std::vector<std::string> errors;
		db.Parse("@include \"base.fgd\"\n@PointClass base(Shared) = uses_shared []", "main.fgd", loader, &errors);
		FgdClass resolved;
		Check(db.Resolve("uses_shared", resolved) && resolved.keys.size() == 1 && resolved.keys[0].defaultValue == "7", "@include base");
		Check(errors.empty(), "@include without errors");

		errors.clear();
		db.Parse("@include \"self.fgd\"", "loop.fgd", loader, &errors);
		Check(!errors.empty(), "include loop reported");
		Check(db.Find("in_self") != nullptr, "include loop still reads the file");

		errors.clear();
		db.Parse("@include \"missing.fgd\"\n@PointClass = after_missing []", "missing_main.fgd", loader, &errors);
		Check(!errors.empty() && db.Find("after_missing"), "missing include reported, rest read");

		// A base cycle must not recurse forever
		FgdDatabase cycle;
		cycle.Parse("@BaseClass base(B) = A [ a(string) : \"a\" ]\n@BaseClass base(A) = B [ b(string) : \"b\" ]\n@PointClass base(A) = c_point []",
			"cycle.fgd", {}, &errors);
		Check(cycle.Resolve("c_point", resolved), "resolve through a base cycle");

		// Every class naming the one before twice: walking each path would take 2^30 steps
		std::string doubled = "@BaseClass = B0 [ k0(string) : \"k\" : \"0\" ]\n";
		for (int i = 1; i <= 30; ++i)
		{
			const std::string before = "B" + std::to_string(i - 1);
			doubled += "@BaseClass base(" + before + ", " + before + ") = B" + std::to_string(i) + " [ k" + std::to_string(i) +
				"(string) : \"k\" : \"" + std::to_string(i) + "\" ]\n";
		}
		FgdDatabase wide;
		wide.Parse(doubled, "doubled.fgd", {}, &errors);
		Check(wide.Resolve("B30", resolved) && resolved.keys.size() == 31, "repeated bases merged once: " + std::to_string(resolved.keys.size()));
	}

	void ParseAndResolve(const std::string& text)
	{
		FgdDatabase db;
		std::vector<std::string> errors;
		db.Parse(text, "fuzz.fgd", {}, &errors);
		FgdClass resolved;
		db.ForEach([&](const FgdClass& fgdClass) { db.Resolve(fgdClass.name, resolved); });
	}

	void TestFgdFuzz()
	{
		const std::string text = kFgdText;
		size_t parses = 0;
		for (size_t length = 0; length <= text.size(); ++length)
		{
			ParseAndResolve(text.substr(0, length));
			++parses;
		}
		std::mt19937 random(12345);
		static const char kInteresting[] = "@[]()\":+=,\\/\n\t 0123456789-";
		for (int round = 0; round < 3000; ++round)
		{
			std::string mutated = text;
			const int changes = 1 + static_cast<int>(random() % 8);
			for (int i = 0; i < changes; ++i)
			{
				const size_t at = random() % mutated.size();
				switch (random() % 4)
				{
				case 0: mutated[at] = static_cast<char>(random() & 0xFF); break;
				case 1: mutated[at] = kInteresting[random() % (sizeof(kInteresting) - 1)]; break;
				case 2: mutated.erase(at, 1 + random() % 16); break;
				default: mutated.insert(at, 1, kInteresting[random() % (sizeof(kInteresting) - 1)]); break;
				}
				if (mutated.empty())
				{
					mutated = "@";
				}
			}
			ParseAndResolve(mutated);
			++parses;
		}
		static const char* const kHostile[] = {
			"", "@", "@@@@", "[[[[", "]]]]", "\"", "@PointClass", "@PointClass =", "@PointClass = x [",
			"@PointClass = x [ k(", "@PointClass = x [ k(string) : \"unterminated", "@PointClass size(1 2 3 = x []",
			"@PointClass color(999999999999 -5 x) = x []", "@PointClass = x [ f(flags) = [ 1 : ",
			"@PointClass = x [ c(choices) : \"C\" : 0 = [ 0 : ] ]", "// only a comment", "@include", "@include \"",
			"@PointClass base(x) = x []", "@PointClass = \"quoted name\" []",
		};
		for (const char* hostile : kHostile)
		{
			ParseAndResolve(hostile);
			++parses;
		}
		ParseAndResolve("@PointClass = deep " + std::string(100000, '['));
		ParseAndResolve("@PointClass = long [ k(string) : \"" + std::string(100000, 'x') + "\" ]");
		Check(parses > 3000, "fuzz ran");
	}

	void TestFgdFile(const char* path)
	{
		std::ifstream file(path, std::ios::binary);
		Check(file.good(), std::string("cannot read ") + path);
		const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		FgdDatabase db;
		std::vector<std::string> errors;
		const size_t count = db.Parse(text, path, {}, &errors);
		Check(errors.empty(), std::string("errors in ") + path + (errors.empty() ? "" : ": " + errors[0]));
		Check(count > 0, "classes in the test FGD");
		FgdClass monster;
		Check(db.Resolve("monster_oldsrc_test", monster) && monster.model == "models/oldsrc_test.mdl" && monster.hasSize,
			"monster_oldsrc_test gets a studio model and a size");
	}

	// ---------------------------------------------------------------------------------------
	// Entities
	// ---------------------------------------------------------------------------------------

	void TestKeyValues()
	{
		BeginMap();
		Entity* entity = Spawn({ { "classname", "info_target" }, { "Origin", "1 2 3" }, { "angle", "90" }, { "TargetName", "Named" },
			{ "custom", "a" }, { "custom", "b" }, { "renderamt", "128" }, { "rendercolor", "10 20 30" }, { "spawnflags", "6" } });
		if (!entity)
			return;
		Check(Near(entity->origin[0], 1) && Near(entity->origin[1], 2) && Near(entity->origin[2], 3), "origin key, any case");
		Check(Near(entity->angles[1], 90), "angle is the yaw");
		Check(entity->targetname == "Named", "targetname keeps its case");
		Check(Near(entity->renderamt, 128) && Near(entity->rendercolor[2], 30) && entity->spawnflags == 6, "render keys and spawnflags");
		Check(entity->keyValues.size() == 9, "every key kept, duplicates included");
		const std::string* custom = Entity_FindKey(*entity, "CUSTOM");
		Check(custom != nullptr, "case-insensitive lookup");
		Entity_SetKeyValue(*entity, "renderamt", "64");
		Check(Near(entity->renderamt, 64), "setting a common key updates the field");
		Entity_SetKeyValue(*entity, "newkey", "x");
		std::string value;
		Check(Entity_GetKeyValue(*entity, "newkey", value) && value == "x", "new key added");
		Check(Entity_KeyInt(*entity, "missing", 42) == 42 && Near(Entity_KeyFloat(*entity, "renderamt", 0), 64), "typed lookups");

		Entity* down = Spawn({ { "classname", "info_target" }, { "angle", "-2" } });
		Check(down && Near(down->angles[0], 90) && Near(down->angles[1], 0), "angle -2 points down");
		Entity* both = Spawn({ { "classname", "info_target" }, { "angles", "10 20 30" }, { "angle", "90" } });
		Check(both && Near(both->angles[1], 20), "angles wins over angle");

		Entity* unknown = Spawn({ { "classname", "monster_nothing" }, { "model", "models/nothing.mdl" }, { "origin", "5 5 5" } });
		Check(unknown && unknown->modelKind == EntityModelKind::Studio && unknown->model == "models/nothing.mdl",
			"unknown class keeps its model");
		Check(Entity_FindByClassname(nullptr, "monster_nothing") == unknown, "find by classname");
		Check(Entity_FindByTargetname(nullptr, "Named") == entity && Entity_FindByTargetname(nullptr, "named") == nullptr,
			"find by targetname is case-sensitive");
		const float centre[3] = { 0, 0, 0 };
		int inSphere = 0;
		for (Entity* found = Entity_FindInSphere(nullptr, centre, 10.0f); found; found = Entity_FindInSphere(found, centre, 10.0f))
		{
			++inSphere;
		}
		Check(inSphere >= 2, "find in sphere");
	}

	void TestHandles()
	{
		BeginMap();
		Check(Entity_ByIndex(ENTITY_WORLD) && Entity_ByIndex(ENTITY_WORLD)->classname == "worldspawn", "worldspawn is entity 0");
		Check(Entity_ByIndex(ENTITY_PLAYER) && Entity_ByIndex(ENTITY_PLAYER)->classname == "player", "player is entity 1");
		// Player movement moves it; the entity tick must not move it on its own as well
		Check(Entity_ByIndex(ENTITY_PLAYER) && Entity_ByIndex(ENTITY_PLAYER)->movetype == MOVETYPE_WALK &&
			Entity_ByIndex(ENTITY_PLAYER)->solid == SOLID_SLIDEBOX, "player walks and is a slide box");
		Entity* first = Spawn({ { "classname", "info_target" } });
		Entity* second = Spawn({ { "classname", "info_target" } });
		if (!first || !second)
			return;
		const u32 index = first->index;
		const EntityHandle oldHandle = first->Handle();
		Check(Entity_FromHandle(oldHandle) == first, "handle finds its entity");
		Entity_Remove(*first);
		Check(Entity_FromHandle(oldHandle) == first, "removal is deferred");
		Check(Entity_FindByClassname(nullptr, "info_target") == second, "a removed entity is not found");
		Entity_FreeRemoved();
		Check(Entity_FromHandle(oldHandle) == nullptr, "freed slot: old handle stale");
		Entity* reused = Spawn({ { "classname", "info_target" } });
		Check(reused && reused->index == index, "lowest free slot reused");
		Check(reused && reused->Handle() != oldHandle && Entity_FromHandle(oldHandle) == nullptr, "new serial, old handle still stale");
		Check(Entity_FromHandle(INVALID_HANDLE) == nullptr && Entity_FromHandle(0xFFFFFFFFu) == nullptr, "invalid handles");

		// The world and the player cannot be removed
		Entity_Remove(*Entity_ByIndex(ENTITY_WORLD));
		Entity_FreeRemoved();
		Check(Entity_ByIndex(ENTITY_WORLD) != nullptr, "worldspawn stays");

		// Serials wrap without ever being 0, which would make handle 0 valid again
		Entity* churn = Spawn({ { "classname", "info_target" } });
		bool zeroSerial = false;
		for (int i = 0; i < 70000 && churn; ++i)
		{
			Entity_Remove(*churn);
			Entity_FreeRemoved();
			churn = Entity_SpawnFromKeys({ { "classname", "info_target" } });
			zeroSerial |= churn && churn->serial == 0;
		}
		Check(churn && !zeroSerial, "serial never 0");

		// Once the map runs, a slot is left alone for half a second after it was freed, so an
		// entity made and removed every tick does not wear out one slot's serials
		BeginMap();
		RunFor(1.5f);
		Entity* shortLived = Spawn({ { "classname", "info_target" } });
		const u32 shortIndex = shortLived ? shortLived->index : 0;
		if (shortLived)
			Entity_Remove(*shortLived);
		RunFor(kTick);
		Entity* soon = Spawn({ { "classname", "info_target" } });
		Check(soon && soon->index != shortIndex, "a slot just freed is not reused at once");
		RunFor(0.6f);
		Entity* later = Spawn({ { "classname", "info_target" } });
		Check(later && later->index == shortIndex, "after half a second it is");

		// A handle kept from the map before does not reach the entity now in its slot
		BeginMap();
		Entity* previous = Spawn({ { "classname", "info_target" } });
		const EntityHandle previousHandle = previous ? previous->Handle() : INVALID_HANDLE;
		const EntityHandle previousWorld = Entity_ByIndex(ENTITY_WORLD)->Handle();
		BeginMap();
		Entity* next = Spawn({ { "classname", "info_target" } });
		Check(next && previous && next->index == (previousHandle & ENTITY_INDEX_MASK), "the next map reuses the slot");
		Check(Entity_FromHandle(previousHandle) == nullptr && Entity_FromHandle(previousWorld) == nullptr, "handles of the map before are stale");

		// info_null removes itself at spawn
		BeginMap();
		Entity_SpawnMapEntities({ { { "classname", "worldspawn" } }, { { "classname", "info_null" }, { "targetname", "gone" } } });
		Check(Entity_FindByTargetname(nullptr, "gone") == nullptr, "info_null removed");
	}

	void TestFiringOrder()
	{
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "a" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "b" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "c" } });
		// multi_manager fires its keys sorted by delay; equal delays keep the key order
		Spawn({ { "classname", "multi_manager" }, { "targetname", "mm" }, { "a", "0.2" }, { "b", "0" }, { "c", "0.1" }, { "b#2", "0.1" },
			{ "a#1", "0" } });
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "relay" }, { "target", "mm" } });
		RunFor(0.1f);
		g_used.clear();
		Entity_FireTargets("relay", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(0.05f);
		Check(UsedList() == "b,a", "delay 0 first, in key order: " + UsedList());
		RunFor(0.1f);
		Check(UsedList() == "b,a,c,b", "then 0.1: " + UsedList());
		RunFor(0.1f);
		Check(UsedList() == "b,a,c,b,a", "then 0.2: " + UsedList());

		// A target that names several entities fires them all in index order
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "same" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "other" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "same" } });
		Entity_FireTargets("same", nullptr, nullptr, USE_ON, 0.0f);
		Check(UsedList() == "same,same", "every entity with the name: " + UsedList());
		Check(g_useTypes.size() == 2 && g_useTypes[0] == USE_ON, "use type passed on");

		// trigger_relay's triggerstate turns the use type into off/on/toggle
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "t" } });
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "r" }, { "target", "t" }, { "triggerstate", "0" } });
		Entity_FireTargets("r", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(kTick);
		Check(g_useTypes.size() == 1 && g_useTypes[0] == USE_OFF, "triggerstate 0 sends off");

		// Targets that fire each other in a loop are cut off instead of overflowing the stack
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "seen" } });
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "ping" }, { "target", "pong" } });
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "pong" }, { "target", "ping" } });
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "pong" }, { "target", "seen" } });
		Entity_FireTargets("ping", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(!g_used.empty() && g_used.size() < 64, "a relay loop stops: " + std::to_string(g_used.size()));
		g_used.clear();
		Entity_FireTargets("pong", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(!g_used.empty(), "the next chain fires again after a loop was cut");
		// Two entities share the name the loop fires: every level doubles, so the depth limit
		// alone would leave billions of uses
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "pong" }, { "target", "ping" } });
		g_used.clear();
		Entity_FireTargets("ping", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(!g_used.empty() && g_used.size() < 8192, "a branching loop is cut off too: " + std::to_string(g_used.size()));

		// A multithreaded multi_manager naming itself makes a bounded number of copies
		BeginMap();
		Spawn({ { "classname", "multi_manager" }, { "targetname", "self" }, { "self", "0" }, { "spawnflags", "1" } });
		const u32 before = Entity_Count();
		Entity_FireTargets("self", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(Entity_Count() - before < 70, "multi_manager copies bounded: " + std::to_string(Entity_Count() - before));
		RunFor(kTick);
		int managers = 0;
		Entity_ForEach([&](Entity& entity) { managers += entity.classname == "multi_manager" ? 1 : 0; });
		Check(managers == 1, "the copies remove themselves: " + std::to_string(managers));
	}

	void TestDelayAndKill()
	{
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "late" } });
		Spawn({ { "classname", "info_target" }, { "targetname", "victim" } });
		Entity* relay = Spawn({ { "classname", "trigger_relay" }, { "targetname", "r" }, { "target", "late" }, { "killtarget", "victim" },
			{ "delay", "0.5" } });
		if (!relay)
			return;
		Entity_Use(*relay, nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(0.25f);
		Check(g_used.empty(), "delay 0.5: not fired after 0.25 s");
		Check(Entity_FindByTargetname(nullptr, "victim") != nullptr, "killtarget waits for the delay too");
		RunFor(0.35f);
		Check(UsedList() == "late", "fired after the delay: " + UsedList());
		Check(Entity_FindByTargetname(nullptr, "victim") == nullptr, "killtarget removed its target");
		int delayed = 0;
		Entity_ForEach([&](Entity& entity) { delayed += entity.classname == "DelayedUse" ? 1 : 0; });
		Check(delayed == 0, "the DelayedUse helper removed itself");

		// A one-shot relay removes itself after firing
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "once" }, { "target", "late" }, { "spawnflags", "1" } });
		Entity_FireTargets("once", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(kTick);
		Check(Entity_FindByTargetname(nullptr, "once") == nullptr, "trigger_relay spawnflag 1 removes itself");
	}

	void TestTriggers()
	{
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "hit" } });
		Entity* trigger = Spawn({ { "classname", "trigger_once" }, { "origin", "0 0 64" }, { "mins", "-32 -128 -64" },
			{ "maxs", "32 128 64" }, { "target", "hit" } });
		if (!trigger)
			return;
		Check(trigger->solid == SOLID_TRIGGER, "trigger is SOLID_TRIGGER");
		Check((trigger->effects & EF_NODRAW) != 0, "trigger not drawn");
		Entity* player = Entity_ByIndex(ENTITY_PLAYER);
		const float outsideMins[3] = { -300, -16, 0 };
		const float outsideMaxs[3] = { -268, 16, 72 };
		Entity_TouchTriggers(outsideMins, outsideMaxs, *player);
		RunFor(kTick);
		Check(g_used.empty(), "a box outside does not touch");
		const float insideMins[3] = { -16, -16, 28 };
		const float insideMaxs[3] = { 16, 16, 100 };
		Entity_TouchTriggers(insideMins, insideMaxs, *player);
		RunFor(kTick);
		Check(UsedList() == "hit", "the player's box in the trigger fires it: " + UsedList());
		Entity_TouchTriggers(insideMins, insideMaxs, *player);
		RunFor(kTick);
		Check(UsedList() == "hit", "trigger_once fires once");
		// Removed a tenth of a second later, as GoldSrc's trigger_once does
		RunFor(0.2f);
		Check(Entity_FindByClassname(nullptr, "trigger_once") == nullptr, "trigger_once removed after firing");

		// trigger_multiple waits between firings
		g_used.clear();
		Spawn({ { "classname", "trigger_multiple" }, { "origin", "0 0 64" }, { "mins", "-32 -32 -32" }, { "maxs", "32 32 32" },
			{ "target", "hit" }, { "wait", "1" } });
		for (int i = 0; i < 30; ++i)
		{
			Entity_TouchTriggers(insideMins, insideMaxs, *player);
			RunFor(kTick);
		}
		Check(UsedList() == "hit", "trigger_multiple waits: " + UsedList());
		RunFor(1.0f);
		Entity_TouchTriggers(insideMins, insideMaxs, *player);
		RunFor(kTick);
		Check(UsedList() == "hit,hit", "trigger_multiple fires again after wait: " + UsedList());

		// Only clients (and monsters with the flag) set off a trigger
		g_used.clear();
		Entity* other = Spawn({ { "classname", "info_target" }, { "origin", "0 0 64" } });
		RunFor(2.0f);
		if (other)
		{
			Entity_TouchTriggers(insideMins, insideMaxs, *other);
		}
		RunFor(kTick);
		Check(g_used.empty(), "a plain entity does not fire a trigger");
	}

	// What trigger_changelevel asked the host for
	struct ChangeLevelRequest
	{
		std::string map;
		std::string landmark;
		std::string changeTarget;
		float changeDelay = 0.0f;
	};
	std::vector<ChangeLevelRequest> g_changeLevels;

	void RecordChangeLevel(const char* map, const char* landmark, const char* changeTarget, float changeDelay)
	{
		g_changeLevels.push_back({ map, landmark, changeTarget, changeDelay });
	}

	void PlacePlayer(float x, float y, float z)
	{
		Entity* player = Entity_ByIndex(ENTITY_PLAYER);
		const float origin[3] = { x, y, z };
		Entity_SetOrigin(*player, origin);
		Entity_TouchTriggers(*player);
	}

	void TestChangeLevel()
	{
		BeginMap();
		g_changeLevels.clear();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "hit" } });
		Entity* landmark = Spawn({ { "classname", "info_landmark" }, { "targetname", "link" }, { "origin", "512 0 64" } });
		Check(landmark && landmark->solid == SOLID_NOT && Entity_FindByTargetname(nullptr, "link") == landmark, "info_landmark is a named point");
		// The player (entity 1) starts at the map origin, far from the trigger
		Entity* trigger = Spawn({ { "classname", "trigger_changelevel" }, { "origin", "512 0 64" }, { "mins", "-16 -128 -64" },
			{ "maxs", "16 128 64" }, { "map", "test_box2" }, { "landmark", "link" }, { "changetarget", "arrived" },
			{ "changedelay", "0.5" }, { "target", "hit" } });
		if (!trigger)
			return;
		Check(trigger->solid == SOLID_TRIGGER && (trigger->effects & EF_NODRAW) != 0, "trigger_changelevel is an invisible trigger");
		RunFor(kTick);
		PlacePlayer(500, 0, 36);
		Check(g_changeLevels.size() == 1, "the player walking in asks for the change: " + std::to_string(g_changeLevels.size()));
		if (!g_changeLevels.empty())
		{
			const ChangeLevelRequest& request = g_changeLevels[0];
			Check(request.map == "test_box2" && request.landmark == "link" && request.changeTarget == "arrived" && Near(request.changeDelay, 0.5f),
				"the request carries map, landmark, changetarget and changedelay");
		}
		Check(UsedList() == "hit", "trigger_changelevel fires its own target: " + UsedList());
		// Several commands per tick touch it again, and so does every tick the player stays inside
		PlacePlayer(501, 0, 36);
		for (int i = 0; i < 30; ++i)
		{
			PlacePlayer(502, 0, 36);
			RunFor(kTick);
		}
		Check(g_changeLevels.size() == 1, "asked once while the player stays inside: " + std::to_string(g_changeLevels.size()));
		PlacePlayer(0, 0, 36);
		RunFor(0.2f);
		PlacePlayer(500, 0, 36);
		Check(g_changeLevels.size() == 2, "left and walked in again, it asks again: " + std::to_string(g_changeLevels.size()));

		// A player who arrives inside one (the landmark offset of the way back, a spawn point in it)
		// is not sent straight back: the trigger waits until the player has left it
		BeginMap();
		g_changeLevels.clear();
		PlacePlayer(-400, 0, 36);
		Spawn({ { "classname", "trigger_changelevel" }, { "origin", "-400 0 64" }, { "mins", "-16 -128 -64" },
			{ "maxs", "16 128 64" }, { "map", "test_box" }, { "landmark", "link" } });
		for (int i = 0; i < 60; ++i)
		{
			PlacePlayer(-400.0f + static_cast<float>(i % 3), 0, 36);
			RunFor(kTick);
		}
		Check(g_changeLevels.empty(), "standing where it arrived, inside the trigger, does not change the level");
		PlacePlayer(-340, 0, 36);
		RunFor(0.2f);
		Check(g_changeLevels.empty(), "stepping out does not change the level");
		PlacePlayer(-390, 0, 36);
		Check(g_changeLevels.size() == 1 && g_changeLevels[0].map == "test_box", "walking back in after leaving does");

		// Spawnflag 2: only a use changes the level; a plain entity never does
		BeginMap();
		g_changeLevels.clear();
		Spawn({ { "classname", "trigger_changelevel" }, { "targetname", "exit" }, { "origin", "0 0 64" }, { "mins", "-32 -32 -64" },
			{ "maxs", "32 32 64" }, { "map", "next" }, { "spawnflags", "2" } });
		Entity* thing = Spawn({ { "classname", "info_target" }, { "origin", "0 0 36" } });
		RunFor(0.2f);
		PlacePlayer(0, 0, 36);
		if (thing)
			Entity_TouchTriggers(*thing);
		RunFor(kTick);
		Check(g_changeLevels.empty(), "a use-only trigger_changelevel ignores touches");
		Entity_FireTargets("exit", Entity_ByIndex(ENTITY_PLAYER), nullptr, USE_TOGGLE, 0.0f);
		Check(g_changeLevels.size() == 1 && g_changeLevels[0].map == "next" && g_changeLevels[0].landmark.empty(), "a use changes the level");
		Spawn({ { "classname", "trigger_changelevel" }, { "origin", "0 0 64" }, { "mins", "-32 -32 -64" }, { "maxs", "32 32 64" } });
		RunFor(0.2f);
		PlacePlayer(0, 1, 36);
		Check(g_changeLevels.size() == 1, "without a map it asks for nothing");

		// fireanddie: what a level change leaves on the new map to fire changetarget after changedelay
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "arrived" } });
		Spawn({ { "classname", "fireanddie" }, { "target", "arrived" }, { "delay", "0.5" } });
		RunFor(0.4f);
		Check(g_used.empty(), "changetarget waits changedelay");
		RunFor(0.2f);
		Check(UsedList() == "arrived", "changetarget fires after changedelay: " + UsedList());
		RunFor(0.1f);
		Check(Entity_FindByClassname(nullptr, "fireanddie") == nullptr, "fireanddie goes away");
	}

	// Brush model 1 as a wedge: only the half of its bounds with y below x - 132 is inside
	bool WedgeHasBox(int model, const float origin[3], const float[3], const float boxMins[3], const float boxMaxs[3])
	{
		const float x = (boxMins[0] + boxMaxs[0]) * 0.5f - origin[0];
		const float y = (boxMins[1] + boxMaxs[1]) * 0.5f - origin[1];
		return model == 1 && y < x - 132.0f;
	}

	void TestBrushTrigger()
	{
		EntityHost host = Entity_GetHost();
		host.brushModelHasBox = WedgeHasBox;
		Entity_SetHost(host);
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "hit" } });
		Spawn({ { "classname", "trigger_multiple" }, { "model", "*1" }, { "target", "hit" }, { "wait", "0.1" } });
		Entity* player = Entity_ByIndex(ENTITY_PLAYER);
		// Inside the brush's bounds (x 100..164, y -32..32) on the empty side of the wedge
		const float emptyMins[3] = { 104, 8, 0 };
		const float emptyMaxs[3] = { 112, 16, 8 };
		Entity_TouchTriggers(emptyMins, emptyMaxs, *player);
		RunFor(0.2f);
		Check(g_used.empty(), "the empty part of a trigger brush's bounds does not fire it");
		const float solidMins[3] = { 152, -24, 0 };
		const float solidMaxs[3] = { 160, -16, 8 };
		Entity_TouchTriggers(solidMins, solidMaxs, *player);
		RunFor(0.2f);
		Check(UsedList() == "hit", "inside the brush it fires: " + UsedList());
		host.brushModelHasBox = nullptr;
		Entity_SetHost(host);
	}

	void TestDoorAndToggle()
	{
		BeginMap();
		Spawn({ { "classname", "test_recorder" }, { "targetname", "opened" } });
		Entity* door = Spawn({ { "classname", "func_door" }, { "model", "*1" }, { "targetname", "door" }, { "angle", "90" },
			{ "speed", "64" }, { "lip", "8" }, { "wait", "-1" }, { "target", "opened" } });
		if (!door)
			return;
		Check(door->movetype == MOVETYPE_PUSH && door->solid == SOLID_BSP, "door is a solid pusher");
		Check(Near(door->angles[1], 0), "door angles cleared after reading the direction");
		std::vector<EntitySolidBrush> solids;
		Entity_GetSolidBrushes(solids);
		Check(solids.size() == 1 && solids[0].brushModel == 1, "the door is in the solid brush list");
		Entity_FireTargets("door", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(0.5f);
		Check(door->origin[1] > 20.0f && door->origin[1] < 40.0f, "door half way after 0.5 s: " + std::to_string(door->origin[1]));
		Check(g_used.empty(), "door target not fired before it is open");
		RunFor(1.0f);
		// 64 units wide, less the 2 GoldSrc keeps and the lip of 8
		Check(Near(door->origin[1], 54.0f, 0.01f) && Near(door->origin[0], 0.0f, 0.01f), "door open at 54: " + std::to_string(door->origin[1]));
		Check(UsedList() == "opened", "door fires its target when open: " + UsedList());
		Check(door->absmin[1] > 54.0f - 32.0f - 2.0f, "absolute bounds follow the door");
		RunFor(5.0f);
		Check(Near(door->origin[1], 54.0f, 0.01f), "wait -1 stays open");

		Entity* wall = Spawn({ { "classname", "func_wall_toggle" }, { "model", "*2" }, { "targetname", "fence" } });
		if (!wall)
			return;
		Check((wall->effects & EF_NODRAW) == 0 && wall->solid == SOLID_BSP, "func_wall_toggle starts on");
		Entity_FireTargets("fence", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check((wall->effects & EF_NODRAW) != 0 && wall->solid == SOLID_NOT, "toggled off");
		Entity_FireTargets("fence", nullptr, nullptr, USE_OFF, 0.0f);
		Check((wall->effects & EF_NODRAW) != 0, "off stays off");
		Entity_FireTargets("fence", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check((wall->effects & EF_NODRAW) == 0 && wall->solid == SOLID_BSP, "toggled back on");
	}

	// The push hook, standing in for the player: refuses while blocked, and records the moves
	bool g_pushBlocked = false;
	float g_pushedTotal[3] = {};
	int g_pushCalls = 0;

	float g_turnedTotal[3] = {};

	bool PushEntities(Entity&, const float move[3], const float amove[3], EntityHandle* outBlocker)
	{
		++g_pushCalls;
		for (int i = 0; i < 3; ++i)
			g_turnedTotal[i] += amove[i];
		if (g_pushBlocked)
		{
			*outBlocker = Entity_ByIndex(ENTITY_PLAYER)->Handle();
			return false;
		}
		for (int i = 0; i < 3; ++i)
			g_pushedTotal[i] += move[i];
		return true;
	}

	void TestBlockedDoor()
	{
		EntityHost host = Entity_GetHost();
		host.pushEntities = PushEntities;
		Entity_SetHost(host);
		BeginMap();
		Entity* door = Spawn({ { "classname", "func_door" }, { "model", "*1" }, { "targetname", "door" }, { "angle", "90" },
			{ "speed", "64" }, { "lip", "8" }, { "wait", "-1" } });
		if (door)
		{
			RunFor(0.5f);
			Check(g_pushCalls == 0, "a door at rest pushes nothing");
			Entity_FireTargets("door", nullptr, nullptr, USE_TOGGLE, 0.0f);
			RunFor(0.25f);
			const float before = door->origin[1];
			const double ltimeBefore = door->ltime;
			Check(before > 10.0f && Near(g_pushedTotal[1], before, 0.01f), "moves pushed what was in the way: " + std::to_string(g_pushedTotal[1]));
			g_pushBlocked = true;
			RunFor(1.0f);
			Check(Near(door->origin[1], before) && door->ltime == ltimeBefore, "a blocked door stays and its clock stops: " + std::to_string(door->origin[1]));
			g_pushBlocked = false;
			RunFor(2.0f);
			Check(Near(door->origin[1], 54.0f, 0.01f), "unblocked, the door goes on to open: " + std::to_string(door->origin[1]));
			Check(Near(g_pushedTotal[1], 54.0f, 0.01f) && Near(g_pushedTotal[0], 0.0f), "pushes add up to the door's travel: " + std::to_string(g_pushedTotal[1]));
		}

		// A turning brush mover passes its turn on, so what it carries turns with it
		BeginMap();
		Entity* spinner = Spawn({ { "classname", "func_turning_thing" }, { "model", "*1" }, { "avelocity", "0 90 0" }, { "nextthink", "1000" } });
		if (spinner)
		{
			RunFor(0.5f);
			Check(Near(g_turnedTotal[1], spinner->angles[1], 0.01f) && Near(spinner->angles[1], 45.0f, 0.1f),
				"the turn is passed to the push: " + std::to_string(g_turnedTotal[1]));
		}

		// A door that closes by itself turns back when it comes down on something it cannot push
		BeginMap();
		Entity* autoDoor = Spawn({ { "classname", "func_door" }, { "model", "*1" }, { "targetname", "auto" }, { "angle", "90" },
			{ "speed", "64" }, { "lip", "8" }, { "wait", "1" } });
		if (autoDoor)
		{
			Entity_FireTargets("auto", nullptr, nullptr, USE_TOGGLE, 0.0f);
			RunFor(2.5f); // open (0.84 s), waits 1 s, then closing
			const float closing = autoDoor->origin[1];
			Check(closing < 54.0f && closing > 10.0f, "the door is on its way down: " + std::to_string(closing));
			g_pushBlocked = true;
			RunFor(kTick);
			g_pushBlocked = false;
			RunFor(0.25f);
			Check(autoDoor->origin[1] > closing + 5.0f, "blocked going down, it goes back up: " + std::to_string(autoDoor->origin[1]));
		}
		host.pushEntities = nullptr;
		Entity_SetHost(host);
	}

	// Game classes as game.dll registers them: a parent whose spawn makes a child of another
	// game class, as a weapon spawning its pickup sprite would
	int g_childSpawns = 0;

	void GameChildSpawn(EntityHandle)
	{
		++g_childSpawns;
	}

	void GameParentSpawn(EntityHandle self)
	{
		Entity* parent = Entity_FromHandle(self);
		Spawn({ { "classname", "test_game_child" }, { "origin", parent ? "1 2 3" : "0 0 0" } });
	}

	int CountClass(const char* classname)
	{
		int count = 0;
		Entity_ForEach([&](Entity& entity) { count += entity.classname == classname ? 1 : 0; });
		return count;
	}

	void TestGameReload()
	{
		Entity_RegisterGameClass("test_game_parent", GameParentSpawn);
		Entity_RegisterGameClass("test_game_child", GameChildSpawn);
		BeginMap();
		Spawn({ { "classname", "test_game_parent" } });
		Spawn({ { "classname", "test_game_child" } }); // one of its own, made by no spawn function
		Check(CountClass("test_game_parent") == 1 && CountClass("test_game_child") == 2, "parent made its child");
		for (int reload = 0; reload < 3; ++reload)
		{
			Entity_GameUnloading();
			Entity_RegisterGameClass("test_game_parent", GameParentSpawn);
			Entity_RegisterGameClass("test_game_child", GameChildSpawn);
			g_childSpawns = 0;
			Entity_GameLoaded();
			Check(CountClass("test_game_parent") == 1 && CountClass("test_game_child") == 2,
				"a reload does not double the children: " + std::to_string(CountClass("test_game_child")));
			// The parent's new child and the map's own one, each spawned once
			Check(g_childSpawns == 2, "every child spawned once per reload: " + std::to_string(g_childSpawns));
		}
		Entity_GameUnloading();
	}

	void TestFgdDefaults()
	{
		FgdDatabase db;
		std::vector<std::string> errors;
		db.Parse(kFgdText, "test.fgd", {}, &errors);
		Entity_SetFgd(&db);
		BeginMap();
		Entity* thing = Spawn({ { "classname", "monster_thing" }, { "origin", "0 0 0" }, { "renderamt", "10" } });
		if (thing)
		{
			Check(thing->model == "models/thing.mdl" && thing->modelKind == EntityModelKind::Studio, "model from the FGD's studio()");
			Check(Near(thing->mins[0], -8) && Near(thing->maxs[2], 8), "size from the FGD");
			Check(Near(thing->renderamt, 10), "a key the map has wins over the default");
			Check(Near(thing->health, 50), "missing keys take the FGD defaults");
			Check(thing->spawnflags == 0 && Entity_FindKey(*thing, "spawnflags") == nullptr, "missing spawnflags stay 0, whatever the FGD's flags default");
			Check(Entity_FindKey(*thing, "empty") == nullptr, "a key without a default is not added");
			Check(thing->fgdDefaults > 0, "FGD defaults counted");
		}
		Entity* given = Spawn({ { "classname", "monster_thing" }, { "model", "models/other.mdl" } });
		Check(given && given->model == "models/other.mdl", "the map's model wins over the FGD's");
		Entity* sprite = Spawn({ { "classname", "env_thing" } });
		Check(sprite && sprite->model == "sprites/glow.spr" && sprite->modelKind == EntityModelKind::Sprite, "sprite() model from the key default");
		Entity* brush = Spawn({ { "classname", "func_thing" }, { "model", "*1" } });
		Check(brush && brush->brushModel == 1, "solid class keeps its brush model");
		Entity_SetFgd(nullptr);
	}

	// ---------------------------------------------------------------------------------------
	// Class defaults: monsters, items and weapons without a model key
	// ---------------------------------------------------------------------------------------

	EntitySequenceInfo Sequence(const char* name, int activity, int weight, int frames, float fps, bool looping)
	{
		EntitySequenceInfo info;
		info.name = name;
		info.activity = activity;
		info.activityWeight = weight;
		info.frameCount = frames;
		info.fps = fps;
		info.looping = looping;
		return info;
	}

	// The sequences of the models the tests ask for, as a model file would list them
	bool StudioSequences(const char* path, std::vector<EntitySequenceInfo>& out)
	{
		out.clear();
		const std::string model = path ? path : "";
		if (model == "models/scientist.mdl" || model == "models/fgd_scientist.mdl")
		{
			// Two idles: a looping one (weight 1) and a one-second one that ends (weight 3)
			out = { Sequence("walk", 3, 1, 16, 30, true), Sequence("idle1", ACT_IDLE, 1, 13, 6, true),
				Sequence("idle2", ACT_IDLE, 3, 11, 10, false), Sequence("wave", 0, 0, 13, 12, false),
				Sequence("dead_sitting", 0, 0, 1, 10, false) };
			return true;
		}
		if (model == "models/sitter.mdl")
		{
			// Five sit poses after each other, and one more that is not one of them
			out = { Sequence("idle1", ACT_IDLE, 1, 13, 6, true), Sequence("sitlookleft", 0, 0, 10, 10, true),
				Sequence("sitlookright", 0, 0, 10, 10, true), Sequence("sitscared", 0, 0, 10, 10, true),
				Sequence("sitting2", 0, 0, 10, 10, true), Sequence("sitting3", 0, 0, 10, 10, true),
				Sequence("standup", 0, 0, 10, 10, false) };
			return true;
		}
		if (model == "models/fidget.mdl")
		{
			// A subtle idle that loops (weight 3) and a fidget that does not (weight 1)
			out = { Sequence("idle", ACT_IDLE, 3, 11, 10, true), Sequence("fidget", ACT_IDLE, 1, 11, 10, false) };
			return true;
		}
		if (model == "models/one_idle.mdl")
		{
			out = { Sequence("look", ACT_IDLE, 1, 11, 10, false) };
			return true;
		}
		if (model == "models/named_idle.mdl")
		{
			out = { Sequence("run", 4, 1, 10, 10, true), Sequence("Stand_Idle", 0, 0, 10, 10, true) };
			return true;
		}
		return false; // anything else is a missing model
	}

	// Brushes as boxes: the world's floor (a slab under z 0) and brush model 1, the 96-unit wall
	// at x 100..164. A box moving straight down stops on the highest top under its footprint.
	void TraceDown(const float start[3], const float end[3], const float mins[3], const float maxs[3], EntityTrace& out)
	{
		static const float kSolids[2][6] = {
			{ -512, -256, -16, 512, 256, 0 },
			{ 100, -32, 0, 164, 32, 96 },
		};
		out = EntityTrace();
		std::memcpy(out.endPos, end, sizeof(out.endPos));
		const float bottom = start[2] + mins[2];
		const float distance = start[2] - end[2];
		float floor = bottom - distance;
		bool hit = false;
		for (const auto& solid : kSolids)
		{
			const bool over = start[0] + maxs[0] > solid[0] && start[0] + mins[0] < solid[3] &&
				start[1] + maxs[1] > solid[1] && start[1] + mins[1] < solid[4];
			if (!over)
				continue;
			if (bottom < solid[5] && start[2] + maxs[2] > solid[2])
			{
				out.allSolid = out.startSolid = true;
				out.fraction = 0.0f;
				std::memcpy(out.endPos, start, sizeof(out.endPos));
				return;
			}
			if (solid[5] <= bottom && solid[5] >= floor)
			{
				floor = solid[5];
				hit = true;
			}
		}
		if (hit)
		{
			out.fraction = (bottom - floor) / distance;
			out.endPos[2] = floor - mins[2];
		}
	}

	void TestClassDefaults()
	{
		BeginMap();
		Entity* scientist = Spawn({ { "classname", "monster_scientist" }, { "origin", "0 0 0" } });
		if (scientist)
		{
			Check(scientist->model == "models/scientist.mdl" && scientist->modelKind == EntityModelKind::Studio,
				"monster_scientist without a model key gets the built-in model");
			Check(Near(scientist->mins[0], -16) && Near(scientist->mins[2], 0) && Near(scientist->maxs[2], 72), "and the human hull");
			Check(scientist->classDefaults == 3, "model, mins and maxs counted as class defaults");
			Check((scientist->flags & FL_MONSTER) && scientist->solid == SOLID_SLIDEBOX, "a monster");
		}
		Check(Entity_HasClass("monster_scientist") && Entity_HasClass("WEAPON_9mmAR"), "classes with defaults count as classes");
		Entity* own = Spawn({ { "classname", "monster_scientist" }, { "model", "models/own.mdl" } });
		Check(own && own->model == "models/own.mdl" && own->classDefaults == 2, "the map's model key wins");
		Entity* sized = Spawn({ { "classname", "monster_scientist" }, { "maxs", "8 8 8" } });
		Check(sized && Near(sized->maxs[2], 8) && Near(sized->mins[0], 0), "the map's box wins");

		Entity* crowbar = Spawn({ { "classname", "weapon_crowbar" } });
		Check(crowbar && crowbar->model == "models/w_crowbar.mdl" && crowbar->solid == SOLID_TRIGGER && !(crowbar->flags & FL_MONSTER),
			"weapon_crowbar gets its world model and is an item");
		Check(crowbar && Near(crowbar->maxs[0], 0) && crowbar->classDefaults == 1, "weapons have no box");
		Check(crowbar && crowbar->framerate == 0.0f, "weapons are not animated");
		Check(scientist && scientist->framerate == 1.0f, "monsters are");
		Entity* battery = Spawn({ { "classname", "item_battery" } });
		Check(battery && battery->model == "models/w_battery.mdl" && Near(battery->maxs[2], 16), "item_battery and the item box");
		Check(battery && battery->framerate == 0.0f, "items are not animated");
		Entity* corpse = Spawn({ { "classname", "monster_barney_dead" }, { "framerate", "2" } });
		Check(corpse && corpse->framerate == 0.0f && (corpse->flags & FL_MONSTER), "a corpse holds its pose, whatever the map's framerate");
		Entity* airtank = Spawn({ { "classname", "item_airtank" }, { "origin", "0 0 100" } });
		Check(airtank && airtank->movetype == MOVETYPE_NONE && Near(airtank->maxs[2], 36), "item_airtank stays where it is put, with its own box");
		Entity* suit = Spawn({ { "classname", "monster_hevsuit_dead" }, { "body", "0" } });
		Check(suit && suit->body == 1, "the HEV corpse wears body 1");
		Entity* tripmine = Spawn({ { "classname", "weapon_tripmine" } });
		Check(tripmine && tripmine->body == 3 && tripmine->sequence == 8, "the tripmine's body and sequence");
		Entity* wallMine = Spawn({ { "classname", "monster_tripmine" }, { "origin", "0 0 50" } });
		Check(wallMine && wallMine->model == "models/v_tripmine.mdl" && wallMine->body == 3 && wallMine->sequence == 7 &&
			wallMine->framerate == 0.0f && wallMine->movetype == MOVETYPE_NONE, "a tripmine on a wall: body 3, TRIPMINE_WORLD, held where it is");
		Entity* egonAmmo = Spawn({ { "classname", "ammo_egonclip" } });
		Check(egonAmmo && egonAmmo->model == "models/w_chainammo.mdl", "ammo_egonclip");
		Entity* hair = Spawn({ { "classname", "xen_hair" } });
		Check(hair && hair->model == "models/hair.mdl" && hair->framerate == 1.0f && hair->movetype == MOVETYPE_NONE, "Xen's plants animate in place");
		Entity* generic = Spawn({ { "classname", "monster_generic" }, { "model", "models/one_idle.mdl" } });
		Check(generic && generic->model == "models/one_idle.mdl" && (generic->flags & FL_MONSTER), "monster_generic uses its model key");
		Check(generic && Near(generic->mins[2], -36) && Near(generic->maxs[2], 36), "and VEC_HULL around its origin");
		Entity* player = Spawn({ { "classname", "monster_generic" }, { "model", "models/Player.mdl" } });
		Check(player && Near(player->mins[2], 0) && Near(player->maxs[2], 72), "but the human hull with the player model");
		Entity* unknown = Spawn({ { "classname", "monster_made_up" } });
		Check(unknown && unknown->model.empty() && unknown->classDefaults == 0 && !Entity_HasClass("monster_made_up"),
			"an unknown classname stays as it is");

		// FGD over the game's entry over the built-in table
		FgdDatabase db;
		std::vector<std::string> errors;
		db.Parse("@PointClass studio(\"models/fgd_scientist.mdl\") = monster_scientist []\n", "defaults.fgd", {}, &errors);
		EntityClassDefaults game = {};
		std::snprintf(game.model, sizeof(game.model), "%s", "models/game_scientist.mdl");
		game.flags = ENTITY_DEFAULTS_MONSTER;
		game.body = -1;
		game.sequence = -1;
		Check(EntityDefaults_SetGame("monster_scientist", &game), "game.dll sets its own entry");
		Entity* fromGame = Spawn({ { "classname", "monster_scientist" } });
		Check(fromGame && fromGame->model == "models/game_scientist.mdl" && Near(fromGame->maxs[2], 0),
			"the game's entry replaces the built-in one, box and all");
		Entity_SetFgd(&db);
		Entity* fromFgd = Spawn({ { "classname", "monster_scientist" } });
		Check(fromFgd && fromFgd->model == "models/fgd_scientist.mdl" && fromFgd->fgdDefaults == 1, "the FGD's studio() wins over the game's entry");
		Entity* fromMap = Spawn({ { "classname", "monster_scientist" }, { "model", "models/own.mdl" } });
		Check(fromMap && fromMap->model == "models/own.mdl", "the map's key wins over the FGD");
		Entity_SetFgd(nullptr);
		Check(EntityDefaults_SetGame("monster_custom", &game) && Entity_HasClass("monster_custom"), "game.dll adds a class");
		Entity* custom = Spawn({ { "classname", "monster_custom" } });
		Check(custom && custom->model == "models/game_scientist.mdl" && (custom->flags & FL_MONSTER), "the added class spawns with its entry");
		Entity_GameUnloading();
		Entity* again = Spawn({ { "classname", "monster_scientist" } });
		Check(again && again->model == "models/scientist.mdl" && !Entity_HasClass("monster_custom"),
			"the game's entries go with game.dll");

		// A reloaded game.dll's entries apply to the entities already on the map
		BeginMap();
		EntityClassDefaults first = game;
		std::snprintf(first.model, sizeof(first.model), "%s", "models/a.mdl");
		first.flags = ENTITY_DEFAULTS_MONSTER | ENTITY_DEFAULTS_SIZE;
		first.mins = { -8, -8, 0 };
		first.maxs = { 8, 8, 16 };
		EntityDefaults_SetGame("monster_foo", &first);
		Entity* foo = Spawn({ { "classname", "monster_foo" }, { "origin", "0 0 0" } });
		Entity* builtIn = Spawn({ { "classname", "monster_scientist" }, { "origin", "50 0 0" } });
		Check(foo && foo->model == "models/a.mdl" && Near(foo->maxs[2], 16), "the first game's entry");
		const EntityHandle fooHandle = foo ? foo->Handle() : INVALID_HANDLE;
		const EntityHandle builtInHandle = builtIn ? builtIn->Handle() : INVALID_HANDLE;
		Entity_GameUnloading();
		EntityClassDefaults second = first;
		std::snprintf(second.model, sizeof(second.model), "%s", "models/b.mdl");
		second.maxs = { 8, 8, 40 };
		second.flags |= ENTITY_DEFAULTS_FROZEN;
		EntityDefaults_SetGame("monster_foo", &second);
		EntityDefaults_SetGame("monster_scientist", &second);
		Entity_GameLoaded();
		foo = Entity_FromHandle(fooHandle);
		builtIn = Entity_FromHandle(builtInHandle);
		Check(foo && foo->model == "models/b.mdl" && Near(foo->maxs[2], 40) && foo->framerate == 0.0f && foo->classDefaults == 3,
			"after a reload the entity has the new game's model, box and animation");
		Check(builtIn && builtIn->model == "models/b.mdl", "and the new game's entry replaces the built-in one on the map");
		Entity_GameUnloading();
		Entity_GameLoaded();
		foo = Entity_FromHandle(fooHandle);
		builtIn = Entity_FromHandle(builtInHandle);
		Check(foo && foo->model.empty() && foo->classDefaults == 0, "a class the new game does not give defaults loses them");
		Check(builtIn && builtIn->model == "models/scientist.mdl" && Near(builtIn->maxs[2], 72), "and a built-in class gets the built-in entry back");
	}

	void TestIdleChoice()
	{
		std::vector<EntitySequenceInfo> sequences;
		StudioSequences("models/scientist.mdl", sequences);
		int counts[5] = {};
		for (u32 seed = 1; seed <= 4000; ++seed)
		{
			u32 state = seed;
			const int pick = Entity_LookupActivity(sequences, ACT_IDLE, state);
			if (pick >= 0 && pick < 5)
				++counts[pick];
		}
		Check(counts[0] == 0 && counts[3] == 0 && counts[4] == 0, "only ACT_IDLE sequences are picked");
		Check(counts[2] > 2800 && counts[2] < 3200, "the idle weighted 3 of 4 is picked about 3 times in 4: " + std::to_string(counts[2]));
		u32 a = 1234, b = 1234;
		Check(Entity_LookupActivity(sequences, ACT_IDLE, a) == Entity_LookupActivity(sequences, ACT_IDLE, b) && a == b,
			"the same seed picks the same idle");
		u32 state = 1;
		Check(Entity_LookupActivity(sequences, 99, state) == -1, "no sequence with the activity: -1");
		std::vector<EntitySequenceInfo> named;
		StudioSequences("models/named_idle.mdl", named);
		Check(Entity_ChooseIdle(named, state) == 1, "without ACT_IDLE, a sequence named like idle");
		named[1].name = "stand";
		Check(Entity_ChooseIdle(named, state) == 0 && Entity_ChooseIdle({}, state) == 0, "else sequence 0");
		Check(Near(static_cast<float>(Entity_SequenceDuration(sequences[2], 1.0f)), 1.0f) &&
			Near(static_cast<float>(Entity_SequenceDuration(sequences[2], 2.0f)), 0.5f) &&
			Entity_SequenceDuration(sequences[2], 0.0f) == 0.0, "a sequence lasts its frames over fps times framerate");

		EntityHost host = Entity_GetHost();
		host.studioSequences = StudioSequences;
		Entity_SetHost(host);
		// The same slot picks the same idle and head on every load of the map
		int firstPick = -1;
		int firstBody = -1;
		for (int load = 0; load < 2; ++load)
		{
			BeginMap();
			Entity* scientist = Spawn({ { "classname", "monster_scientist" }, { "body", "-1" } });
			if (!scientist)
				return;
			Check(scientist->sequence == 1 || scientist->sequence == 2, "a scientist plays one of its idles");
			Check(scientist->body >= 0 && scientist->body < 4, "body -1 picks one of the four heads");
			Check(load == 0 || (scientist->sequence == firstPick && scientist->body == firstBody), "the same idle and head on the next load");
			firstPick = scientist->sequence;
			firstBody = scientist->body;
		}
		std::set<int> heads;
		std::set<int> idles;
		for (int i = 0; i < 40; ++i)
		{
			Entity* scientist = Spawn({ { "classname", "monster_scientist" }, { "body", "-1" } });
			if (scientist)
			{
				heads.insert(scientist->body);
				idles.insert(scientist->sequence);
			}
		}
		Check(heads.size() > 1 && idles.size() == 2, "different entities get different heads and idles");
		Entity* barney = Spawn({ { "classname", "monster_scientist" }, { "body", "2" } });
		Check(barney && barney->body == 2, "a body the map gave stays");
		Check(barney && barney->skin == 1, "Luther's head (body 2) wears skin 1");
		Entity* einstein = Spawn({ { "classname", "monster_scientist_dead" }, { "body", "1" }, { "skin", "1" } });
		Check(einstein && einstein->skin == 0, "every other head wears skin 0, whatever the map's skin");
		for (int i = 0; i < 40; ++i)
		{
			Entity* random = Spawn({ { "classname", "monster_sitting_scientist" }, { "body", "-1" } });
			Check(random && random->skin == (random->body == 2 ? 1 : 0), "a random head gets the skin that goes with it");
		}

		// A non-looping idle ends after its second and a new one starts from the first frame
		Entity* looker = Spawn({ { "classname", "monster_generic" }, { "model", "models/one_idle.mdl" } });
		if (looker)
		{
			Check(looker->sequence == 0 && looker->sequenceStarts == 1, "the only idle starts");
			RunFor(0.5f);
			Check(looker->sequenceStarts == 1, "still playing after half a second");
			RunFor(0.6f);
			Check(looker->sequence == 0 && looker->sequenceStarts == 2, "picked again when it ended");
			RunFor(1.0f);
			Check(looker->sequenceStarts == 3, "and again a second later");
		}
		// Each pass of the looping idle may start the fidget; the fidget always goes back to the
		// heaviest idle; a loop picked again goes on without restarting
		Check(Entity_LookupActivityHeaviest(sequences, ACT_IDLE) == 2 && Entity_LookupActivityHeaviest(sequences, 99) == -1,
			"the heaviest idle");
		int fidgets = 0;
		int loopsKept = 0;
		bool fidgetThenIdle = true;
		for (int i = 0; i < 20; ++i)
		{
			Entity* fidgeter = Spawn({ { "classname", "monster_generic" }, { "model", "models/fidget.mdl" } });
			if (!fidgeter)
				break;
			int previous = fidgeter->sequence;
			u32 starts = fidgeter->sequenceStarts;
			for (int pass = 0; pass < 12; ++pass)
			{
				RunFor(1.0f);
				const bool restarted = fidgeter->sequenceStarts != starts;
				if (previous == 1)
					fidgetThenIdle = fidgetThenIdle && restarted && fidgeter->sequence == 0;
				else if (fidgeter->sequence == 1)
					++fidgets;
				else if (!restarted)
					++loopsKept;
				previous = fidgeter->sequence;
				starts = fidgeter->sequenceStarts;
			}
		}
		Check(fidgets > 20 && loopsKept > 60, "a looping idle may fidget at the end of a pass: " + std::to_string(fidgets) +
			" fidgets, " + std::to_string(loopsKept) + " loops kept");
		Check(fidgetThenIdle, "a fidget is always followed by the heaviest idle");
		Entity* corpse = Spawn({ { "classname", "monster_scientist_dead" }, { "pose", "2" } });
		Check(corpse && corpse->sequence == 4, "a corpse's pose picks its sequence by name");
		std::set<int> sitPoses;
		for (int i = 0; i < 40; ++i)
		{
			Entity* sitter = Spawn({ { "classname", "monster_sitting_scientist" }, { "model", "models/sitter.mdl" } });
			if (sitter)
				sitPoses.insert(sitter->sequence);
		}
		Check(sitPoses.size() > 1 && *sitPoses.begin() >= 1 && *sitPoses.rbegin() <= 5,
			"sitting scientists take one of the five sit poses from sitlookleft on: " + std::to_string(sitPoses.size()));
		Entity* missing = Spawn({ { "classname", "monster_zombie" } });
		Check(missing && !missing->IsRemoved() && missing->sequence == 0 && missing->model == "models/zombie.mdl",
			"a model that does not load keeps the entity");
		host.studioSequences = nullptr;
		Entity_SetHost(host);
	}

	void TestDropToFloor()
	{
		EntityHost host = Entity_GetHost();
		host.traceBox = TraceDown;
		Entity_SetHost(host);
		BeginMap();
		Entity* onBrush = Spawn({ { "classname", "monster_scientist" }, { "origin", "132 0 150" } });
		Entity* inRoom = Spawn({ { "classname", "monster_scientist" }, { "origin", "-200 0 40" } });
		Entity* swimmer = Spawn({ { "classname", "monster_ichthyosaur" }, { "origin", "-200 100 100" } });
		Entity* crowbar = Spawn({ { "classname", "weapon_crowbar" }, { "origin", "120 10 130" } });
		Entity* high = Spawn({ { "classname", "item_battery" }, { "origin", "0 100 300" } });
		Entity* stuck = Spawn({ { "classname", "monster_scientist" }, { "origin", "132 0 50" } });
		Entity* sunk = Spawn({ { "classname", "monster_scientist" }, { "origin", "-200 -100 -0.5" } });
		Entity* sunkItem = Spawn({ { "classname", "item_battery" }, { "origin", "-200 -150 -0.5" } });
		Check(onBrush && Near(onBrush->origin[2], 150), "nothing drops before the first tick");
		RunFor(kTick);
		Check(onBrush && Near(onBrush->origin[2], 96), "a monster drops onto the brush below it");
		Check(onBrush && Near(onBrush->absmin[2], 95), "and its bounds follow (one unit bigger, as always)");
		Check(inRoom && Near(inRoom->origin[2], 0), "a monster drops onto the floor");
		Check(swimmer && Near(swimmer->origin[2], 100), "a swimming monster stays where it was put");
		Check(crowbar && Near(crowbar->origin[2], 96), "a weapon falls as a point");
		Check(high && Near(high->origin[2], 300) && !high->IsRemoved(), "nothing within 256 units: it stays");
		Check(stuck && Near(stuck->origin[2], 50) && !stuck->IsRemoved(), "inside a brush: it stays");
		Check(sunk && Near(sunk->origin[2], 0), "a monster half a unit into the floor is lifted one unit and lands on it");
		Check(sunkItem && Near(sunkItem->origin[2], -0.5f), "an item is not lifted");
		RunFor(0.5f);
		Check(inRoom && Near(inRoom->origin[2], 0), "dropped once");
		host.traceBox = nullptr;
		Entity_SetHost(host);
	}

	void TestScriptedSequence()
	{
		EntityHost host = Entity_GetHost();
		host.studioSequences = StudioSequences;
		Entity_SetHost(host);
		BeginMap();
		Entity* scientist = Spawn({ { "classname", "monster_scientist" }, { "targetname", "sci" }, { "origin", "0 0 0" } });
		Entity* script = Spawn({ { "classname", "scripted_sequence" }, { "targetname", "script" }, { "m_iszEntity", "sci" },
			{ "m_iszPlay", "WAVE" }, { "target", "after" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "after" } });
		if (!scientist || !script)
			return;
		RunFor(1.5f);
		Check(scientist->sequence == 1 || scientist->sequence == 2, "idling until the script is used");
		Entity_FireTargets("script", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(scientist->sequence == 3, "a use plays m_iszPlay, found by name in any case");
		const u32 starts = scientist->sequenceStarts;
		RunFor(0.9f);
		Check(scientist->sequence == 3 && scientist->sequenceStarts == starts && g_used.empty(), "the action plays its second");
		RunFor(0.2f);
		Check(scientist->sequence == 1 || scientist->sequence == 2, "then the monster goes back to its idles");
		Check(UsedList() == "after", "the script fires its target when the action ends: " + UsedList());
		Check(script->IsRemoved() || !script->used, "and goes, not being repeatable");

		// Repeatable, by classname within the radius, holding the monster in an idle until used
		g_used.clear();
		Entity* nearby = Spawn({ { "classname", "monster_scientist" }, { "origin", "600 0 0" } });
		Entity* far = Spawn({ { "classname", "monster_scientist" }, { "origin", "2000 0 0" } });
		Entity* repeat = Spawn({ { "classname", "aiscripted_sequence" }, { "targetname", "again" }, { "origin", "700 0 0" },
			{ "m_iszEntity", "monster_scientist" }, { "m_iszIdle", "walk" }, { "m_iszPlay", "wave" }, { "spawnflags", "4" },
			{ "target", "after" } });
		if (!nearby || !far || !repeat)
			return;
		RunFor(1.1f);
		Check(nearby->sequence == 0 && far->sequence != 0, "m_iszIdle holds the nearest monster of the class in the radius");
		for (int round = 0; round < 2; ++round)
		{
			Entity_FireTargets("again", nullptr, nullptr, USE_TOGGLE, 0.0f);
			Check(nearby->sequence == 3, "a repeatable script plays each time it is used");
			RunFor(1.1f);
			Check(nearby->sequence == 1 || nearby->sequence == 2, "and gives the monster back");
		}
		Check(UsedList() == "after,after" && !repeat->IsRemoved(), "a repeatable script stays: " + UsedList());

		// An action the model does not have ends at once
		g_used.clear();
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "bad" }, { "m_iszEntity", "sci" }, { "m_iszPlay", "dance" },
			{ "target", "after" } });
		Entity_FireTargets("bad", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(kTick);
		Check(UsedList() == "after" && (scientist->sequence == 1 || scientist->sequence == 2), "a missing action ends at once");

		// A script whose monster is not there yet looks again every second until it is
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "later" }, { "m_iszEntity", "latecomer" }, { "m_iszIdle", "walk" } });
		RunFor(2.5f);
		Entity* latecomer = Spawn({ { "classname", "monster_scientist" }, { "targetname", "latecomer" }, { "origin", "-300 0 0" } });
		RunFor(1.1f);
		Check(latecomer && latecomer->sequence == 0, "m_iszIdle holds a monster that spawned after the script");

		// A repeatable script whose monster was removed in the middle of the action plays again
		g_used.clear();
		Entity* first = Spawn({ { "classname", "monster_scientist" }, { "targetname", "actor" }, { "origin", "-600 0 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "replay" }, { "m_iszEntity", "actor" }, { "m_iszPlay", "wave" },
			{ "spawnflags", "4" } });
		Entity_FireTargets("replay", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(first && first->sequence == 3, "the first actor plays the action");
		if (first)
			Entity_Remove(*first);
		RunFor(0.2f);
		Entity* second = Spawn({ { "classname", "monster_scientist" }, { "targetname", "actor" }, { "origin", "-600 0 0" } });
		Entity_FireTargets("replay", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(second && second->sequence == 3, "a script whose monster went mid-action plays again on the next use");
		host.studioSequences = nullptr;
		Entity_SetHost(host);
	}

	// ---------------------------------------------------------------------------------------
	// The script state machine, on an actor that is only a list of what was asked of it
	// ---------------------------------------------------------------------------------------

	struct FakePort : ScriptActorPort
	{
		bool available = true;      // Acquire finds an actor
		bool present = true;
		bool alive = true;
		bool hurt = false;
		bool seen = true;
		bool moveAccepted = true;
		ScriptMoveResult moveResult = ScriptMoveResult::Busy;
		int turnsNeeded = 0;        // TurnToMark answers false this many times
		double idleLength = 0.0;
		double actionLength = 1.0;  // negative: the actor has no such clip
		std::vector<std::string> log;
		int acquired = 0;
		int actionStarts = 0;
		bool lastRun = false;
		bool lastCorpse = false;
		std::function<void(ScriptEvent)> onFire;

		bool Acquire(bool) override
		{
			if (available)
				++acquired;
			return available;
		}
		bool Present() override { return present; }
		bool Alive() override { return alive; }
		bool TakeHurt() override
		{
			const bool was = hurt;
			hurt = false;
			return was;
		}
		bool SeenByPlayer() override { return seen; }
		void Release(bool leaveCorpse) override
		{
			lastCorpse = leaveCorpse;
			log.push_back(leaveCorpse ? "release-corpse" : "release");
		}
		bool BeginMove(bool run) override
		{
			lastRun = run;
			log.push_back(run ? "run" : "walk");
			return moveAccepted;
		}
		ScriptMoveResult PollMove(double) override { return moveResult; }
		void PlaceOnMark() override { log.push_back("place"); }
		bool TurnToMark(double) override
		{
			if (turnsNeeded > 0)
			{
				--turnsNeeded;
				return false;
			}
			log.push_back("turned");
			return true;
		}
		double Play(ScriptClip clip) override
		{
			if (clip == ScriptClip::Idle)
			{
				log.push_back("idle");
				return idleLength;
			}
			++actionStarts;
			log.push_back("action");
			return actionLength;
		}
		void Fire(ScriptEvent event) override
		{
			log.push_back(event == ScriptEvent::Begin ? "begin" : event == ScriptEvent::End ? "end" : "cancel");
			if (onFire)
				onFire(event);
		}
		std::string Log() const
		{
			std::string text;
			for (const std::string& entry : log)
				text += (text.empty() ? "" : ",") + entry;
			return text;
		}
	};

	// Runs the machine at the entity tick for seconds from time start; returns the time reached
	double RunMachine(ScriptMachine& machine, FakePort& port, double start, double seconds)
	{
		double now = start;
		const double end = start + seconds;
		while (now < end)
		{
			now += kTick;
			machine.Update(now, port);
		}
		return now;
	}

	ScriptSettings Settings(int flags, ScriptMove move, int repeat = 1)
	{
		ScriptSettings settings;
		settings.flags = flags;
		settings.move = move;
		settings.repeat = repeat;
		return settings;
	}

	void TestScriptMachine()
	{
		// Walk to the mark, arrive, play once, end
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::Walk));
			machine.Arm(1.0, false);
			Check(machine.State() == ScriptState::Dormant && machine.NextThink(0.0) == 0.0, "a script with no idle waits for a use and does not think");
			machine.Use(10.0, port);
			Check(machine.State() == ScriptState::Moving && port.Log() == "begin,walk", "a use begins and starts the walk: " + port.Log());
			double now = RunMachine(machine, port, 10.0, 2.0);
			Check(machine.State() == ScriptState::Moving && port.actionStarts == 0, "still walking while the mark is far");
			port.moveResult = ScriptMoveResult::Arrived;
			now += kTick;
			machine.Update(now, port);
			Check(machine.State() == ScriptState::Playing && port.Log() == "begin,walk,place,action", "arriving puts it on the mark and plays: " + port.Log());
			now = RunMachine(machine, port, now, 0.9);
			Check(machine.State() == ScriptState::Playing, "the action takes its second");
			now = RunMachine(machine, port, now, 0.2);
			Check(machine.Finished() && port.Log() == "begin,walk,place,action,release,end", "then the actor is released and the end fires: " + port.Log());
			Check(!port.lastRun, "a walk does not run");
		}
		// Run, instant, in place and turn
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::Run));
			machine.Use(0.0, port);
			Check(port.lastRun && machine.State() == ScriptState::Moving, "m_fMoveTo 2 runs");
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::Instant));
			machine.Use(0.0, port);
			Check(machine.State() == ScriptState::Playing && port.Log() == "begin,place,action", "instant puts it on the mark at once: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::InPlace));
			machine.Use(0.0, port);
			Check(machine.State() == ScriptState::Playing && port.Log() == "begin,action", "in place neither walks nor places: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			port.turnsNeeded = 5;
			machine.Configure(Settings(0, ScriptMove::Turn));
			machine.Use(0.0, port);
			Check(machine.State() == ScriptState::Turning, "turn starts turning");
			RunMachine(machine, port, 0.0, 4 * kTick);
			Check(machine.State() == ScriptState::Turning, "it keeps turning until it faces the mark");
			RunMachine(machine, port, 0.1, 0.2);
			Check(machine.State() == ScriptState::Playing && port.Log() == "begin,turned,action", "then plays: " + port.Log());
		}
		{
			// The no script movement flag wins over any move mode
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(SCRIPT_NO_MOVEMENT, ScriptMove::Walk));
			machine.Use(0.0, port);
			Check(port.Log() == "begin,action", "no script movement plays where it stands: " + port.Log());
		}
		// A walk that cannot start, fails or takes too long is cancelled
		{
			ScriptMachine machine;
			FakePort port;
			port.moveAccepted = false;
			machine.Configure(Settings(0, ScriptMove::Walk));
			machine.Use(0.0, port);
			Check(machine.Finished() && port.Log() == "begin,walk,release,cancel", "no way to the mark cancels: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(SCRIPT_REPEATABLE, ScriptMove::Walk));
			machine.Use(0.0, port);
			port.moveResult = ScriptMoveResult::Failed;
			machine.Update(0.1, port);
			Check(machine.State() == ScriptState::Dormant && port.Log() == "begin,walk,release,cancel",
				"a failed walk cancels and a repeatable script waits for the next use: " + port.Log());
			port.log.clear();
			port.moveResult = ScriptMoveResult::Busy;
			machine.Use(5.0, port);
			Check(port.Log() == "begin,walk", "and it can be used again");
			RunMachine(machine, port, 5.0, 31.0);
			Check(machine.State() == ScriptState::Dormant && port.Log() == "begin,walk,release,cancel",
				"a walk that never arrives is given up after the timeout: " + port.Log());
		}
		// Several passes, and a loop that lasts until the script is used again
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::InPlace, 3));
			machine.Use(0.0, port);
			const double now = RunMachine(machine, port, 0.0, 2.9);
			Check(machine.State() == ScriptState::Playing && port.actionStarts == 3, "three passes start one after the other");
			RunMachine(machine, port, now, 0.2);
			Check(machine.Finished() && port.actionStarts == 3 && port.Log().find("end") != std::string::npos, "the end fires after the third");
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(SCRIPT_REPEATABLE, ScriptMove::InPlace, 0));
			machine.Use(0.0, port);
			const double now = RunMachine(machine, port, 0.0, 10.5);
			Check(machine.State() == ScriptState::Playing && port.actionStarts >= 10 && port.Log().find("end") == std::string::npos,
				"repeat 0 loops without end: " + std::to_string(port.actionStarts));
			machine.Use(now, port);
			Check(machine.State() == ScriptState::Dormant && port.Log().find("end") != std::string::npos, "a use ends the loop");
		}
		// Interruption
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::InPlace));
			machine.Use(0.0, port);
			port.hurt = true;
			machine.Update(0.1, port);
			Check(machine.Finished() && port.Log() == "begin,action,release,cancel", "damage cancels: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(SCRIPT_NO_INTERRUPTION, ScriptMove::InPlace));
			machine.Use(0.0, port);
			port.hurt = true;
			RunMachine(machine, port, 0.0, 1.2);
			Check(machine.Finished() && port.Log() == "begin,action,release,end", "no interruptions: the script plays on and ends: " + port.Log());
		}
		// Losing the actor
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::InPlace));
			machine.Use(0.0, port);
			port.present = false;
			machine.Update(0.1, port);
			Check(machine.Finished() && port.Log() == "begin,action,cancel", "an actor that vanished is not released, the script is cancelled: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::InPlace));
			machine.Use(0.0, port);
			port.alive = false;
			machine.Update(0.1, port);
			Check(machine.Finished() && port.Log() == "begin,action,release,cancel", "an actor that died cancels: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(SCRIPT_CONTINUE_ON_DEATH, ScriptMove::InPlace));
			machine.Use(0.0, port);
			port.alive = false;
			machine.Update(0.1, port);
			Check(machine.Finished() && port.Log() == "begin,action,release-corpse,end", "continue on death: it counts as finished and the body stays: " + port.Log());
		}
		// Leave corpse
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(SCRIPT_LEAVE_CORPSE, ScriptMove::InPlace));
			machine.Use(0.0, port);
			RunMachine(machine, port, 0.0, 1.2);
			Check(port.lastCorpse, "leave corpse releases the actor as a corpse");
		}
		// Waiting for an actor, and for the player to look
		{
			ScriptMachine machine;
			FakePort port;
			port.available = false;
			machine.Configure(Settings(0, ScriptMove::InPlace));
			machine.Use(0.0, port);
			Check(machine.State() == ScriptState::Pending && port.log.empty(), "no actor: pending, nothing begins");
			RunMachine(machine, port, 0.0, 2.5);
			Check(machine.State() == ScriptState::Pending && port.log.empty(), "and it keeps looking");
			port.available = true;
			RunMachine(machine, port, 2.5, 1.2);
			Check(port.Log().find("begin") != std::string::npos, "an actor that turned up starts it: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			port.seen = false;
			machine.Configure(Settings(SCRIPT_WAIT_SEEN, ScriptMove::InPlace));
			machine.Use(0.0, port);
			Check(machine.State() == ScriptState::WaitSeen && port.log.empty(), "wait till seen holds the start");
			RunMachine(machine, port, 0.0, 1.0);
			Check(port.log.empty(), "while the player does not see the actor");
			port.seen = true;
			RunMachine(machine, port, 1.0, 0.2);
			Check(port.Log() == "begin,action", "and begins once the player does: " + port.Log());
		}
		// An idle holds the actor until the first use; a start by itself needs no use
		{
			ScriptMachine machine;
			FakePort port;
			ScriptSettings settings = Settings(SCRIPT_REPEATABLE, ScriptMove::InPlace);
			settings.hasIdle = true;
			machine.Configure(settings);
			machine.Arm(1.0, false);
			RunMachine(machine, port, 0.0, 0.9);
			Check(port.log.empty(), "the idle starts a second after the map");
			RunMachine(machine, port, 0.9, 0.3);
			Check(machine.State() == ScriptState::Holding && port.Log() == "idle", "the actor holds in the idle: " + port.Log());
			machine.Use(5.0, port);
			Check(machine.State() == ScriptState::Playing && port.Log() == "idle,begin,action", "a use plays the action: " + port.Log());
		}
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(0, ScriptMove::InPlace));
			machine.Arm(1.0, true);
			RunMachine(machine, port, 0.0, 0.9);
			Check(port.log.empty(), "a script that starts by itself waits for the second");
			RunMachine(machine, port, 0.9, 0.3);
			Check(port.Log() == "begin,action", "and then begins: " + port.Log());
		}
		// A clip the actor does not have ends it at once
		{
			ScriptMachine machine;
			FakePort port;
			port.actionLength = -1.0;
			machine.Configure(Settings(0, ScriptMove::InPlace));
			machine.Use(0.0, port);
			Check(machine.Finished() && port.Log() == "begin,action,release,end", "a missing action ends at once: " + port.Log());
		}
		// A use from the begin target is ignored, and one while it plays too
		{
			ScriptMachine machine;
			FakePort port;
			machine.Configure(Settings(SCRIPT_REPEATABLE, ScriptMove::InPlace));
			port.onFire = [&](ScriptEvent event)
			{
				if (event == ScriptEvent::Begin)
					machine.Use(0.0, port);
			};
			machine.Use(0.0, port);
			Check(port.actionStarts == 1, "a use from its own begin target changes nothing");
			machine.Use(0.5, port);
			Check(port.actionStarts == 1, "a use while it plays changes nothing");
		}
	}

	// ---------------------------------------------------------------------------------------
	// Script entities on monsters the engine animates from class defaults
	// ---------------------------------------------------------------------------------------

	// A box world for walking: a floor under z 0 and a wall at x 300..320 spanning |y| < 100. A
	// box sweeps through a solid when it enters the solid grown by the box's size on every axis.
	void TraceWorld(const float start[3], const float end[3], const float mins[3], const float maxs[3], EntityTrace& out)
	{
		static const float kSolids[2][6] = {
			{ -2000, -2000, -64, 2000, 2000, 0 },
			{ 300, -100, 0, 320, 100, 96 },
		};
		out = EntityTrace();
		std::memcpy(out.endPos, end, sizeof(out.endPos));
		bool hit = false;
		float nearest = 1.0f;
		for (const auto& solid : kSolids)
		{
			float low = 0.0f, high = 1.0f;
			bool inside = true;
			bool misses = false;
			for (int axis = 0; axis < 3 && !misses; ++axis)
			{
				const float boxMin = solid[axis] - maxs[axis];
				const float boxMax = solid[axis + 3] - mins[axis];
				const float from = start[axis];
				const float move = end[axis] - from;
				if (from <= boxMin || from >= boxMax)
					inside = false;
				if (std::fabs(move) < 1e-6f)
				{
					if (from <= boxMin || from >= boxMax)
						misses = true;
					continue;
				}
				float t0 = (boxMin - from) / move;
				float t1 = (boxMax - from) / move;
				if (t0 > t1)
					std::swap(t0, t1);
				low = (std::max)(low, t0);
				high = (std::min)(high, t1);
				if (low >= high)
					misses = true;
			}
			if (inside)
			{
				out.allSolid = out.startSolid = true;
				out.fraction = 0.0f;
				std::memcpy(out.endPos, start, sizeof(out.endPos));
				return;
			}
			if (!misses && low >= 0.0f && low < nearest)
			{
				nearest = low;
				hit = true;
			}
		}
		if (hit)
		{
			out.fraction = nearest;
			for (int i = 0; i < 3; ++i)
				out.endPos[i] = start[i] + (end[i] - start[i]) * nearest;
		}
	}

	std::vector<std::string> g_sounds;
	std::vector<float> g_soundVolumes;

	void RecordSound(const char* sample, const float[3], float volume, float)
	{
		g_sounds.push_back(sample);
		g_soundVolumes.push_back(volume);
	}

	bool IsIdleSequence(int sequence)
	{
		return sequence == 1 || sequence == 2;
	}

	int CountNamed(const char* name)
	{
		int n = 0;
		for (Entity* e = Entity_FindByTargetname(nullptr, name); e; e = Entity_FindByTargetname(e, name))
			++n;
		return n;
	}

	void TestScriptEntities()
	{
		EntityHost host = Entity_GetHost();
		host.studioSequences = StudioSequences;
		host.traceBox = nullptr; // a straight walk through nothing
		host.playSound = RecordSound;
		Entity_SetHost(host);

		// Walking to a mark: begin target, the walk cycle, arrival on the mark's place and angle,
		// the action, the end target, then back to the idles
		BeginMap();
		Entity* guard = Spawn({ { "classname", "monster_scientist" }, { "targetname", "guard" }, { "origin", "0 0 0" }, { "angles", "0 0 0" } });
		Entity* script = Spawn({ { "classname", "scripted_sequence" }, { "targetname", "go" }, { "m_iszEntity", "guard" }, { "m_iszPlay", "wave" },
			{ "m_fMoveTo", "1" }, { "origin", "200 0 0" }, { "angles", "0 90 0" }, { "target", "ended" }, { "m_iszFireOnBegin", "began" },
			{ "m_iszFireOnCancel", "cancelled" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "began" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "ended" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "cancelled" } });
		if (!guard || !script)
			return;
		RunFor(1.5f);
		Entity_FireTargets("go", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(UsedList() == "began", "the begin target fires when the script starts: " + UsedList());
		Check(guard->sequence == 0, "it plays its walk cycle on the way");
		RunFor(1.0f);
		Check(guard->origin[0] > 40.0f && guard->origin[0] < 100.0f && Near(guard->origin[1], 0.0f),
			"it walks towards the mark at a steady pace: " + std::to_string(guard->origin[0]));
		Check(guard->sequence == 0 && g_used.size() == 1, "still walking, nothing ended");
		RunFor(2.2f);
		Check(Near(guard->origin[0], 200.0f, 0.5f) && Near(guard->origin[1], 0.0f, 0.5f), "it arrives on the mark");
		Check(Near(guard->angles[1], 90.0f, 0.5f), "and faces the mark's angle");
		Check(guard->sequence == 3, "and plays the action there");
		RunFor(0.5f);
		Check(guard->sequence == 3 && UsedList() == "began", "the action takes its second");
		RunFor(0.8f);
		Check(IsIdleSequence(guard->sequence) && UsedList() == "began,ended", "then the idles and the end target: " + UsedList());
		Check(script->IsRemoved() || !script->used, "a script that is not repeatable goes");
		Check(Near(guard->origin[0], 200.0f, 0.5f), "the monster stays where the script left it");

		// Running is faster than walking
		BeginMap();
		Entity* runner = Spawn({ { "classname", "monster_scientist" }, { "targetname", "runner" }, { "origin", "0 0 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "sprint" }, { "m_iszEntity", "runner" }, { "m_iszPlay", "wave" },
			{ "m_fMoveTo", "2" }, { "origin", "200 0 0" } });
		RunFor(1.1f);
		Entity_FireTargets("sprint", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(1.0f);
		Check(runner && runner->origin[0] > 100.0f && runner->origin[0] < 200.0f && runner->sequence == 0,
			"running covers more ground in a second: " + std::to_string(runner ? runner->origin[0] : 0.0f));
		RunFor(0.6f);
		Check(runner && runner->sequence == 3 && Near(runner->origin[0], 200.0f, 0.5f), "and arrives sooner");

		// Instant, turning in place, no script movement, and a move target
		BeginMap();
		Entity* a = Spawn({ { "classname", "monster_scientist" }, { "targetname", "a" }, { "origin", "0 0 0" } });
		Entity* b = Spawn({ { "classname", "monster_scientist" }, { "targetname", "b" }, { "origin", "50 50 0" } });
		Entity* c = Spawn({ { "classname", "monster_scientist" }, { "targetname", "c" }, { "origin", "-50 50 0" } });
		Entity* d = Spawn({ { "classname", "monster_scientist" }, { "targetname", "d" }, { "origin", "0 -80 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "s_a" }, { "m_iszEntity", "a" }, { "m_iszPlay", "wave" }, { "m_fMoveTo", "4" },
			{ "origin", "300 100 0" }, { "angles", "0 45 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "s_b" }, { "m_iszEntity", "b" }, { "m_iszPlay", "wave" }, { "m_fMoveTo", "5" },
			{ "origin", "999 0 0" }, { "angles", "0 180 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "s_c" }, { "m_iszEntity", "c" }, { "m_iszPlay", "wave" }, { "m_fMoveTo", "1" },
			{ "spawnflags", "128" }, { "origin", "999 0 0" } });
		Spawn({ { "classname", "info_node" }, { "targetname", "node" }, { "origin", "-200 -80 0" }, { "angles", "0 270 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "s_d" }, { "m_iszEntity", "d" }, { "m_iszPlay", "wave" }, { "m_fMoveTo", "2" },
			{ "m_iszMoveTarget", "node" }, { "origin", "999 0 0" } });
		RunFor(1.1f);
		for (const char* name : { "s_a", "s_b", "s_c", "s_d" })
			Entity_FireTargets(name, nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(a && Near(a->origin[0], 300.0f) && Near(a->origin[1], 100.0f) && Near(a->angles[1], 45.0f) && a->sequence == 3, "instant puts it on the mark at once");
		RunFor(0.6f);
		Check(b && Near(b->origin[0], 50.0f) && Near(b->origin[1], 50.0f) && b->sequence == 3, "turn stays where it is");
		Check(b && Near(b->angles[1], 180.0f, 0.5f), "and faces the mark's angle: " + std::to_string(b ? b->angles[1] : 0.0f));
		Check(c && Near(c->origin[0], -50.0f) && c->sequence == 3, "no script movement plays at once, in place");
		RunFor(1.6f);
		Check(d && Near(d->origin[0], -200.0f, 0.5f) && Near(d->origin[1], -80.0f, 0.5f) && Near(d->angles[1], 270.0f, 0.5f) && d->sequence == 3,
			"m_iszMoveTarget sends it to another entity's place and angle (an info_node)");

		// Targeting: a name is tried first, then a class within the radius (with * allowed), the nearest free one
		BeginMap();
		Entity* near1 = Spawn({ { "classname", "monster_scientist" }, { "origin", "100 0 0" } });
		Entity* near2 = Spawn({ { "classname", "monster_scientist" }, { "origin", "200 0 0" } });
		Entity* far1 = Spawn({ { "classname", "monster_scientist" }, { "origin", "3000 0 0" } });
		Entity* dead = Spawn({ { "classname", "monster_scientist" }, { "origin", "50 0 0" }, { "deadflag", "1" } });
		for (const char* name : { "one", "two", "three" })
			Spawn({ { "classname", "scripted_sequence" }, { "targetname", name }, { "m_iszEntity", "monster_sci*" }, { "m_iszPlay", "wave" },
				{ "m_flRadius", "600" }, { "origin", "0 0 0" } });
		Entity_FireTargets("one", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(dead && dead->sequence != 3 && near1 && near1->sequence == 3 && near2 && near2->sequence != 3, "the nearest living monster of the class takes the first script");
		Entity_FireTargets("two", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(near2 && near2->sequence == 3, "a monster another script holds is skipped: the second script takes the next one");
		Entity_FireTargets("three", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(far1 && far1->sequence != 3, "nothing in the radius is free: the third waits and the far one is not taken");
		RunFor(1.5f);
		Check((near1 && near1->sequence == 3) || (near2 && near2->sequence == 3), "the waiting script took a monster that was freed");
		RunFor(1.5f);
		Check(far1 && far1->sequence != 3, "the monster outside the radius is never used");

		// Two passes, and a loop that a second use ends
		BeginMap();
		Entity* twice = Spawn({ { "classname", "monster_scientist" }, { "targetname", "twice" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "x2" }, { "m_iszEntity", "twice" }, { "m_iszPlay", "wave" }, { "m_iRepeat", "2" },
			{ "target", "ended" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "ended" } });
		Entity_FireTargets("x2", nullptr, nullptr, USE_TOGGLE, 0.0f);
		const u32 firstStart = twice ? twice->sequenceStarts : 0;
		RunFor(1.2f);
		Check(twice && twice->sequence == 3 && twice->sequenceStarts == firstStart + 1 && g_used.empty(), "the second pass starts again from the first frame");
		RunFor(1.0f);
		Check(twice && IsIdleSequence(twice->sequence) && UsedList() == "ended", "and the end target fires after the second");
		g_used.clear();
		Entity* looper = Spawn({ { "classname", "monster_scientist" }, { "targetname", "looper" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "forever" }, { "m_iszEntity", "looper" }, { "m_iszPlay", "wave" }, { "m_iRepeat", "0" },
			{ "target", "ended" } });
		Entity_FireTargets("forever", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(5.5f);
		Check(looper && looper->sequence == 3 && g_used.empty(), "repeat 0 plays on");
		Entity_FireTargets("forever", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(looper && IsIdleSequence(looper->sequence) && UsedList() == "ended", "until the script is used again");

		// The monster goes mid-walk: the cancel target, not the end target; the script stays when repeatable
		BeginMap();
		Entity* lost = Spawn({ { "classname", "monster_scientist" }, { "targetname", "lost" } });
		Entity* lostScript = Spawn({ { "classname", "scripted_sequence" }, { "targetname", "walkaway" }, { "m_iszEntity", "lost" }, { "m_iszPlay", "wave" },
			{ "m_fMoveTo", "1" }, { "origin", "400 0 0" }, { "target", "ended" }, { "m_iszFireOnCancel", "cancelled" }, { "spawnflags", "4" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "ended" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "cancelled" } });
		Entity_FireTargets("walkaway", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(0.5f);
		if (lost)
			Entity_Remove(*lost);
		RunFor(0.3f);
		Check(UsedList() == "cancelled" && lostScript && !lostScript->IsRemoved(),
			"a monster lost on the way cancels the script, which stays when repeatable: " + UsedList());
		g_used.clear();
		Entity* dying = Spawn({ { "classname", "monster_scientist" }, { "targetname", "lost" } });
		Entity_FireTargets("walkaway", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(0.3f);
		if (dying)
			dying->deadFlag = 1;
		RunFor(0.3f);
		Check(UsedList() == "cancelled", "a monster that died on the way cancels it too: " + UsedList());
		g_used.clear();
		Entity* deadly = Spawn({ { "classname", "monster_scientist" }, { "targetname", "deadly" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "last" }, { "m_iszEntity", "deadly" }, { "m_iszPlay", "wave" }, { "m_iRepeat", "0" },
			{ "spawnflags", "256" }, { "target", "ended" }, { "m_iszFireOnCancel", "cancelled" } });
		Entity_FireTargets("last", nullptr, nullptr, USE_TOGGLE, 0.0f);
		if (deadly)
			deadly->deadFlag = 1;
		RunFor(0.3f);
		Check(UsedList() == "ended", "continue on death counts a death as the end: " + UsedList());

		// A walk into a wall is given up after a second
		host.traceBox = TraceWorld;
		Entity_SetHost(host);
		BeginMap();
		Entity* blocked = Spawn({ { "classname", "monster_scientist" }, { "targetname", "blocked" }, { "origin", "0 0 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "intowall" }, { "m_iszEntity", "blocked" }, { "m_iszPlay", "wave" }, { "m_fMoveTo", "1" },
			{ "origin", "500 0 0" }, { "m_iszFireOnCancel", "cancelled" }, { "target", "ended" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "ended" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "cancelled" } });
		RunFor(kTick);
		Entity_FireTargets("intowall", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(3.5f);
		Check(blocked && blocked->origin[0] < 300.0f && blocked->origin[0] > 200.0f && UsedList().empty(),
			"it walks up to the wall: " + std::to_string(blocked ? blocked->origin[0] : 0.0f));
		RunFor(3.0f);
		Check(UsedList() == "cancelled" && blocked && IsIdleSequence(blocked->sequence), "and gives up, back to its idles: " + UsedList());
		// Walking with collision keeps it on the floor
		BeginMap();
		Entity* walker = Spawn({ { "classname", "monster_scientist" }, { "targetname", "walker" }, { "origin", "-400 0 0" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "stroll" }, { "m_iszEntity", "walker" }, { "m_iszPlay", "wave" }, { "m_fMoveTo", "2" },
			{ "origin", "-200 0 0" } });
		RunFor(kTick);
		Entity_FireTargets("stroll", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(2.0f);
		Check(walker && Near(walker->origin[2], 0.0f, 0.5f) && Near(walker->origin[0], -200.0f, 0.5f), "a walk with collision ends on the floor at the mark");
		host.traceBox = nullptr;
		Entity_SetHost(host);

		// Leave corpse
		BeginMap();
		Entity* victim = Spawn({ { "classname", "monster_scientist" }, { "targetname", "victim" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "falls" }, { "m_iszEntity", "victim" }, { "m_iszPlay", "dead_sitting" }, { "spawnflags", "8" } });
		RunFor(kTick);
		Entity_FireTargets("falls", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(1.5f);
		Check(victim && victim->sequence == 4 && victim->deadFlag == 1 && victim->solid == SOLID_NOT, "leave corpse: it stays dead in the last pose");

		// Start on spawn, and a script fired by other entities
		BeginMap();
		Entity* early = Spawn({ { "classname", "monster_scientist" }, { "targetname", "early" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "auto" }, { "m_iszEntity", "early" }, { "m_iszPlay", "wave" }, { "spawnflags", "16" } });
		Check(early && early->sequence != 3, "start on spawn waits a second");
		RunFor(1.2f);
		Check(early && early->sequence == 3, "and then begins without a use");
		BeginMap();
		Entity* chained = Spawn({ { "classname", "monster_scientist" }, { "targetname", "chained" } });
		Spawn({ { "classname", "scripted_sequence" }, { "targetname", "chain" }, { "m_iszEntity", "chained" }, { "m_iszPlay", "wave" } });
		Spawn({ { "classname", "trigger_relay" }, { "targetname", "relay" }, { "target", "chain" } });
		Spawn({ { "classname", "trigger_auto" }, { "target", "relay" } });
		RunFor(0.05f);
		Check(chained && chained->sequence != 3, "trigger_auto does not fire in the first instants");
		RunFor(0.2f);
		Check(chained && chained->sequence == 3, "trigger_auto fires its target after the map starts: relay, then script");

		host.studioSequences = nullptr;
		host.playSound = nullptr;
		Entity_SetHost(host);
	}

	void TestScriptHelpers()
	{
		EntityHost host = Entity_GetHost();
		host.studioSequences = StudioSequences;
		host.playSound = RecordSound;
		Entity_SetHost(host);

		// trigger_auto: once, with the use type, removing itself with flag 1
		BeginMap();
		Spawn({ { "classname", "trigger_auto" }, { "target", "rec" }, { "triggerstate", "1" } });
		Spawn({ { "classname", "trigger_auto" }, { "target", "rec" }, { "spawnflags", "1" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "rec" } });
		RunFor(1.0f);
		Check(UsedList() == "rec,rec" && g_useTypes.size() == 2 &&
				((g_useTypes[0] == USE_ON && g_useTypes[1] == USE_TOGGLE) || (g_useTypes[1] == USE_ON && g_useTypes[0] == USE_TOGGLE)),
			"trigger_auto fires once with its use type: " + UsedList());
		RunFor(2.0f);
		Check(g_used.size() == 2, "and not again");

		// monstermaker: start on, a total, a limit of living children, children keys and name, the target on each
		BeginMap();
		Entity* maker = Spawn({ { "classname", "monstermaker" }, { "monstertype", "monster_scientist" }, { "m_cNumMonsters", "3" }, { "m_imaxlivechildren", "2" },
			{ "spawnflags", "1" }, { "child_name", "kid" }, { "child_body", "1" }, { "origin", "40 0 0" }, { "angles", "0 90 0" }, { "target", "rec" },
			{ "spawn_interval", "0.5" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "rec" } });
		RunFor(0.3f);
		Check(g_used.size() == 1, "it makes the first at once");
		RunFor(1.0f);
		Entity* firstKid = Entity_FindByTargetname(nullptr, "kid");
		Check(CountNamed("kid") == 2 && g_used.size() == 2, "and stops at two living: " + std::to_string(CountNamed("kid")));
		Check(firstKid && firstKid->classname == "monster_scientist" && firstKid->body == 1 && Near(firstKid->origin[0], 40.0f) && Near(firstKid->angles[1], 90.0f),
			"the children have the class, the child_ keys and the maker's place");
		RunFor(2.0f);
		Check(g_used.size() == 2 && maker && !maker->IsRemoved(), "it waits while the limit is reached");
		if (firstKid)
			firstKid->deadFlag = 1;
		RunFor(1.0f);
		Check(g_used.size() == 3, "a dead child makes room for the last one");
		RunFor(1.0f);
		Check(maker && maker->IsRemoved(), "and the maker goes when it made them all");

		// A cyclic maker makes one for each use; a normal one is toggled
		BeginMap();
		Entity* cyclic = Spawn({ { "classname", "monstermaker" }, { "monstertype", "monster_scientist" }, { "m_cNumMonsters", "-1" }, { "m_imaxlivechildren", "2" },
			{ "spawnflags", "4" }, { "targetname", "cyc" }, { "child_name", "cycled" } });
		for (int i = 0; i < 4; ++i)
			Entity_FireTargets("cyc", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(CountNamed("cycled") == 2 && cyclic && !cyclic->IsRemoved(), "a cyclic maker makes one per use up to its limit: " + std::to_string(CountNamed("cycled")));
		Entity* toggled = Spawn({ { "classname", "monstermaker" }, { "monstertype", "monster_scientist" }, { "m_cNumMonsters", "-1" }, { "m_imaxlivechildren", "10" },
			{ "targetname", "tog" }, { "child_name", "toggled" }, { "spawn_interval", "1" } });
		RunFor(2.0f);
		Check(CountNamed("toggled") == 0, "a maker that does not start on makes nothing");
		Entity_FireTargets("tog", nullptr, nullptr, USE_ON, 0.0f);
		RunFor(3.5f);
		const int running = CountNamed("toggled");
		Check(running >= 3 && running <= 5, "used on, it makes one every interval: " + std::to_string(running));
		Entity_FireTargets("tog", nullptr, nullptr, USE_OFF, 0.0f);
		RunFor(3.0f);
		Check(CountNamed("toggled") == running && toggled && !toggled->IsRemoved(), "and used off, it stops");
		Entity* none = Spawn({ { "classname", "monstermaker" }, { "targetname", "none" } });
		RunFor(kTick);
		Entity_FireTargets("none", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(none && !none->IsRemoved(), "a maker without a class is harmless");

		// A maker blocked by the spot waits until it is free
		host.traceBox = TraceWorld;
		Entity_SetHost(host);
		BeginMap();
		Spawn({ { "classname", "monstermaker" }, { "monstertype", "monster_scientist" }, { "spawnflags", "1" }, { "origin", "310 0 10" }, { "child_name", "inwall" } });
		Spawn({ { "classname", "monstermaker" }, { "monstertype", "monster_scientist" }, { "spawnflags", "17" }, { "origin", "310 0 10" }, { "child_name", "forced" } });
		RunFor(2.0f);
		Check(CountNamed("inwall") == 0, "a spot inside a wall makes nothing");
		Check(CountNamed("forced") == 1, "unless the maker is told not to check (flag 16)");
		host.traceBox = nullptr;
		Entity_SetHost(host);

		// scripted_sentence: plays the sample at the speaker, fires after the duration, locks for the refire time
		BeginMap();
		g_sounds.clear();
		g_soundVolumes.clear();
		Spawn({ { "classname", "monster_scientist" }, { "targetname", "talker" }, { "origin", "10 0 0" } });
		Entity* sentence = Spawn({ { "classname", "scripted_sentence" }, { "targetname", "say" }, { "sentence", "scientist/hello" }, { "entity", "talker" },
			{ "duration", "2" }, { "refire", "4" }, { "volume", "5" }, { "target", "rec" } });
		Spawn({ { "classname", "test_recorder" }, { "targetname", "rec" } });
		Entity_FireTargets("say", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(g_sounds.size() == 1 && g_sounds[0] == "scientist/hello.wav" && Near(g_soundVolumes[0], 0.5f), "a use plays the sample, half volume for 5");
		Entity_FireTargets("say", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(g_sounds.size() == 1, "a use while it is being said is ignored");
		RunFor(1.9f);
		Check(g_used.empty(), "the target waits for the end of the sentence");
		RunFor(0.2f);
		Check(UsedList() == "rec", "and fires when it is over");
		Entity_FireTargets("say", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(g_sounds.size() == 1, "it cannot be said again during the refire time");
		RunFor(4.1f);
		Entity_FireTargets("say", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(g_sounds.size() == 2 && sentence && !sentence->IsRemoved(), "but can afterwards");

		// A second sentence waits for the speaker; interrupt speaks over; fire once removes; a missing speaker gives up
		BeginMap();
		g_sounds.clear();
		Spawn({ { "classname", "monster_scientist" }, { "targetname", "talker" } });
		Entity* first = Spawn({ { "classname", "scripted_sentence" }, { "targetname", "one" }, { "sentence", "a.wav" }, { "entity", "talker" }, { "duration", "2" }, { "spawnflags", "1" } });
		Spawn({ { "classname", "scripted_sentence" }, { "targetname", "two" }, { "sentence", "b.wav" }, { "entity", "talker" }, { "duration", "1" } });
		Spawn({ { "classname", "scripted_sentence" }, { "targetname", "rude" }, { "sentence", "c.wav" }, { "entity", "talker" }, { "duration", "1" }, { "spawnflags", "4" } });
		Entity_FireTargets("one", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Entity_FireTargets("two", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(g_sounds.size() == 1, "the speaker is busy: the second sentence waits");
		Entity_FireTargets("rude", nullptr, nullptr, USE_TOGGLE, 0.0f);
		Check(g_sounds.size() == 2 && g_sounds[1] == "c.wav", "interrupt speech talks over it");
		RunFor(2.6f);
		Check(g_sounds.size() == 3 && g_sounds[2] == "b.wav", "the waiting one is said when the speaker is free");
		Check(first && (first->IsRemoved() || !first->used), "fire once removes the sentence");
		Spawn({ { "classname", "scripted_sentence" }, { "targetname", "nobody" }, { "sentence", "d.wav" }, { "entity", "ghost" } });
		Entity_FireTargets("nobody", nullptr, nullptr, USE_TOGGLE, 0.0f);
		RunFor(11.0f);
		Check(g_sounds.size() == 3, "a sentence whose speaker never shows up is dropped");

		host.studioSequences = nullptr;
		host.playSound = nullptr;
		Entity_SetHost(host);
	}
}

int main(int argc, char** argv)
{
	EntityHost host;
	host.brushModelBounds = BrushBounds;
	host.print = Print;
	host.changeLevel = RecordChangeLevel;
	Entity_SetHost(host);

	TestFgdParse();
	TestFgdInclude();
	TestFgdFuzz();
	if (argc > 1)
	{
		TestFgdFile(argv[1]);
	}
	TestKeyValues();
	TestHandles();
	TestFiringOrder();
	TestDelayAndKill();
	TestTriggers();
	TestBrushTrigger();
	TestChangeLevel();
	TestDoorAndToggle();
	TestBlockedDoor();
	TestGameReload();
	TestFgdDefaults();
	TestClassDefaults();
	TestIdleChoice();
	TestDropToFloor();
	TestScriptedSequence();
	TestScriptMachine();
	TestScriptEntities();
	TestScriptHelpers();
	Entity_Clear();

	if (g_failures == 0)
	{
		printf("EntityTest: all checks passed\n");
		return 0;
	}
	printf("EntityTest: %d check(s) failed\n", g_failures);
	return 1;
}
