#include "GameConfig.h"

#include <cstdio>
#include <cstring>
#include <cctype>

namespace
{
	const char* const kFileNames[kConfigFileCount] = {
		"config/weapons.cfg",
		"config/monsters.cfg",
		"config/relationships.cfg",
		"config/game.cfg",
	};

	const char* const kWeaponBlocks[] = { "weapon_crowbar", "weapon_9mmhandgun" };
	const char* const kMonsterBlocks[] = { "monster_aitest", "monster_headcrab", "monster_zombie", "monster_barney", "monster_barney_pistol", "monster_scientist" };
	const char* const kGameBlocks[] = { "player", "healthkit", "noise" };
	const char* const kAttackKindNames[] = { "none", "melee", "hitscan", "leap" };
	const char* const kRelationNames[] = { "ally", "neutral", "enemy" };

	const char* const kHitGroupKeys[HITGROUP_COUNT] = {
		"hit_group_generic", "hit_group_head", "hit_group_chest", "hit_group_stomach",
		"hit_group_left_arm", "hit_group_right_arm", "hit_group_left_leg", "hit_group_right_leg",
	};

	bool EqualNoCase(const char* a, const char* b)
	{
		for (; *a && *b; ++a, ++b)
		{
			if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
				return false;
		}
		return *a == *b;
	}

	void BindWeaponConfig(FieldSet& f, WeaponConfig& c, bool ammo)
	{
		f.Double("draw_time", &c.drawTime, 0.0, 10.0);
		f.Double("holster_time", &c.holsterTime, 0.0, 10.0);
		f.Double("primary_interval", &c.primaryInterval, 0.02, 10.0);
		if (!ammo)
			return;
		f.Int("clip_size", &c.clipSize, 1, 200);
		f.Int("reserve_max", &c.reserveMax, 0, 999);
		f.Double("reload_time", &c.reloadTime, 0.0, 20.0);
		f.Double("secondary_interval", &c.secondaryInterval, 0.0, 10.0); // 0 takes the secondary attack away
		f.Int("primary_cost", &c.primaryCost, 1, 20);
		f.Int("secondary_cost", &c.secondaryCost, 1, 20);
		f.Double("empty_click_interval", &c.emptyClickInterval, 0.05, 10.0);
	}

	void BindHitGroups(FieldSet& f, float (&multiplier)[8])
	{
		for (int i = 0; i < HITGROUP_COUNT; ++i)
			f.Float(kHitGroupKeys[i], &multiplier[i], 0.0f, 50.0f);
	}

	void BindCrowbar(FieldSet& f, CrowbarSettings& s)
	{
		BindWeaponConfig(f, s.config, false);
		f.Float("damage", &s.damage, 0.0f, 1000.0f);
		f.Float("range", &s.range, 1.0f, 512.0f);
		f.Float("knockback", &s.knockback, 0.0f, 5000.0f);
		BindHitGroups(f, s.hitGroupMultiplier);
	}

	void BindPistol(FieldSet& f, PistolSettings& s)
	{
		BindWeaponConfig(f, s.config, true);
		f.Float("damage", &s.damage, 0.0f, 1000.0f);
		f.Float("secondary_damage", &s.secondaryDamage, 0.0f, 1000.0f);
		f.Float("spread", &s.spread, 0.0f, 1.0f);
		f.Float("secondary_spread", &s.secondarySpread, 0.0f, 1.0f);
		f.Float("range", &s.range, 64.0f, 32768.0f);
		f.Float("knockback", &s.knockback, 0.0f, 5000.0f);
		f.Int("ammo_per_pickup", &s.ammoPerPickup, 1, 200);
		BindHitGroups(f, s.hitGroupMultiplier);
	}

