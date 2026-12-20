// Test for the combat code that needs no window, renderer or file system: hit box traces against
// posed studio models (StudioHitbox.cpp), damage and death on entities (Damage.cpp), model
// events between two frames (MdlGS.cpp), what a surface is made of (SurfaceMaterial.cpp), all
// compiled from the engine's own sources.
//
// Usage: CombatTest <directory with models/oldsrc_target.mdl and models/v_9mmhandgun.mdl>
//   (written by tools/make_test_mdl.py)
// Exit code 0 = every check passed.

#include "Damage.h"
#include "Entity.h"
#include "MdlGS.h"
#include "StudioHitbox.h"
#include "SurfaceMaterial.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;
	int g_checks = 0;

#define CHECK(cond) \
	do { ++g_checks; if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	bool Near(float a, float b, float tolerance = 1e-2f)
	{
		return std::fabs(a - b) <= tolerance;
	}

	std::vector<uint8_t> ReadFile(const std::string& path)
	{
		std::ifstream file(path, std::ios::binary);
		return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	}

	bool LoadModel(const std::string& path, std::vector<uint8_t>& bytes, StudioModelGS& model)
	{
		bytes = ReadFile(path);
		if (bytes.empty())
		{
			std::printf("FAIL: cannot read %s\n", path.c_str());
			++g_failures;
			return false;
		}
		std::string error;
		if (!ParseStudioModelGS({ bytes.data(), bytes.size() }, {}, {}, model, &error))
		{
			std::printf("FAIL: %s does not parse: %s\n", path.c_str(), error.c_str());
			++g_failures;
			return false;
		}
		return true;
	}

	// The target posed in sequence/frame, placed at origin and yaw, then a ray traced through it
	struct PosedTarget
	{
		StudioModelGS model;
		std::vector<uint8_t> bytes;
		std::vector<StudioMatrix3x4> worldBones;

		bool Pose(const std::string& directory, int sequence, float frame, const float origin[3], float yaw)
		{
			if (model.hitboxes.empty() && !LoadModel(directory + "/models/oldsrc_target.mdl", bytes, model))
				return false;
			std::vector<StudioMatrix3x4> bones;
			if (!StudioSetupBonesGS(model, sequence, frame, bones))
				return false;
			const float angles[3] = { 0.0f, yaw, 0.0f };
			Hitbox_PlaceBones(bones, origin, angles, 1.0f, worldBones);
			return true;
		}

		// The hit group the ray meets first, -1 for a miss
		int Group(float sx, float sy, float sz, float ex, float ey, float ez, float* outFraction = nullptr) const
		{
			const float start[3] = { sx, sy, sz }, end[3] = { ex, ey, ez };
			HitboxHit hit;
			if (!Hitbox_Trace(model, worldBones, start, end, hit))
				return -1;
			if (outFraction)
				*outFraction = hit.fraction;
			return hit.group;
		}
	};

	void TestHitboxes(const std::string& directory)
	{
		const float origin[3] = { 100.0f, 0.0f, 0.0f };
		PosedTarget target;
		CHECK(target.Pose(directory, 0, 0.0f, origin, 0.0f));
		CHECK(target.model.hitboxes.size() == 7);

		// Straight along +X at the height of each part: the group the model's author gave it
		float fraction = 0.0f;
		CHECK(target.Group(0, 0, 66, 200, 0, 66, &fraction) == 1); // head
		CHECK(Near(fraction, 0.475f)); // the box starts at x 95, 95 of 200
		CHECK(target.Group(0, 0, 50, 200, 0, 50) == 2);  // chest
		CHECK(target.Group(0, 0, 36, 200, 0, 36) == 3);  // stomach
		CHECK(target.Group(0, 13, 50, 200, 13, 50) == 4); // left arm (+Y)
		CHECK(target.Group(0, -13, 50, 200, -13, 50) == 5); // right arm
		CHECK(target.Group(0, 5, 10, 200, 5, 10) == 6);  // left leg
		CHECK(target.Group(0, -5, 10, 200, -5, 10) == 7); // right leg
		// From above and from behind
		CHECK(target.Group(100, 0, 200, 100, 0, 0) == 1);
		CHECK(target.Group(300, 0, 50, 0, 0, 50) == 2);

		// Misses: above the head, beside the body, a ray that stops short, a ray going away
		CHECK(target.Group(0, 0, 90, 200, 0, 90) == -1);
		CHECK(target.Group(0, 40, 50, 200, 40, 50) == -1);
		CHECK(target.Group(0, 0, 66, 90, 0, 66) == -1);
		CHECK(target.Group(0, 0, 66, -200, 0, 66) == -1);
		// Between the legs
		CHECK(target.Group(0, 0, 10, 200, 0, 10) == -1);

		// A ray that starts inside a box hits it at fraction 0
		CHECK(target.Group(100, 0, 66, 200, 0, 66, &fraction) == 1);
		CHECK(fraction == 0.0f);

		// A degenerate ray and bad numbers
		CHECK(target.Group(100, 0, 66, 100, 0, 66) == 1 || target.Group(100, 0, 66, 100, 0, 66) == -1); // must not crash
		const float nan = std::numeric_limits<float>::quiet_NaN();
		CHECK(target.Group(nan, 0, 66, 200, 0, 66) == -1);
		CHECK(target.Group(0, 0, 66, 200, nan, 66) == -1);
		CHECK(target.Group(0, 0, 66, std::numeric_limits<float>::infinity(), 0, 66) == -1);

		// The hit normal faces back against the ray
		{
			const float start[3] = { 0, 0, 50 }, end[3] = { 200, 0, 50 };
			HitboxHit hit;
			CHECK(Hitbox_Trace(target.model, target.worldBones, start, end, hit));
			CHECK(Near(hit.normal[0], -1.0f) && Near(hit.normal[1], 0.0f) && Near(hit.normal[2], 0.0f));
			CHECK(Near(hit.point[0], 93.0f)); // the chest's front, 7 units before the origin
		}
	}

	void TestHitboxesTurned(const std::string& directory)
	{
		// Turned to face the other way, the model's left arm is on the -Y side
		const float origin[3] = { 100.0f, 0.0f, 0.0f };
		PosedTarget turned;
		CHECK(turned.Pose(directory, 0, 0.0f, origin, 180.0f));
		CHECK(turned.Group(0, -13, 50, 200, -13, 50) == 4);
		CHECK(turned.Group(0, 13, 50, 200, 13, 50) == 5);
		// Turned a quarter: the front is now towards +Y, so a ray along Y meets the chest
		PosedTarget quarter;
		CHECK(quarter.Pose(directory, 0, 0.0f, origin, 90.0f));
		CHECK(quarter.Group(100, -200, 50, 100, 200, 50) == 2);
		// Moved: the same ray misses where the model stood
		const float moved[3] = { 100.0f, 80.0f, 0.0f };
		PosedTarget away;
		CHECK(away.Pose(directory, 0, 0.0f, moved, 0.0f));
		CHECK(away.Group(0, 0, 50, 200, 0, 50) == -1);
		CHECK(away.Group(0, 80, 50, 200, 80, 50) == 2);
	}

	void TestHitboxesFollowAnimation(const std::string& directory)
	{
		const float origin[3] = { 100.0f, 0.0f, 0.0f };
		PosedTarget standing, fallen;
		CHECK(standing.Pose(directory, 0, 0.0f, origin, 0.0f));
		CHECK(fallen.Pose(directory, 1, 11.0f, origin, 0.0f)); // the last frame of the death sequence
		// Standing, the head is at 66; fallen, nothing is that high
		CHECK(standing.Group(0, 0, 66, 200, 0, 66) == 1);
		CHECK(fallen.Group(0, 0, 66, 200, 0, 66) == -1);
		// The model lies along X now: a ray along X near the floor meets the head from one end and the
		// stomach from the other (the legs leave a gap at y 0)
		const int fromBelow = fallen.Group(-300, 0, 0.5f, 600, 0, 0.5f);
		const int fromAbove = fallen.Group(600, 0, 0.5f, -300, 0, 0.5f);
		CHECK((fromBelow == 1 && fromAbove == 3) || (fromBelow == 3 && fromAbove == 1));
		// Halfway through the fall the head has left its standing place
		PosedTarget falling;
		CHECK(falling.Pose(directory, 1, 5.0f, origin, 0.0f));
		CHECK(falling.Group(0, 0, 66, 200, 0, 66) != 1);
	}

	void TestBoxTrace()
	{
		const float mins[3] = { -16, -16, 0 }, maxs[3] = { 16, 16, 72 };
		HitboxHit hit;
		const float a[3] = { -100, 0, 36 }, b[3] = { 100, 0, 36 };
		CHECK(Hitbox_TraceBox(mins, maxs, a, b, hit));
		CHECK(Near(hit.fraction, 0.42f) && Near(hit.point[0], -16.0f) && Near(hit.normal[0], -1.0f));
		CHECK(hit.group == 0);
		const float c[3] = { -100, 30, 36 }, d[3] = { 100, 30, 36 };
		CHECK(!Hitbox_TraceBox(mins, maxs, c, d, hit)); // passes beside it
		const float e[3] = { 0, 0, 36 }, f[3] = { 100, 0, 36 };
		CHECK(Hitbox_TraceBox(mins, maxs, e, f, hit) && hit.fraction == 0.0f);
		const float g[3] = { 100, 0, 36 }, h[3] = { -100, 0, 36 };
		CHECK(Hitbox_TraceBox(mins, maxs, g, h, hit) && Near(hit.normal[0], 1.0f));
		// Parallel to a face but outside its slab
		const float i[3] = { -100, 0, 80 }, j[3] = { 100, 0, 80 };
		CHECK(!Hitbox_TraceBox(mins, maxs, i, j, hit));
	}

	// ---- damage ----

	int g_damaged = 0, g_killed = 0;
	float g_lastApplied = 0.0f;
	int g_lastHitGroup = -1;

	void OnDamaged(EntityHandle, const DamageInfo* info, f32 applied)
	{
		++g_damaged;
		g_lastApplied = applied;
		g_lastHitGroup = info->hitGroup;
	}

	void OnKilled(EntityHandle, const DamageInfo*)
	{
		++g_killed;
	}

	DamageInfo Hit(float amount, int group = 0, float knockback = 0.0f)
	{
		DamageInfo info = {};
		info.amount = amount;
		info.hitGroup = group;
		info.knockback = knockback;
		info.direction = { 1.0f, 0.0f, 0.0f };
		return info;
	}

	void Print(int, const char*)
	{
	}

	Entity* NewVictim(bool damageable = true)
	{
		Entity* entity = Entity_SpawnFromKeys({ { "classname", "info_target" } });
		if (!entity)
			return nullptr;
		entity->health = 100.0f;
		entity->takeDamage = damageable ? 1 : 0;
		entity->gameDamaged = OnDamaged;
		entity->gameKilled = OnKilled;
		g_damaged = g_killed = 0;
		return entity;
	}

	void TestDamage()
	{
		Entity* victim = NewVictim();
		CHECK(victim != nullptr);
		if (!victim)
			return;
		CHECK(Damage_Apply(*victim, Hit(30.0f, 2)) == 30.0f);
		CHECK(victim->health == 70.0f && victim->deadFlag == 0);
		CHECK(g_damaged == 1 && g_killed == 0 && g_lastApplied == 30.0f && g_lastHitGroup == 2);

		// Bad amounts change nothing
		const float nan = std::numeric_limits<float>::quiet_NaN();
		CHECK(Damage_Apply(*victim, Hit(0.0f)) == 0.0f);
		CHECK(Damage_Apply(*victim, Hit(-5.0f)) == 0.0f);
		CHECK(Damage_Apply(*victim, Hit(nan)) == 0.0f);
		CHECK(Damage_Apply(*victim, Hit(std::numeric_limits<float>::infinity())) == 0.0f);
		CHECK(victim->health == 70.0f && g_damaged == 1);

		// Death: health stops at 0, the killed handler runs once, the dead take no more
		CHECK(Damage_Apply(*victim, Hit(500.0f)) == 500.0f);
		CHECK(victim->health == 0.0f && victim->deadFlag == 1);
		CHECK(g_damaged == 2 && g_killed == 1);
		CHECK(Damage_Apply(*victim, Hit(10.0f)) == 0.0f);
		CHECK(g_damaged == 2 && g_killed == 1);

		// Exactly the health left is a death too
		Entity* second = NewVictim();
		CHECK(second && Damage_Apply(*second, Hit(100.0f)) == 100.0f && second->deadFlag == 1 && g_killed == 1);

		// What cannot be hurt
		Entity* rock = NewVictim(false);
		CHECK(rock && Damage_Apply(*rock, Hit(50.0f)) == 0.0f && rock->health == 100.0f && g_damaged == 0);

		// Removed entities take nothing and no handler runs
		Entity* doomed = NewVictim();
		if (doomed)
		{
			Entity_Remove(*doomed);
			CHECK(Damage_Apply(*doomed, Hit(50.0f)) == 0.0f && g_damaged == 0);
		}
	}

	void TestKnockback()
	{
		Entity* walker = NewVictim();
		if (!walker)
			return;
		walker->movetype = MOVETYPE_STEP;
		walker->velocity[0] = walker->velocity[1] = walker->velocity[2] = 0.0f;
		CHECK(Damage_Apply(*walker, Hit(10.0f, 0, 200.0f)) == 10.0f);
		CHECK(Near(walker->velocity[0], 200.0f) && walker->velocity[1] == 0.0f);

		// Fixed things stay put
		Entity* wall = NewVictim();
		wall->movetype = MOVETYPE_PUSH;
		CHECK(Damage_Apply(*wall, Hit(10.0f, 0, 200.0f)) == 10.0f && wall->velocity[0] == 0.0f);
		Entity* still = NewVictim();
		still->movetype = MOVETYPE_NONE;
		Damage_Apply(*still, Hit(10.0f, 0, 200.0f));
		CHECK(still->velocity[0] == 0.0f);

		// A hook (the player's movement) takes the push over
		static float s_pushed[3];
		s_pushed[0] = s_pushed[1] = s_pushed[2] = 0.0f;
		Damage_SetKnockbackHook([](Entity&, const float impulse[3]) { std::memcpy(s_pushed, impulse, sizeof(s_pushed)); });
		Entity* hooked = NewVictim();
		hooked->movetype = MOVETYPE_WALK;
		Damage_Apply(*hooked, Hit(10.0f, 0, 50.0f));
		CHECK(Near(s_pushed[0], 50.0f) && hooked->velocity[0] == 0.0f);
		Damage_SetKnockbackHook(nullptr);

		// No knockback asked, none given; a bad direction gives none
		Entity* calm = NewVictim();
		calm->movetype = MOVETYPE_STEP;
		Damage_Apply(*calm, Hit(10.0f));
		CHECK(calm->velocity[0] == 0.0f);
		DamageInfo bad = Hit(10.0f, 0, 50.0f);
		bad.direction.x = std::numeric_limits<float>::quiet_NaN();
		Damage_Apply(*calm, bad);
		CHECK(std::isfinite(calm->velocity[0]) && calm->velocity[0] == 0.0f);

		// The dead are pushed no more
		Entity* dead = NewVictim();
		dead->movetype = MOVETYPE_STEP;
		Damage_Apply(*dead, Hit(1000.0f, 0, 50.0f));
		const float afterDeath = dead->velocity[0];
		Damage_Apply(*dead, Hit(10.0f, 0, 50.0f));
		CHECK(dead->velocity[0] == afterDeath);
	}

	void TestHandlersDropped()
	{
		// A handler may remove the entity it was told about; nothing may touch it afterwards
		static EntityHandle s_handle = INVALID_HANDLE;
		Entity* victim = NewVictim();
		s_handle = victim->Handle();
		victim->gameKilled = [](EntityHandle self, const DamageInfo*) { Entity_Remove(*Entity_FromHandle(self)); };
		CHECK(Damage_Apply(*victim, Hit(1000.0f)) == 1000.0f);
		Entity_FreeRemoved();
		CHECK(Entity_FromHandle(s_handle) == nullptr);
		// A game.dll reload drops the handlers
		Entity* other = NewVictim();
		Entity_GameUnloading();
		CHECK(other->gameDamaged == nullptr && other->gameKilled == nullptr);
		CHECK(Damage_Apply(*other, Hit(10.0f)) == 10.0f && g_damaged == 0);
	}

	// ---- events ----

	StudioSequenceGS SequenceWithEvents(int frames, std::initializer_list<int> eventFrames)
	{
		StudioSequenceGS sequence;
		sequence.numFrames = frames;
		int number = 100;
		for (int frame : eventFrames)
		{
			StudioEventGS event;
			event.frame = frame;
			event.event = number++;
			sequence.events.push_back(event);
		}
		return sequence;
	}

	std::vector<int> Passed(const StudioSequenceGS& sequence, float from, float to)
	{
		std::vector<const StudioEventGS*> events;
		StudioEventsBetweenGS(sequence, from, to, events);
		std::vector<int> numbers;
		for (const StudioEventGS* event : events)
			numbers.push_back(event->event);
		return numbers;
	}

	void TestEvents(const std::string& directory)
	{
		const StudioSequenceGS sequence = SequenceWithEvents(10, { 0, 3, 3, 7 });
		CHECK(Passed(sequence, -1.0f, 0.0f) == std::vector<int>({ 100 }));          // a new sequence plays frame 0's event
		CHECK(Passed(sequence, 0.0f, 2.5f).empty());                                  // frame 0 already played
		CHECK(Passed(sequence, 2.5f, 3.0f) == std::vector<int>({ 101, 102 }));        // both events of frame 3, in order
		CHECK(Passed(sequence, 3.0f, 6.9f).empty());                                  // not twice
		CHECK(Passed(sequence, 3.0f, 7.0f) == std::vector<int>({ 103 }));             // the frame reached counts
		CHECK(Passed(sequence, -1.0f, 9.0f) == std::vector<int>({ 100, 101, 102, 103 }));
		// A sequence that does not loop never wraps: going back in time passes nothing
		CHECK(Passed(sequence, 8.0f, 3.5f).empty());
		// Looping past the end: the rest of this lap, then the start of the next
		StudioSequenceGS looping = sequence;
		looping.flags = StudioSeq_Looping;
		CHECK(Passed(looping, 8.0f, 3.5f) == std::vector<int>({ 100, 101, 102 }));
		CHECK(Passed(looping, 6.5f, 1.0f) == std::vector<int>({ 103, 100 }));
		CHECK(Passed(sequence, 5.0f, 5.0f).empty());
		CHECK(Passed(SequenceWithEvents(10, {}), -1.0f, 9.0f).empty());

		// The pistol's view model: a flash and a sound on the first frame of the attack
		std::vector<uint8_t> bytes;
		StudioModelGS pistol;
		if (!LoadModel(directory + "/models/v_9mmhandgun.mdl", bytes, pistol))
			return;
		int attack = -1, reload = -1;
		for (size_t i = 0; i < pistol.sequences.size(); ++i)
		{
			if (pistol.sequences[i].label == "attack")
				attack = static_cast<int>(i);
			if (pistol.sequences[i].label == "reload")
				reload = static_cast<int>(i);
		}
		CHECK(attack >= 0 && reload >= 0);
		if (attack < 0 || reload < 0)
			return;
		std::vector<const StudioEventGS*> events;
		StudioEventsBetweenGS(pistol.sequences[attack], -1.0f, 0.0f, events);
		CHECK(events.size() == 2 && events[0]->event == 5001 && events[1]->event == 5004);
		CHECK(events.size() == 2 && events[1]->options == "weapons/pl_gun3.wav");
		events.clear();
		StudioEventsBetweenGS(pistol.sequences[reload], 0.0f, 11.0f, events);
		CHECK(events.size() == 2 && events[0]->options == "weapons/clip_out.wav" && events[1]->options == "weapons/clip_in.wav");
		CHECK(pistol.attachments.size() == 1 && Near(pistol.attachments[0].origin[0], 13.0f) && pistol.attachments[0].name == "muzzle");
	}

	void TestMaterials()
	{
		CHECK(SurfaceMaterial_FromTextureName("metal_plate") == SURFACE_METAL);
		CHECK(SurfaceMaterial_FromTextureName("METAL_PLATE") == SURFACE_METAL);
		CHECK(SurfaceMaterial_FromTextureName("+0wood_door") == SURFACE_WOOD);
		CHECK(SurfaceMaterial_FromTextureName("-2tile_floor") == SURFACE_TILE);
		CHECK(SurfaceMaterial_FromTextureName("{grate01") == SURFACE_GRATE);
		CHECK(SurfaceMaterial_FromTextureName("!water") == SURFACE_CONCRETE); // not wood, though it starts with w
		CHECK(SurfaceMaterial_FromTextureName("dirt_path") == SURFACE_DIRT);
		CHECK(SurfaceMaterial_FromTextureName("vent_a") == SURFACE_VENT);
		CHECK(SurfaceMaterial_FromTextureName("pc_screen") == SURFACE_COMPUTER);
		CHECK(SurfaceMaterial_FromTextureName("y_window") == SURFACE_GLASS);
		CHECK(SurfaceMaterial_FromTextureName("fleshy") == SURFACE_FLESH);
		CHECK(SurfaceMaterial_FromTextureName("sky") == SURFACE_SKY);
		CHECK(SurfaceMaterial_FromTextureName("skybox_a") == SURFACE_SKY);
		CHECK(SurfaceMaterial_FromTextureName("brick") == SURFACE_CONCRETE);
		CHECK(SurfaceMaterial_FromTextureName("") == SURFACE_CONCRETE);
		CHECK(SurfaceMaterial_FromTextureName(nullptr) == SURFACE_CONCRETE);
		CHECK(SurfaceMaterial_FromTextureName("+") == SURFACE_CONCRETE);
		CHECK(std::strcmp(SurfaceMaterial_Name(SURFACE_METAL), "metal") == 0);
		CHECK(std::strcmp(SurfaceMaterial_Name(SURFACE_FLESH), "flesh") == 0);
		for (int m = 0; m < SURFACE_COUNT; ++m)
			CHECK(SurfaceMaterial_Name(static_cast<SurfaceMaterial>(m))[0] != '\0');
	}
}

int main(int argc, char** argv)
{
	const std::string directory = argc > 1 ? argv[1] : ".";
	EntityHost host;
	host.print = Print;
	Entity_SetHost(host);
	Entity_BeginMap("maps/test.bsp", 1);
	Entity_SpawnMapEntities({ { { "classname", "worldspawn" } } });

	TestHitboxes(directory);
	TestHitboxesTurned(directory);
	TestHitboxesFollowAnimation(directory);
	TestBoxTrace();
	TestDamage();
	TestKnockback();
	TestHandlersDropped();
	TestEvents(directory);
	TestMaterials();

	Entity_Clear();
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
