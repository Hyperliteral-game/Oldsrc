#include "AiSpeech.h"

namespace
{
	unsigned NextRandom(unsigned& state)
	{
		state = state * 1664525u + 1013904223u;
		return state >> 8;
	}
}

const char* Speech_Choose(const SpeechTable& table, SpeechGate& gate, Speech situation, double now)
{
	const int index = static_cast<int>(situation);
	if (index < 0 || index >= static_cast<int>(Speech::Count))
		return nullptr;
	int variants = 0;
	while (variants < kSpeechVariants && table.lines[index][variants])
		++variants;
	if (variants == 0)
		return nullptr;
	const bool dying = situation == Speech::Death;
	if (!dying && (now < gate.nextAnySpeech || now < gate.nextOfKind[index]))
		return nullptr;

	int pick = 0;
	if (variants > 1)
	{
		// Anything but the line used last time for this situation
		pick = static_cast<int>(NextRandom(gate.random) % static_cast<unsigned>(variants - 1));
		if (pick >= gate.lastVariant[index])
			++pick;
	}
	gate.lastVariant[index] = pick;
	gate.nextAnySpeech = now + kSpeechMinGap;
	gate.nextOfKind[index] = now + table.cooldown[index];
	return table.lines[index][pick];
}

const char* Speech_Name(Speech situation)
{
	switch (situation)
	{
	case Speech::Follow: return "follow";
	case Speech::Wait: return "wait";
	case Speech::Alert: return "alert";
	case Speech::Attack: return "attack";
	case Speech::Cover: return "cover";
	case Speech::Reload: return "reload";
	case Speech::Hurt: return "hurt";
	case Speech::Scream: return "scream";
	case Speech::Death: return "death";
	case Speech::Idle: return "idle";
	case Speech::Count: break;
	}
	return "?";
}