	void BindMonster(FieldSet& f, MonsterDef& d)
	{
		f.Text("model", d.model, sizeof(d.model));
		f.Text("relation_class", d.relationClass, sizeof(d.relationClass));
		f.Float("health", &d.health, 1.0f, 10000.0f);
		f.Float("walk_speed", &d.walkSpeed, 0.0f, 1000.0f);
		f.Float("run_speed", &d.runSpeed, 0.0f, 1000.0f);
		f.Float("turn_speed", &d.turnSpeed, 1.0f, 3600.0f);
		f.Float("flinch_damage", &d.flinchDamage, 0.0f, 1000.0f);
		f.Float("flinch_interval", &d.flinchInterval, 0.0f, 60.0f);
		f.Float("flinch_chance", &d.flinchChance, 0.0f, 1.0f);
		f.Float("corpse_seconds", &d.corpseSeconds, 0.0f, 3600.0f); // 0: until the map ends
		f.Bool("can_be_used", &d.canBeUsed);
		f.Bool("screams_when_hurt", &d.screamsWhenHurt);

		f.Float("sense.eye_height", &d.sense.eyeHeight, 0.0f, 200.0f);
		f.Float("sense.view_range", &d.sense.viewRange, 0.0f, 16384.0f);
		f.Float("sense.field_of_view", &d.sense.fieldOfView, 1.0f, 360.0f);
		f.Float("sense.hearing_scale", &d.sense.hearingScale, 0.0f, 20.0f);
		f.Float("sense.occluded_hearing", &d.sense.occludedHearing, 0.0f, 1.0f);

		f.Float("brain.aggression", &d.brain.aggression, 0.0f, 1.0f);
		f.Float("brain.flee_below_health", &d.brain.fleeBelowHealth, 0.0f, 1.0f);
		f.Bool("brain.flee_on_sight", &d.brain.fleeOnSight);
		f.Float("brain.cover_below_health", &d.brain.coverBelowHealth, 0.0f, 1.0f);
		f.Float("brain.follow_near", &d.brain.followNear, 0.0f, 2000.0f);
		f.Float("brain.follow_far", &d.brain.followFar, 0.0f, 4000.0f);
		f.Float("brain.attack_range", &d.brain.attackRange, 0.0f, 16384.0f);
		f.Float("brain.combat_seconds", &d.brain.combatSeconds, 0.0f, 600.0f);
		f.Float("brain.alert_seconds", &d.brain.alertSeconds, 0.0f, 600.0f);
		f.Float("brain.forget_seconds", &d.brain.forgetSeconds, 0.0f, 3600.0f);
		f.Float("brain.investigate_seconds", &d.brain.investigateSeconds, 0.0f, 600.0f);
		f.Float("brain.reaction_seconds", &d.brain.reactionSeconds, 0.0f, 10.0f);
		f.Float("brain.switch_bonus", &d.brain.switchBonus, 0.0f, 1.0f);

		f.Choice("attack.kind", &d.attack.kind, kAttackKindNames, 4);
		f.Float("attack.damage", &d.attack.damage, 0.0f, 1000.0f);
		f.Float("attack.range", &d.attack.range, 0.0f, 16384.0f);
		f.Float("attack.interval", &d.attack.interval, 0.05f, 60.0f);
		f.Float("attack.delay", &d.attack.delay, 0.0f, 10.0f);
		f.Float("attack.knockback", &d.attack.knockback, 0.0f, 5000.0f);
		f.Float("attack.spread", &d.attack.spread, 0.0f, 1.0f);
		f.Float("attack.leap_speed", &d.attack.leapSpeed, 0.0f, 2000.0f);
		f.Float("attack.recovery", &d.attack.recovery, 0.0f, 10.0f);
	}

