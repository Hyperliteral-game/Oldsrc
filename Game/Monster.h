#pragma once

#include "Ai.h"
#include "AiBrain.h"
#include "AiCover.h"
#include "AiFollow.h"
#include "AiMover.h"
#include "AiNav.h"
#include "AiPerception.h"
#include "AiRelations.h"
#include "AiSequences.h"
#include "AiSpeech.h"
#include "AiWorld.h"
#include "WeaponLogic.h"

// What every monster of a class shares. The defaults are in MonsterClasses.cpp and config/monsters.cfg
// overrides them.

enum class AttackKind
{
	None,
	Melee,   // hurts the enemy when it is still within range at the moment of the blow
	Hitscan, // a shot that must reach the enemy
	Leap,    // a jump at the enemy that hurts it if the jump reaches it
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
	float leapSpeed = 380.0f; // leap: horizontal speed of the jump
	float recovery = 0.6f;    // leap: stands still this long after landing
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
	float flinchChance = 0.35f;     // chance that a smaller hit flinches too
	float corpseSeconds = 30.0f;    // how long a corpse stays; 0 = until the map ends
	SenseConfig sense;
	BrainConfig brain;
	MonsterAttack attack;

	// People: what only the guards and the scientists do
	bool armed = false;             // holds a pistol and shoots by the weapon rules (attack.kind is Hitscan)
	int holsteredBody = -1;         // the model's "body" while the weapon is put away (-1: leave the body alone)
	int drawnBody = -1;             // ... and while it is in the hand
	bool canBeUsed = false;         // the use key (or a use from a script) makes it follow, or wait
	bool screamsWhenHurt = false;   // uses the scream lines, not the pain ones, when hit
	bool hostileKey = false;        // a map key "hostile" 1 puts it in hostileClass
	char hostileClass[kRelationNameLength] = {};
	const SpeechTable* speech = nullptr;
};

constexpr int kMaxMonsters = 64;
constexpr int kMaxCorpses = 12;

// What a scripted sequence (run by the engine, see shared/api.h ScriptActorOps) has asked of a monster
// it holds: where to walk, which way to face, and whether it was hurt meanwhile
struct ScriptHold
{
	EntityHandle owner = INVALID_HANDLE; // the script entity; none when the monster is free
	bool noInterruption = false;         // damage is ignored while held
	bool hurt = false;                   // hurt since the script last asked
	bool moving = false;
	bool run = false;
	bool arrived = false;
	bool failed = false;
	int stuckEvents = 0;
	float goal[3] = {};
	bool turning = false;
	float faceYaw = 0.0f;
};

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
	char relationClass[kRelationNameLength] = {}; // its own class: the definition's, or the hostile one
	bool damaged = false;       // hurt since the last decision
	bool scripted = false;
	bool dead = false;
	ScriptHold script;          // what the scripted sequence holding it asks of it

	Activity activity = Activity::Idle;
	bool activityValid = false;
	double lastMovedTime = -1.0;
	double busyUntil = 0.0;     // flinching or attacking: no walking until then
	double nextFlinch = 0.0;
	double nextAttack = 0.0;
	double hitTime = 0.0;       // when the blow of the attack in progress lands
	bool hitPending = false;

	// People
	FollowState follow;
	float leaderDistance = 0.0f;
	WeaponState weapon;
	int bodyCount = 0;          // submodel combinations of the model, to know whether the body can change
	bool weaponShown = false;
	double lastCombatTime = -1.0e9;
	float coverSpot[3] = {};
	bool hasCoverSpot = false;
	double nextCoverSearch = 0.0;
	double coverUnavailableUntil = 0.0;
	SpeechGate speech;
	double nextIdleRemark = 0.0;

	// Leaping (the headcrab)
	LeapState leap;
	bool leapHit = false;       // the jump in progress has hurt its target already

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

// Remembers the class and registers it as an entity class. The definition is kept by address, so it
// has to stay where it is for as long as the game runs; changing it in place (a config reload)
// changes every monster of the class. False when the table is full or the engine refuses the class.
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
// Hands the engine the functions its scripted sequences drive the monsters with
void Monster_RegisterScriptOps();
// The relation class of an entity: "player" for the player, the monster's own, "" for others
const char* Monster_ClassOf(EntityHandle handle);
// The player pressed the use key: the person in front of them (inside kUseReach and the view cone)
// that answers to it is used (follows, or waits). Returns whether anyone was.
bool Monster_PlayerUse();

// A definition was changed in place: what monsters copied from it when they spawned is updated
void Monster_ConfigChanged();
// For the debug panel: one slot per monster there can be, false for a free one
u32 Monster_DebugSlotCount();
bool Monster_DebugInfo(u32 slot, MonsterDebugInfo* out);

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
// The debug toggle that makes monsters ignore the player
bool Ai_NoTarget();
// How far a noise of this kind is heard (game.cfg [noise])
float Ai_NoiseRadius(SoundKind kind);
void Ai_DebugLine(Vec3f from, Vec3f to, float r, float g, float b);
