#pragma once

// The decision part of a monster: a mood that follows what it has noticed, and an intent chosen by
// score among the things it could be doing. No engine calls: the monster code fills BrainInputs
// from what it perceives and carries out the intent that comes back. It runs on a fixed AI tick
// (kBrainTickSeconds), not every frame.

constexpr double kBrainTickSeconds = 0.1;

enum class Mood
{
	Idle,     // nothing going on
	Alert,    // heard or half saw something, or the fight just ended
	Combat,   // has an enemy to deal with
	Scripted, // a scripted sequence has taken over; senses are ignored
	Dead,
};

enum class Intent
{
	None,        // dead
	Stand,       // idle, looking about
	Investigate, // walk to where a noise came from
	Chase,       // go to the enemy (seen, or where it was last seen)
	Attack,      // the enemy is in reach
	Flee,        // get away from the enemy
	Script,      // a scripted sequence decides
	Follow,      // keep up with the person this monster was told to follow
	Cover,       // go to a place the enemy cannot see and wait there (low health)
};

// How many intents there are, for the arrays of scores
constexpr int kBrainIntentCount = 9;

struct BrainConfig
{
	float aggression = 0.6f;       // 0..1: how much it prefers fighting to everything else
	float fleeBelowHealth = 0.0f;  // runs away below this fraction of its health; 0 never flees
	bool fleeOnSight = false;      // runs from any enemy it knows of, whatever its health (the unarmed)
	float coverBelowHealth = 0.0f; // goes to cover below this fraction of its health; 0 never does
	float followNear = 100.0f;     // a follower stops walking when this close to the leader ...
	float followFar = 170.0f;      // ... and starts again when further than this
	float attackRange = 64.0f;     // distance it can attack from
	float combatSeconds = 8.0f;    // stays in combat this long after last seeing or being hit
	float alertSeconds = 6.0f;     // stays alert this long after the last sign of trouble
	float forgetSeconds = 15.0f;   // how long a sighting is remembered (EnemyMemory)
	float investigateSeconds = 8.0f; // gives up walking to a noise after this long
	float reactionSeconds = 0.25f; // seeing an enemy to starting the fight
	float switchBonus = 0.12f;     // score added to the intent it already has, so it does not dither
};

struct BrainInputs
{
	double now = 0.0;
	float healthFraction = 1.0f;
	bool scripted = false;
	bool dead = false;
	bool damaged = false;          // took damage since the last decision
	bool enemyVisible = false;     // an enemy is in sight now
	bool enemyInAttackRange = false; // ... and close enough (and clear) to attack
	bool hasMemory = false;        // an enemy was seen before (EnemyMemory valid)
	float memoryAge = 0.0f;        // seconds since it was seen
	bool heardSound = false;       // a noise worth checking was heard since the last decision
	bool investigateReached = false; // it is at the place the noise came from
	bool followActive = false;     // it was told to follow someone who is still around
	float leaderDistance = 0.0f;   // how far away that someone is
	bool coverAvailable = true;    // the last search for cover found a place (false: it found none)
};

struct BrainState
{
	Mood mood = Mood::Idle;
	Intent intent = Intent::Stand;
	double moodSince = 0.0;
	double intentSince = 0.0;
	double lastThreatTime = -1.0e9;   // last sight, noise or hit
	double firstSightTime = -1.0;     // when the current unbroken sighting began, -1 when not seeing
	double combatLastEvidence = -1.0e9; // last time an enemy was in sight or hit it
	bool investigating = false;
	float investigatePosition[3] = {};
	double investigateSince = 0.0;
};

struct BrainDecision
{
	Mood mood = Mood::Idle;
	Intent intent = Intent::Stand;
	bool moodChanged = false;
	bool intentChanged = false;
};

// Remembers a noise as the place to look at; the next decision may choose to go there
void Brain_NoteSound(BrainState& state, const float position[3], double now);
// Drops the noise (arrived, or the monster saw an enemy instead)
void Brain_ClearInvestigation(BrainState& state);
// The score each intent has for these inputs, for tests and debugging. Index with the Intent value.
void Brain_Scores(const BrainState& state, const BrainConfig& config, const BrainInputs& inputs, float outScores[kBrainIntentCount]);
// One decision
BrainDecision Brain_Think(BrainState& state, const BrainConfig& config, const BrainInputs& inputs);

const char* Brain_MoodName(Mood mood);
const char* Brain_IntentName(Intent intent);