	bool BuildBlock(ConfigFile file, const char* block, const GameConfigTargets& t, FieldSet& out)
	{
		out.Clear();
		if (!block)
			return false;
		switch (file)
		{
		case ConfigFile::Weapons:
			if (!t.weapons)
				return false;
			if (EqualNoCase(block, kWeaponBlocks[0]))
				BindCrowbar(out, t.weapons->crowbar);
			else if (EqualNoCase(block, kWeaponBlocks[1]))
				BindPistol(out, t.weapons->pistol);
			else
				return false;
			return true;
		case ConfigFile::Monsters:
		{
			if (!t.monsters)
				return false;
			MonsterClassSet& m = *t.monsters;
			if (EqualNoCase(block, kMonsterBlocks[0]))
				BindMonster(out, m.aitest);
			else if (EqualNoCase(block, kMonsterBlocks[1]))
				BindMonster(out, m.headcrab);
			else if (EqualNoCase(block, kMonsterBlocks[2]))
				BindMonster(out, m.zombie);
			else if (EqualNoCase(block, kMonsterBlocks[3]))
				BindMonster(out, m.guard);
			else if (EqualNoCase(block, kMonsterBlocks[4]))
				BindPistol(out, MonsterClasses_GuardPistolForEdit());
			else if (EqualNoCase(block, kMonsterBlocks[5]))
				BindMonster(out, m.scientist);
			else
				return false;
			return true;
		}
		case ConfigFile::Game:
		{
			if (!t.game)
				return false;
			GameSettings& g = *t.game;
			if (EqualNoCase(block, kGameBlocks[0]))
			{
				out.Float("max_health", &g.maxHealth, 1.0f, 1000.0f);
				out.Bool("restart_on_death", &g.restartOnDeath);
				out.Float("restart_delay_seconds", &g.restartDelaySeconds, 0.0f, 60.0f);
			}
			else if (EqualNoCase(block, kGameBlocks[1]))
				out.Float("amount", &g.healthKitAmount, 0.0f, 1000.0f);
			else if (EqualNoCase(block, kGameBlocks[2]))
			{
				out.Float("footstep_radius", &g.footstepRadius, 0.0f, 20000.0f);
				out.Float("gunshot_radius", &g.gunshotRadius, 0.0f, 20000.0f);
				out.Float("combat_radius", &g.combatRadius, 0.0f, 20000.0f);
				out.Float("explosion_radius", &g.explosionRadius, 0.0f, 20000.0f);
				out.Float("crowbar_swing_radius", &g.crowbarSwingRadius, 0.0f, 20000.0f);
				out.Float("footstep_min_speed", &g.footstepMinSpeed, 0.0f, 1000.0f);
				out.Float("footstep_full_speed", &g.footstepFullSpeed, 1.0f, 1000.0f);
				out.Float("footstep_interval", &g.footstepInterval, 0.05f, 5.0f);
			}
			else
				return false;
			return true;
		}
		case ConfigFile::Relationships:
		default:
			return false;
		}
	}

	// One file being applied: the block in effect and its keys, built when the block changes
	struct ApplyState
	{
		ConfigFile file;
		const GameConfigTargets* targets;
		char block[kConfigMaxName] = {};
		bool blockKnown = false;
		FieldSet fields;
		bool haveBlock = false;
	};

	// Relationship line: "<to class> <ally|neutral|enemy> [hostile]" inside a [from class] block
	const char* ApplyRelation(const ApplyState& s, const char* to, const char* value)
	{
		if (!s.targets->relations)
			return "no relationship table";
		if (s.block[0] == '\0')
			return "a rule needs a [class] block first";
		// At most two words: the relation, then "hostile"
		char word[32] = {};
		char extra[32] = {};
		int n = 0;
		for (const char* p = value; *p && n < 3;)
		{
			while (*p == ' ' || *p == '\t')
				++p;
			const char* start = p;
			while (*p && *p != ' ' && *p != '\t')
				++p;
			const size_t length = static_cast<size_t>(p - start);
			if (length == 0)
				break;
			if (n == 2 || length >= sizeof(word))
				return "expected ally, neutral or enemy, and at most the word hostile after it";
			std::memcpy(n == 0 ? word : extra, start, length);
			++n;
		}
		if (n < 1)
			return "expected ally, neutral or enemy";
		Relation relation = Relation::Neutral;
		bool found = false;
		for (int i = 0; i < 3; ++i)
		{
			if (EqualNoCase(word, kRelationNames[i]))
			{
				relation = static_cast<Relation>(i);
				found = true;
			}
		}
		if (!found)
			return "expected ally, neutral or enemy";
		bool hostile = false;
		if (n == 2)
		{
			if (!EqualNoCase(extra, "hostile"))
				return "the only word allowed after the relation is hostile";
			hostile = true;
		}
		if (!s.targets->relations->Set(s.block, to, relation, hostile))
			return "the rule table is full, or a class name is empty or too long";
		return nullptr;
	}

