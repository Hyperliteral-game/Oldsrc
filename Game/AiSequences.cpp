#include "AiSequences.h"

#include <cctype>
#include <cstring>

namespace
{
	struct PatternList
	{
		const char* patterns[8];
	};

	// Tried in order: the first pattern that matches any sequence decides the candidates
	const PatternList kIdle = { { "idle", "stand", "ambient", nullptr } };
	const PatternList kWalk = { { "walk", nullptr } };
	const PatternList kRun = { { "run", "sprint", nullptr } };
	const PatternList kAttack = { { "attack", "shoot", "fire", "swing", "bite", "claw", "melee", nullptr } };
	const PatternList kReload = { { "reload", nullptr } };
	const PatternList kLeap = { { "leap", "jump", nullptr } };
	const PatternList kFlinch = { { "flinch", "pain", "hurt", nullptr } };
	const PatternList kDieAny = { { "die_simple", "diesimple", "die", "death", "dead", nullptr } };

	// Index is the HitGroup value of the engine's api.h (1 head ... 7 right leg)
	const PatternList kDieByGroup[8] =
	{
		{ { nullptr } },
		{ { "headshot", "die_head", "head", nullptr } },
		{ { "die_chest", "chest", "diebackward", "die_back", nullptr } },
		{ { "gutshot", "die_gut", "gut", "belly", nullptr } },
		{ { "die_arm", "arm", nullptr } },
		{ { "die_arm", "arm", nullptr } },
		{ { "legshot", "die_leg", "leg", "dieforward", "die_forward", nullptr } },
		{ { "legshot", "die_leg", "leg", "dieforward", "die_forward", nullptr } },
	};

	unsigned NextRandom(unsigned& state)
	{
		state = state * 1664525u + 1013904223u;
		return state >> 8;
	}

	int PickFrom(const SequenceTable& table, const PatternList& list, unsigned& random, bool dieOnly, bool preferLooping = false)
	{
		for (const char* pattern : list.patterns)
		{
			if (!pattern)
				break;
			int matches[kMaxSequences];
			int found = 0;
			for (int i = 0; i < table.count; ++i)
			{
				if (!Sequences_NameHas(table.names[i], pattern))
					continue;
				// A hit group word alone ("head", "leg") must not pick a non death animation
				if (dieOnly && !(Sequences_NameHas(table.names[i], "die") || Sequences_NameHas(table.names[i], "death") ||
					Sequences_NameHas(table.names[i], "dead") || Sequences_NameHas(table.names[i], "shot")))
					continue;
				matches[found++] = i;
			}
			if (found > 0 && preferLooping)
			{
				// An idle or a walk that stops on its last frame would freeze the monster in mid stride
				int loops[kMaxSequences];
				int loopCount = 0;
				for (int i = 0; i < found; ++i)
				{
					if (table.looping[matches[i]])
						loops[loopCount++] = matches[i];
				}
				if (loopCount > 0)
				{
					for (int i = 0; i < loopCount; ++i)
						matches[i] = loops[i];
					found = loopCount;
				}
			}
			if (found > 0)
				return matches[found == 1 ? 0 : NextRandom(random) % static_cast<unsigned>(found)];
		}
		return -1;
	}
}

bool SequenceTable::Add(const char* name, int frameCount, float framesPerSecond, bool loops)
{
	if (count >= kMaxSequences)
		return false;
	strncpy_s(names[count], name ? name : "", _TRUNCATE);
	frames[count] = frameCount;
	fps[count] = framesPerSecond;
	looping[count] = loops;
	++count;
	return true;
}

int Sequences_Find(const SequenceTable& table, const char* name)
{
	for (int i = 0; i < table.count; ++i)
	{
		if (_stricmp(table.names[i], name) == 0)
			return i;
	}
	return -1;
}

bool Sequences_NameHas(const char* name, const char* pattern)
{
	const size_t patternLength = std::strlen(pattern);
	if (patternLength == 0)
		return false;
	for (const char* p = name; *p; ++p)
	{
		size_t i = 0;
		while (i < patternLength && p[i] && std::tolower(static_cast<unsigned char>(p[i])) == std::tolower(static_cast<unsigned char>(pattern[i])))
			++i;
		if (i == patternLength)
			return true;
	}
	return false;
}

int Sequences_Pick(const SequenceTable& table, Activity activity, int hitGroup, unsigned& random)
{
	switch (activity)
	{
	case Activity::Idle:
		return PickFrom(table, kIdle, random, false, true);
	case Activity::Walk:
		return PickFrom(table, kWalk, random, false, true);
	case Activity::Run:
	{
		const int run = PickFrom(table, kRun, random, false, true);
		return run >= 0 ? run : PickFrom(table, kWalk, random, false, true);
	}
	case Activity::Attack:
		return PickFrom(table, kAttack, random, false);
	case Activity::Flinch:
		return PickFrom(table, kFlinch, random, false);
	case Activity::Reload:
		return PickFrom(table, kReload, random, false);
	case Activity::Leap:
	{
		// A model without a jump animation still attacks with its ordinary one
		const int leap = PickFrom(table, kLeap, random, false);
		return leap >= 0 ? leap : PickFrom(table, kAttack, random, false);
	}
	case Activity::Die:
	{
		if (hitGroup > 0 && hitGroup < 8)
		{
			const int byGroup = PickFrom(table, kDieByGroup[hitGroup], random, true);
			if (byGroup >= 0)
				return byGroup;
		}
		return PickFrom(table, kDieAny, random, false);
	}
	}
	return -1;
}

float Sequences_Duration(const SequenceTable& table, int index)
{
	if (index < 0 || index >= table.count)
		return 0.0f;
	if (table.frames[index] <= 1)
		return 1.0f; // a one frame sequence is held for a second, as the engine plays it
	return table.fps[index] > 0.0f ? static_cast<float>(table.frames[index] - 1) / table.fps[index] : 0.0f;
}
