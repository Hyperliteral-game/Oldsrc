#pragma once

// What a monster says, by situation. Each class has a small list of sound names for each
// situation (plausible names of the sounds a model's game data would carry); the monster code asks
// for one line when the situation happens and plays it if the sound exists. A line is not
// repeated at once and a monster does not talk over itself: SpeechGate limits how often it speaks.
// No engine calls, so the choices are tested without sound.

enum class Speech
{
	Follow,   // told to come along
	Wait,     // told to stay
	Alert,    // spotted an enemy
	Attack,   // shooting at it
	Cover,    // going for cover
	Reload,   // loading the weapon
	Hurt,     // took a hit
	Scream,   // a hit that frightens (the unarmed)
	Death,
	Idle,     // a remark when nothing is going on
	Count
};

constexpr int kSpeechVariants = 4;

struct SpeechTable
{
	// Names relative to the sound folder; a null entry ends the list of its situation
	const char* lines[static_cast<int>(Speech::Count)][kSpeechVariants] = {};
	// Seconds that must pass after a line of this situation before the same situation speaks again
	float cooldown[static_cast<int>(Speech::Count)] = {};
};

struct SpeechGate
{
	double nextAnySpeech = 0.0;                        // nothing is said before this time
	double nextOfKind[static_cast<int>(Speech::Count)] = {};
	int lastVariant[static_cast<int>(Speech::Count)] = {};
	unsigned random = 1;
};

// Seconds between any two lines of one monster, so it does not chatter
constexpr double kSpeechMinGap = 1.2;

// The sound to play for the situation at time now, or nullptr when the table has none, the monster
// spoke too recently, or this situation is still cooling down. Choosing counts as speaking: it
// starts the gaps, and the variant just used is not picked again right away when there are others.
// A death line ignores the gaps (a monster always cries out when it dies).
const char* Speech_Choose(const SpeechTable& table, SpeechGate& gate, Speech situation, double now);
const char* Speech_Name(Speech situation);