	const char* ApplyEntry(void* user, const char* block, const char* key, const char* value)
	{
		ApplyState& s = *static_cast<ApplyState*>(user);
		if (std::strcmp(block, s.block) != 0 || !s.haveBlock)
		{
			std::snprintf(s.block, sizeof(s.block), "%s", block);
			s.haveBlock = true;
			s.blockKnown = s.file == ConfigFile::Relationships ? block[0] != '\0' : BuildBlock(s.file, block, *s.targets, s.fields);
		}
		if (s.file == ConfigFile::Relationships)
			return ApplyRelation(s, key, value);
		if (!s.blockKnown)
			return block[0] == '\0' ? "entry outside any [block]" : "unknown block";
		return s.fields.Set(key, value);
	}
}

const char* GameConfig_FileName(ConfigFile file)
{
	const int index = static_cast<int>(file);
	return index >= 0 && index < kConfigFileCount ? kFileNames[index] : "";
}

void GameConfig_ResetToDefaults(const GameConfigTargets& t)
{
	if (t.weapons)
		*t.weapons = WeaponSet();
	if (t.game)
		*t.game = GameSettings();
	if (t.monsters)
		MonsterClasses_Fill(*t.monsters);
	if (t.relations)
		Relations_SetDefaults(*t.relations);
}

ConfigStats GameConfig_Apply(ConfigFile file, const char* text, size_t size, const GameConfigTargets& targets, ConfigLogFn log, void* logUser)
{
	ApplyState state;
	state.file = file;
	state.targets = &targets;
	ConfigReader reader;
	reader.fileName = GameConfig_FileName(file);
	reader.entry = ApplyEntry;
	reader.entryUser = &state;
	reader.log = log;
	reader.logUser = logUser;
	return Config_Parse(text, size, reader);
}

int GameConfig_BlockCount(ConfigFile file)
{
	switch (file)
	{
	case ConfigFile::Weapons: return static_cast<int>(sizeof(kWeaponBlocks) / sizeof(kWeaponBlocks[0]));
	case ConfigFile::Monsters: return static_cast<int>(sizeof(kMonsterBlocks) / sizeof(kMonsterBlocks[0]));
	case ConfigFile::Game: return static_cast<int>(sizeof(kGameBlocks) / sizeof(kGameBlocks[0]));
	default: return 0;
	}
}

const char* GameConfig_BlockName(ConfigFile file, int index)
{
	if (index < 0 || index >= GameConfig_BlockCount(file))
		return "";
	switch (file)
	{
	case ConfigFile::Weapons: return kWeaponBlocks[index];
	case ConfigFile::Monsters: return kMonsterBlocks[index];
	case ConfigFile::Game: return kGameBlocks[index];
	default: return "";
	}
}

bool GameConfig_BuildBlock(ConfigFile file, const char* block, const GameConfigTargets& targets, FieldSet& out)
{
	return BuildBlock(file, block, targets, out);
}

