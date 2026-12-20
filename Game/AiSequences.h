#pragma once

// Choosing an animation by what the monster is doing. Model authors name their sequences freely
// ("idle1", "walk", "run_fast", "shoot_gun", "die_headshot"), so a sequence is matched to an
// activity by words in its name, tried in order of preference; several matches are picked from at
// random. Dying takes the hit group of the killing blow into account.

enum class Activity
{
	Idle,
	Walk,
	Run,
	Attack,
	Flinch,
	Die,
	Reload, // a shooter loading its weapon
	Leap,   // a jump at the enemy; falls back to the attack animations
};

constexpr int kMaxSequences = 64;
constexpr int kSequenceNameLength = 32;

struct SequenceTable
{
	int count = 0;
	char names[kMaxSequences][kSequenceNameLength] = {};
	int frames[kMaxSequences] = {};
	float fps[kMaxSequences] = {};
	bool looping[kMaxSequences] = {};

	void Clear() { count = 0; }
	// Appends the next sequence (index = the number it has in the model). False when full.
	bool Add(const char* name, int frameCount, float framesPerSecond, bool loops);
};

// Index of a sequence for the activity, or -1 when the model has none. hitGroup (the engine's
// HitGroup, 0 unknown) only matters for Activity::Die. random is any state the caller keeps; it is advanced.
int Sequences_Pick(const SequenceTable& table, Activity activity, int hitGroup, unsigned& random);
// Seconds a sequence takes once through, at normal speed
float Sequences_Duration(const SequenceTable& table, int index);
// Index of the sequence called name (ignoring case), -1 when there is none
int Sequences_Find(const SequenceTable& table, const char* name);
// Whether name contains pattern, ignoring case
bool Sequences_NameHas(const char* name, const char* pattern);
