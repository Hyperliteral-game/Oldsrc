#include "MonsterClasses.h"

#include <cstring>
#include <initializer_list>

namespace
{
	void SetLines(SpeechTable& table, Speech situation, float cooldown, std::initializer_list<const char*> names)
	{
		const int index = static_cast<int>(situation);
		int n = 0;
		for (const char* name : names)
		{
			if (n < kSpeechVariants)
				table.lines[index][n++] = name;
		}
		table.cooldown[index] = cooldown;
	}

	// The sound names a security guard's and a scientist's data would plausibly carry; a name the game
	// does not have plays nothing
	void BuildSpeech(MonsterClassSet& set)
	{
		SpeechTable& guard = set.guardSpeech;
		SetLines(guard, Speech::Follow, 2.0f, { "barney/ba_ok1.wav", "barney/ba_ok2.wav" });
		SetLines(guard, Speech::Wait, 2.0f, { "barney/ba_wait1.wav", "barney/ba_wait2.wav" });
		SetLines(guard, Speech::Alert, 6.0f, { "barney/ba_alert1.wav", "barney/ba_alert2.wav", "barney/ba_alert3.wav" });
		SetLines(guard, Speech::Attack, 4.0f, { "barney/ba_attack1.wav", "barney/ba_attack2.wav" });
		SetLines(guard, Speech::Cover, 5.0f, { "barney/ba_cover1.wav", "barney/ba_cover2.wav" });
		SetLines(guard, Speech::Reload, 5.0f, { "barney/ba_reload1.wav", "barney/ba_reload2.wav" });
		SetLines(guard, Speech::Hurt, 1.5f, { "barney/ba_pain1.wav", "barney/ba_pain2.wav", "barney/ba_pain3.wav" });
		SetLines(guard, Speech::Death, 0.0f, { "barney/ba_die1.wav", "barney/ba_die2.wav", "barney/ba_die3.wav" });

		SpeechTable& scientist = set.scientistSpeech;
		SetLines(scientist, Speech::Follow, 2.0f, { "scientist/sci_ok1.wav", "scientist/sci_ok2.wav" });
		SetLines(scientist, Speech::Wait, 2.0f, { "scientist/sci_wait1.wav", "scientist/sci_wait2.wav" });
		SetLines(scientist, Speech::Alert, 6.0f, { "scientist/sci_fear1.wav", "scientist/sci_fear2.wav", "scientist/sci_fear3.wav" });
		SetLines(scientist, Speech::Scream, 1.5f, { "scientist/sci_scream1.wav", "scientist/sci_scream2.wav", "scientist/sci_scream3.wav" });
		SetLines(scientist, Speech::Hurt, 1.5f, { "scientist/sci_pain1.wav", "scientist/sci_pain2.wav" });
		SetLines(scientist, Speech::Death, 0.0f, { "scientist/sci_die1.wav", "scientist/sci_die2.wav", "scientist/sci_die3.wav" });
	}
}

namespace
{
	// The guard's pistol rules live apart from the set because the monster code reads them through a
	// function, and a config reload changes them in place
	PistolSettings g_guardPistol;

	void ResetGuardPistol()
	{
		g_guardPistol = PistolSettings();
		g_guardPistol.config.drawTime = 0.3;
		g_guardPistol.spread = 0.03f;
	}
}

const PistolSettings& MonsterClasses_GuardPistol()
{
	return g_guardPistol;
}

PistolSettings& MonsterClasses_GuardPistolForEdit()
{
	return g_guardPistol;
}