void GameConfig_FormatValue(const ConfigField& field, char* out, size_t size)
{
	switch (field.type)
	{
	case FieldType::Float: std::snprintf(out, size, "%g", static_cast<double>(*static_cast<const float*>(field.target))); break;
	case FieldType::Double: std::snprintf(out, size, "%g", *static_cast<const double*>(field.target)); break;
	case FieldType::Int: std::snprintf(out, size, "%d", *static_cast<const int*>(field.target)); break;
	case FieldType::Bool: std::snprintf(out, size, "%d", *static_cast<const bool*>(field.target) ? 1 : 0); break;
	case FieldType::Text: std::snprintf(out, size, "%s", static_cast<const char*>(field.target)); break;
	case FieldType::Choice:
	{
		const int value = *static_cast<const int*>(field.target);
		std::snprintf(out, size, "%s", value >= 0 && value < field.choiceCount ? field.choices[value] : "?");
		break;
	}
	}
}

namespace
{
	const char* const kHeaders[kConfigFileCount] = {
		"// Weapon numbers. Times are in seconds, distances in world units, spread is half the width of\n"
		"// the cone a shot can land in (as a tangent). hit_group_* multiply the damage by where the\n"
		"// shot landed. A key left out keeps its built-in value. Reload with the reload_config command.\n",
		"// Monster numbers, one block per class. Speeds are units per second, ranges in world units,\n"
		"// times in seconds; sense.* is what the monster notices, brain.* how it decides, attack.* what it\n"
		"// does to its enemy. attack.kind is none, melee, hitscan or leap. A key left out keeps its\n"
		"// built-in value. Reload with the reload_config command.\n",
		"// Who likes whom. [class] opens the block of the class that has the opinion; each line is\n"
		"// <other class> <ally|neutral|enemy> [hostile]. \"*\" stands for every other class. With the word\n"
		"// hostile, an attack by that class on this one makes the attacker an enemy of that monster only.\n"
		"// Rules here replace the built-in rule for the same pair; the rest stay.\n",
		"// Numbers that belong to no weapon or monster. [noise] radii are how far each kind of noise is\n"
		"// heard by monsters that are against its maker, in world units.\n",
	};
}

void GameConfig_Dump(ConfigFile file, const GameConfigTargets& targets, std::string& out)
{
	out = kHeaders[static_cast<int>(file)];
	if (file == ConfigFile::Relationships)
	{
		if (!targets.relations)
			return;
		const RelationTable& table = *targets.relations;
		for (int pass = 0; pass < table.RuleCount(); ++pass)
		{
			// Rules of one class together, in the order the first rule of each class appeared
			const RelationRule& first = table.RuleAt(pass);
			bool seen = false;
			for (int before = 0; before < pass; ++before)
				seen = seen || std::strcmp(table.RuleAt(before).from, first.from) == 0;
			if (seen)
				continue;
			out += "\n[";
			out += first.from;
			out += "]\n";
			for (int i = 0; i < table.RuleCount(); ++i)
			{
				const RelationRule& rule = table.RuleAt(i);
				if (std::strcmp(rule.from, first.from) != 0)
					continue;
				out += rule.to;
				out += ' ';
				out += kRelationNames[static_cast<int>(rule.relation)];
				if (rule.turnsHostile)
					out += " hostile";
				out += '\n';
			}
		}
		return;
	}
	for (int b = 0; b < GameConfig_BlockCount(file); ++b)
	{
		FieldSet fields;
		const char* name = GameConfig_BlockName(file, b);
		if (!BuildBlock(file, name, targets, fields))
			continue;
		out += "\n[";
		out += name;
		out += "]\n";
		for (int i = 0; i < fields.Count(); ++i)
		{
			char value[kConfigMaxValue];
			GameConfig_FormatValue(fields.At(i), value, sizeof(value));
			// An empty text is the same as the key missing, and a line cannot hold a key alone
			if (fields.At(i).type == FieldType::Text && value[0] == '\0')
				continue;
			out += fields.At(i).key;
			out += ' ';
			out += value;
			out += '\n';
		}
	}
}
