#pragma once

#include "Ai.h"
#include "AiBrain.h"
#include "AiMover.h"
#include "AiNav.h"
#include "AiPerception.h"
#include "AiRelations.h"
#include "AiSequences.h"
#include "AiWorld.h"

// What every monster of a class shares. A later step reads these from config files; for now the
// classes are described in code (Ai.cpp).

enum class AttackKind
{
	None,
	Melee,   // hurts the enemy when it is still within range at the moment of the blow
	Hitscan, // a shot that must reach the enemy
};

struct MonsterAttack
{
	AttackKind kind = AttackKind::None;
	float damage = 10.0f;
	float range = 64.0f;
	float interval = 1.2f;   // from one attack to the next
	float delay = 0.35f;     // from the start of the animation to the blow
	float knockback = 100.0f;
	float spread = 0.0f;     // hitscan: half the width of the cone, as a tangent
};

struct MonsterDef
{
	char classname[32] = {};
	char relationClass[kRelationNameLength] = "monster";
	char model[96] = {};
	float health = 40.0f;
	float mins[3] = { -16.0f, -16.0f, 0.0f };
	float maxs[3] = { 16.0f, 16.0f, 72.0f };
	float walkSpeed = 90.0f;
	float runSpeed = 220.0f;
	float turnSpeed = 240.0f;
	float flinchDamage = 12.0f;     // a hit of at least this much makes it flinch
	float flinchInterval = 2.0f;    // and not again for this long
	float corpseSeconds = 30.0f;    // how long a corpse stays; 0 = until the map ends
	SenseConfig sense;
	BrainConfig brain;
	MonsterAttack attack;
};

constexpr int kMaxMonsters = 64;
constexpr int kMaxCorpses = 12;

// One living (or dead) monster. The entity itself is in the engine; this is what the AI keeps.
struct MonsterInstance
{
	bool used = false;
	EntityHandle handle = INVALID_HANDLE;
	const MonsterDef* def = nullptr;
	const SequenceTable* sequences = nullptr;

	BrainState brain;
	EnemyMemory memory;
	GrudgeList grudges;
	MoverState mover;
	MoverConfig moverConfig;

	EntityHandle enemy = INVALID_HANDLE;
	bool enemyVisible = false;
	float enemyFeet[3] = {};
	unsigned lastSoundId = 0;
	double nextBrainTick = 0.0;
	double lastThink = 0.0;
	double nextRepath = 0.0;
	float pathGoal[3] = {};
	bool hasPathGoal = false;
	bool damaged = false;       // hurt since the last decision
	bool scripted = false;
	bool dead = false;

	Activity activity = Activity::Idle;
	bool activityValid = false;
	double lastMovedTime = -1.0;
	double busyUntil = 0.0;     // flinching or attacking: no walking until then
	double nextFlinch = 0.0;
	double nextAttack = 0.0;
	double hitTime = 0.0;       // when the blow of the attack in progress lands
	bool hitPending = false;

	double deathEnd = 0.0;      // the death sequence is over
	double corpseFadeStart = 0.0;
	unsigned random = 1;

	// For the debug drawing: the last noise heard
	float heardPosition[3] = {};
	double heardTime = -1.0e9;
	Intent lastLoggedIntent = Intent::Stand;
	Mood lastLoggedMood = Mood::Idle;
};

// ---- Classes ----

// Remembers the class and registers it as an entity class. False when the table is full or the
// engine refuses the class.
bool Monster_Register(const MonsterDef& def);
void Monster_Clear();       // every instance (a new map, or shutdown)
void Monster_FreeModels();  // the models kept for their sequence lists
// Called once at the start of each fixed tick, before the monsters think: who is where
void Monster_BeginTick(double now);
void Monster_Purge();       // forgets instances whose entity is gone
int Monster_Count();
const MonsterInstance* Monster_At(int index); // 0 .. kMaxMonsters - 1, nullptr when unused
MonsterInstance* Monster_Find(EntityHandle handle);
bool Monster_SetScripted(EntityHandle handle, bool scripted);
// The relation class of an entity: "player" for the player, the monster's own, "" for others
const char* Monster_ClassOf(EntityHandle handle);

// Adds the senses and the path of every monster to the debug drawing (Ai_Render decides what)
void Monster_DebugDraw(bool senses, bool paths);

// ---- What monsters ask of Ai.cpp ----

const AiWorld& Ai_World();
SoundBus& Ai_Sounds();
const RelationTable& Ai_Relations();
// The walking graph, built the first time it is asked for after a map change; nullptr when it
// could not be built (no map, nothing to stand on)
const NavGrid* Ai_Nav();
NavQuery& Ai_NavQuery();
EntityHandle Ai_PlayerHandle();
bool Ai_PlayerDead();
bool Ai_ThinkEnabled();
bool Ai_DebugLog();
double Ai_Now();
void Ai_DebugLine(Vec3f from, Vec3f to, float r, float g, float b);