void MonsterClasses_Fill(MonsterClassSet& set)
{
	BuildSpeech(set);
	ResetGuardPistol();

	// A creature made for testing the AI: it hunts the player on sight and by ear, and hits at close range
	MonsterDef& test = set.aitest;
	strncpy_s(test.classname, "monster_aitest", _TRUNCATE);
	strncpy_s(test.relationClass, "aitest", _TRUNCATE);
	strncpy_s(test.model, "models/oldsrc_npc.mdl", _TRUNCATE);
	test.health = 60.0f;
	test.walkSpeed = 90.0f;
	test.runSpeed = 200.0f;
	test.brain.attackRange = 56.0f;
	test.brain.fleeBelowHealth = 0.0f;
	test.attack.kind = AttackKind::Melee;
	test.attack.damage = 6.0f;
	test.attack.range = 56.0f;
	test.attack.interval = 1.0f;
	test.attack.delay = 0.35f;

	// The headcrab: small and quick, jumps at its enemy from a distance and bites as it lands on it. A
	// single hit kills it. The model and the box are those of the class defaults.
	MonsterDef& crab = set.headcrab;
	strncpy_s(crab.classname, "monster_headcrab", _TRUNCATE);
	strncpy_s(crab.relationClass, "headcrab", _TRUNCATE);
	crab.health = 10.0f;
	crab.walkSpeed = 70.0f;
	crab.runSpeed = 190.0f;
	crab.turnSpeed = 360.0f;
	crab.flinchChance = 0.0f;
	crab.corpseSeconds = 20.0f;
	crab.sense.eyeHeight = 14.0f;
	crab.sense.viewRange = 1024.0f;
	crab.sense.fieldOfView = 180.0f;
	crab.brain.aggression = 1.0f;
	crab.brain.attackRange = 280.0f;
	crab.brain.reactionSeconds = 0.1f;
	crab.attack.kind = AttackKind::Leap;
	crab.attack.damage = 10.0f;
	crab.attack.range = 40.0f;
	crab.attack.interval = 1.6f;
	crab.attack.delay = 0.3f;
	crab.attack.knockback = 80.0f;
	crab.attack.leapSpeed = 380.0f;
	crab.attack.recovery = 0.6f;

	// The zombie: slow and hard to kill, claws at whatever is within arm's reach
	MonsterDef& zombie = set.zombie;
	strncpy_s(zombie.classname, "monster_zombie", _TRUNCATE);
	strncpy_s(zombie.relationClass, "zombie", _TRUNCATE);
	zombie.health = 150.0f;
	zombie.walkSpeed = 40.0f;
	zombie.runSpeed = 60.0f;
	zombie.turnSpeed = 120.0f;
	zombie.flinchDamage = 40.0f;
	zombie.flinchChance = 0.1f;
	zombie.flinchInterval = 3.0f;
	zombie.sense.viewRange = 1024.0f;
	zombie.sense.fieldOfView = 120.0f;
	zombie.sense.hearingScale = 1.5f;
	zombie.brain.aggression = 0.9f;
	zombie.brain.attackRange = 64.0f;
	zombie.attack.kind = AttackKind::Melee;
	zombie.attack.damage = 20.0f;
	zombie.attack.range = 64.0f;
	zombie.attack.interval = 1.3f;
	zombie.attack.delay = 0.55f;
	zombie.attack.knockback = 150.0f;

	// The security guard: shoots a pistol by the weapon rules, follows when used and waits when used
	// again, takes cover when badly hurt. The map's "hostile" key turns it against the player.
	MonsterDef& guard = set.guard;
	strncpy_s(guard.classname, "monster_barney", _TRUNCATE);
	strncpy_s(guard.relationClass, "guard", _TRUNCATE);
	guard.health = 60.0f;
	guard.armed = true;
	guard.canBeUsed = true;
	guard.hostileKey = true;
	strncpy_s(guard.hostileClass, "guard_hostile", _TRUNCATE);
	guard.holsteredBody = 0;
	guard.drawnBody = 1;
	guard.speech = &set.guardSpeech;
	guard.brain.aggression = 0.7f;
	guard.brain.attackRange = 1000.0f;
	guard.brain.coverBelowHealth = 0.3f;
	guard.attack.kind = AttackKind::Hitscan;
	guard.attack.interval = 0.55f;
	guard.attack.spread = 0.03f;

	// The scientist: unarmed, runs from any enemy to a spot out of its sight, follows when used, cries out when hurt
	MonsterDef& scientist = set.scientist;
	strncpy_s(scientist.classname, "monster_scientist", _TRUNCATE);
	strncpy_s(scientist.relationClass, "scientist", _TRUNCATE);
	scientist.health = 40.0f;
	scientist.walkSpeed = 70.0f;
	scientist.runSpeed = 190.0f;
	scientist.canBeUsed = true;
	scientist.screamsWhenHurt = true;
	scientist.speech = &set.scientistSpeech;
	scientist.brain.aggression = 0.0f;
	scientist.brain.attackRange = 0.0f;
	scientist.brain.fleeOnSight = true;
	scientist.brain.forgetSeconds = 8.0f;
	scientist.brain.combatSeconds = 6.0f;
}
