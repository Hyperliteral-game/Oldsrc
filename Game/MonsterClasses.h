#pragma once

#include "Monster.h"

// The monster classes of this game as plain data: their numbers, what they say, and the pistol a
// guard carries. No engine calls, so the tests use the same numbers the game runs with. The model
// and the box of a class come from the engine's class defaults when the game registers it
// (Ai.cpp), they are not repeated here. These are the compiled-in defaults; config/monsters.cfg
// overrides them (GameConfig.h).

struct MonsterClassSet
{
	MonsterDef aitest;    // the creature of the AI play test
	MonsterDef headcrab;
	MonsterDef zombie;
	MonsterDef guard;
	MonsterDef scientist;
	SpeechTable guardSpeech;
	SpeechTable scientistSpeech;
};

// Fills the set. The guard and the scientist point at the set's own speech tables, so the set must
// not be copied or moved afterwards.
void MonsterClasses_Fill(MonsterClassSet& set);

// The rules of the pistol a guard carries: the settings struct of the player's weapon, with a quicker
// draw and a looser aim than a player has
const PistolSettings& MonsterClasses_GuardPistol();
// The same object, for the config loader and the debug panel to change; Fill puts the defaults back
PistolSettings& MonsterClasses_GuardPistolForEdit();
