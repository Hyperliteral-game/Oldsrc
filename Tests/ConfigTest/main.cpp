// Test for the config files (Game/Config.cpp, Game/GameConfig.cpp), compiled from the game's own
// sources: the line parser, the typed fields with their ranges, the key tables of the four files,
// the reload rule (defaults first, then the file), the shipped files against the compiled-in
// defaults, and a fuzz run over random and damaged text. No engine, window or game.
//
// Usage: ConfigTest [config folder]       checks the files in the folder too (default: skipped)
//        ConfigTest --write-defaults <folder>   writes the four files from the compiled-in defaults
// Exit code 0 = every check passed.

#include "../../Game/GameConfig.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;
	int g_checks = 0;

#define CHECK(cond) \
	do { ++g_checks; if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	// The messages one parse logged
	struct Messages
	{
		std::vector<std::string> lines;
	};

	void Collect(void* user, const char* message)
	{
		static_cast<Messages*>(user)->lines.push_back(message);
	}

	struct Collected
	{
		std::vector<std::string> entries; // "block/key=value"
	};

	const char* Accept(void* user, const char* block, const char* key, const char* value)
	{
		static_cast<Collected*>(user)->entries.push_back(std::string(block) + "/" + key + "=" + value);
		return nullptr;
	}

	const char* RejectUnlessGood(void*, const char*, const char* key, const char*)
	{
		return std::strcmp(key, "good") == 0 ? nullptr : "not wanted";
	}

	ConfigStats Parse(const std::string& text, ConfigEntryFn entry, void* entryUser, Messages* messages, const char* name = "test.cfg")
	{
		ConfigReader reader;
		reader.fileName = name;
		reader.entry = entry;
		reader.entryUser = entryUser;
		reader.log = messages ? Collect : nullptr;
		reader.logUser = messages;
		return Config_Parse(text.data(), text.size(), reader);
	}

	// The whole of a set of targets, owned here
	struct World
	{
		WeaponSet weapons;
		MonsterClassSet monsters;
		RelationTable relations;
		GameSettings game;

		World()
		{
			Reset();
		}
		GameConfigTargets Targets()
		{
			GameConfigTargets targets;
			targets.weapons = &weapons;
			targets.monsters = &monsters;
			targets.relations = &relations;
			targets.game = &game;
			return targets;
		}
		void Reset()
		{
			GameConfig_ResetToDefaults(Targets());
		}
		ConfigStats Apply(ConfigFile file, const std::string& text, Messages* messages = nullptr)
		{
			return GameConfig_Apply(file, text.data(), text.size(), Targets(), messages ? Collect : nullptr, messages);
		}
		std::string Dump(ConfigFile file)
		{
			std::string out;
			GameConfig_Dump(file, Targets(), out);
			return out;
		}
	};

	bool ReadFile(const std::string& path, std::string& out)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return false;
		out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		return true;
	}

	// ---- The line parser ----

	void TestParser()
	{
		Collected got;
		Messages log;
		ConfigStats stats = Parse("// header\n[weapon_a]\ndamage 12 // trailing\n\n  range\t64  \n[weapon_b]\nname \"two words\"\n", Accept, &got, &log);
		CHECK(stats.entries == 3 && stats.rejected == 0 && stats.blocks == 2);
		CHECK(got.entries.size() == 3);
		CHECK(got.entries[0] == "weapon_a/damage=12");
		CHECK(got.entries[1] == "weapon_a/range=64");
		CHECK(got.entries[2] == "weapon_b/name=two words");
		CHECK(log.lines.empty());

		// Line ends: CRLF, CR alone, no final newline, a byte order mark
		got.entries.clear();
		stats = Parse("\xEF\xBB\xBF[a]\r\nx 1\r\ny 2\rz 3", Accept, &got, nullptr);
		CHECK(stats.entries == 3 && got.entries.size() == 3 && got.entries[2] == "a/z=3");

		// A comment inside quotes is part of the value
		got.entries.clear();
		Parse("[a]\nurl \"http://x\" \nk v//c\n", Accept, &got, nullptr);
		CHECK(got.entries.size() == 2 && got.entries[0] == "a/url=http://x" && got.entries[1] == "a/k=v");

		// Bad lines are skipped, counted, and named with file and line number
		log.lines.clear();
		got.entries.clear();
		stats = Parse("[a]\nonlykey\n[unclosed\nfine 1\nbad\x01line 2\n[]\n", Accept, &got, &log, "weapons.cfg");
		CHECK(stats.entries == 1 && stats.rejected == 4 && got.entries.size() == 1);
		CHECK(log.lines.size() == 4);
		CHECK(log.lines.size() >= 1 && log.lines[0].find("weapons.cfg:2:") == 0 && log.lines[0].find("onlykey") != std::string::npos);
		CHECK(log.lines.size() >= 2 && log.lines[1].find("weapons.cfg:3:") == 0);

		// Too long: a line, a key, a block name, a value
		got.entries.clear();
		stats = Parse("[a]\n" + std::string(400, 'k') + " 1\n" + std::string(60, 'k') + " 1\n[" + std::string(60, 'b') + "]\nv " + std::string(250, 'x') + "\nok 1\n", Accept, &got, nullptr);
		CHECK(stats.entries == 1 && stats.rejected == 4 && got.entries.size() == 1 && got.entries[0] == "a/ok=1");

		// The entry function can refuse; it is counted and reported with its reason
		log.lines.clear();
		stats = Parse("[a]\ngood 1\nbad 2\n", RejectUnlessGood, nullptr, &log);
		CHECK(stats.entries == 1 && stats.rejected == 1 && log.lines.size() == 1 && log.lines[0].find("not wanted") != std::string::npos);

		// Nothing, or nothing useful
		CHECK(Parse("", Accept, &got, nullptr).lines == 0);
		stats = Config_Parse(nullptr, 0, ConfigReader());
		CHECK(stats.lines == 0);
		CHECK(Parse("\n\n// only comments\n", Accept, &got, nullptr).entries == 0);

		// A flood of problems is cut off after a few messages and the rest is summed up
		log.lines.clear();
		std::string flood = "[a]\n";
		for (int i = 0; i < 100; ++i)
			flood += "novalue\n";
		stats = Parse(flood, Accept, &got, &log);
		CHECK(stats.rejected == 100);
		CHECK(log.lines.size() == static_cast<size_t>(kConfigMaxLoggedProblems) + 1);
		CHECK(log.lines.back().find("more problems") != std::string::npos);
	}

	// ---- Fields ----

	void TestFields()
	{
		float f = 1.0f;
		double d = 1.0;
		int i = 1;
		bool b = false;
		char t[8] = "ab";
		AttackKind kind = AttackKind::None;
		const char* const names[] = { "none", "melee", "hitscan", "leap" };
		FieldSet set;
		CHECK(set.Float("f", &f, 0.0f, 10.0f));
		CHECK(set.Double("d", &d, -1.0, 1.0));
		CHECK(set.Int("i", &i, 0, 5));
		CHECK(set.Bool("b", &b));
		CHECK(set.Text("t", t, sizeof(t)));
		CHECK(set.Choice("kind", &kind, names, 4));
		CHECK(!set.Float("F", &f, 0.0f, 1.0f)); // the same key again, in another case
		CHECK(!set.Float("", &f, 0.0f, 1.0f));
		CHECK(set.Count() == 6 && set.Has("KIND"));

		CHECK(set.Set("f", "2.5") == nullptr && f == 2.5f);
		CHECK(set.Set("F", "7") == nullptr && f == 7.0f); // keys are not case sensitive
		CHECK(set.Set("f", "11") != nullptr && f == 7.0f); // out of range changes nothing
		CHECK(set.Set("f", "-0.1") != nullptr && f == 7.0f);
		CHECK(set.Set("f", "abc") != nullptr && set.Set("f", "1x") != nullptr && set.Set("f", "") != nullptr);
		CHECK(set.Set("f", "nan") != nullptr && set.Set("f", "inf") != nullptr && f == 7.0f);
		CHECK(set.Set("d", "-0.5") == nullptr && d == -0.5);
		CHECK(set.Set("i", "3") == nullptr && i == 3);
		CHECK(set.Set("i", "3.5") != nullptr && set.Set("i", "6") != nullptr && i == 3);
		CHECK(set.Set("b", "yes") == nullptr && b && set.Set("b", "0") == nullptr && !b && set.Set("b", "maybe") != nullptr);
		CHECK(set.Set("t", "short") == nullptr && std::strcmp(t, "short") == 0);
		CHECK(set.Set("t", "much too long") != nullptr && std::strcmp(t, "short") == 0);
		CHECK(set.Set("kind", "Leap") == nullptr && kind == AttackKind::Leap);
		CHECK(set.Set("kind", "bite") != nullptr && kind == AttackKind::Leap);
		CHECK(set.Set("nokey", "1") != nullptr);
		const char* why = set.Set("f", "99");
		CHECK(why && std::strstr(why, "range") != nullptr);
	}

	// ---- The four files ----

	void TestFiles()
	{
		World w;
		Messages log;
		// A weapon number, a monster number, a nested key, a game number, a relationship
		CHECK(w.Apply(ConfigFile::Weapons, "[weapon_9mmhandgun]\ndamage 30\nhit_group_head 5\nprimary_interval 0.2\n[weapon_crowbar]\nrange 80\n", &log).rejected == 0);
		CHECK(w.weapons.pistol.damage == 30.0f && w.weapons.pistol.hitGroupMultiplier[HITGROUP_HEAD] == 5.0f);
		CHECK(w.weapons.pistol.config.primaryInterval == 0.2 && w.weapons.crowbar.range == 80.0f);
		CHECK(w.weapons.pistol.hitGroupMultiplier[HITGROUP_CHEST] == 1.0f); // untouched keys keep their value

		CHECK(w.Apply(ConfigFile::Monsters, "[monster_zombie]\nhealth 99\nsense.view_range 777\nattack.kind melee\nbrain.flee_on_sight yes\n[monster_barney_pistol]\nspread 0.5\n", &log).rejected == 0);
		CHECK(w.monsters.zombie.health == 99.0f && w.monsters.zombie.sense.viewRange == 777.0f && w.monsters.zombie.brain.fleeOnSight);
		CHECK(MonsterClasses_GuardPistol().spread == 0.5f);

		CHECK(w.Apply(ConfigFile::Game, "[player]\nrestart_delay_seconds 1.5\nrestart_on_death 0\n[healthkit]\namount 25\n[noise]\ngunshot_radius 900\n", &log).rejected == 0);
		CHECK(w.game.restartDelaySeconds == 1.5f && !w.game.restartOnDeath && w.game.healthKitAmount == 25.0f && w.game.gunshotRadius == 900.0f);

		CHECK(w.Apply(ConfigFile::Relationships, "[zombie]\nplayer neutral\n[aitest]\nguard enemy hostile\n", &log).rejected == 0);
		CHECK(w.relations.Get("zombie", "player") == Relation::Neutral);
		CHECK(w.relations.Get("aitest", "guard") == Relation::Enemy && w.relations.TurnsHostile("aitest", "guard"));
		CHECK(w.relations.Get("headcrab", "player") == Relation::Enemy); // the rest of the defaults stay

		// Mistakes: each is rejected on its own, with a message naming the key, and the rest still applies
		log.lines.clear();
		log.lines.clear();
		const ConfigStats stats = w.Apply(ConfigFile::Weapons,
			"[weapon_9mmhandgun]\ndmage 5\ndamage 20\nclip_size 0\nspread notanumber\n[weapon_bazooka]\ndamage 1\nreload_time 99\n[weapon_9mmhandgun]\nrange 100\n", &log);
		if (stats.rejected != 5 || stats.entries != 2)
		{
			std::printf("  entries %d, rejected %d\n", stats.entries, stats.rejected);
			for (const std::string& line : log.lines)
				std::printf("  %s\n", line.c_str());
		}
		CHECK(stats.rejected == 5 && stats.entries == 2);
		CHECK(w.weapons.pistol.damage == 20.0f && w.weapons.pistol.range == 100.0f && w.weapons.pistol.config.clipSize == 17);
		CHECK(log.lines.size() == 5);
		CHECK(log.lines.size() == 5 && log.lines[0].find("dmage") != std::string::npos && log.lines[0].find("unknown key") != std::string::npos);
		CHECK(log.lines.size() == 5 && log.lines[3].find("unknown block") != std::string::npos);
		log.lines.clear();
		w.Apply(ConfigFile::Relationships, "player ally\n[guard]\nzombie friendly\nzombie enemy hostile extra\n", &log);
		CHECK(log.lines.size() == 3);

		// An entry before any block is refused for the field files
		log.lines.clear();
		CHECK(w.Apply(ConfigFile::Game, "amount 5\n", &log).rejected == 1 && log.lines.size() == 1);

		// Reload: defaults first, so a line taken out of the file puts the default back
		w.Reset();
		CHECK(w.weapons.pistol.damage == PistolSettings().damage && w.game.healthKitAmount == 15.0f && w.monsters.zombie.health == 150.0f);
		CHECK(w.relations.Get("zombie", "player") == Relation::Enemy);
		CHECK(MonsterClasses_GuardPistol().spread == 0.03f);
		w.Apply(ConfigFile::Weapons, "[weapon_9mmhandgun]\ndamage 31\n");
		CHECK(w.weapons.pistol.damage == 31.0f);
		w.Reset();
		w.Apply(ConfigFile::Weapons, "[weapon_9mmhandgun]\nrange 500\n");
		CHECK(w.weapons.pistol.damage == PistolSettings().damage && w.weapons.pistol.range == 500.0f);
		w.Reset();

		// Every block of every file builds, and has keys; tunable numbers are exposed for the panel
		int tunables = 0;
		for (int f = 0; f < kConfigFileCount; ++f)
		{
			const ConfigFile file = static_cast<ConfigFile>(f);
			CHECK(std::strstr(GameConfig_FileName(file), "config/") == GameConfig_FileName(file));
			for (int b = 0; b < GameConfig_BlockCount(file); ++b)
			{
				FieldSet fields;
				CHECK(GameConfig_BuildBlock(file, GameConfig_BlockName(file, b), w.Targets(), fields) && fields.Count() > 0);
				for (int i = 0; i < fields.Count(); ++i)
					tunables += fields.At(i).tunable ? 1 : 0;
			}
		}
		CHECK(tunables > 100);
		FieldSet none;
		CHECK(!GameConfig_BuildBlock(ConfigFile::Weapons, "nothing", w.Targets(), none));

		// The live objects are the ones a field points at (the panel's sliders write through these addresses)
		FieldSet pistol;
		CHECK(GameConfig_BuildBlock(ConfigFile::Weapons, "weapon_9mmhandgun", w.Targets(), pistol));
		for (int i = 0; i < pistol.Count(); ++i)
		{
			if (std::strcmp(pistol.At(i).key, "damage") == 0)
				CHECK(pistol.At(i).target == &w.weapons.pistol.damage);
		}
	}

	// The shipped files give exactly the compiled-in defaults, with no rejected line
	void TestShippedFiles(const std::string& folder)
	{
		World defaults;
		World loaded;
		for (int f = 0; f < kConfigFileCount; ++f)
		{
			const ConfigFile file = static_cast<ConfigFile>(f);
			std::string text;
			const std::string path = folder + "/" + (GameConfig_FileName(file) + std::strlen("config/"));
			const bool read = ReadFile(path, text);
			CHECK(read);
			if (!read)
				continue;
			Messages log;
			const ConfigStats stats = loaded.Apply(file, text, &log);
			CHECK(stats.rejected == 0 && stats.entries > 0);
			for (const std::string& line : log.lines)
				std::printf("  %s\n", line.c_str());
			CHECK(loaded.Dump(file) == defaults.Dump(file));
			// The shipped text is itself what Dump writes (comments aside, same keys in the same order)
			// (a checkout may have turned the line ends into CRLF)
			std::string unixText;
			for (char c : text)
			{
				if (c != '\r')
					unixText += c;
			}
			CHECK(unixText == defaults.Dump(file));
		}
	}

	// ---- Fuzz ----

	struct Random
	{
		unsigned long long state;
		unsigned Next()
		{
			state ^= state << 13;
			state ^= state >> 7;
			state ^= state << 17;
			return static_cast<unsigned>(state >> 16);
		}
	};

	// Whatever the text, every field stays inside its declared range and every text is terminated
	bool FieldsAreSane(World& w)
	{
		for (int f = 0; f < kConfigFileCount; ++f)
		{
			const ConfigFile file = static_cast<ConfigFile>(f);
			for (int b = 0; b < GameConfig_BlockCount(file); ++b)
			{
				FieldSet fields;
				if (!GameConfig_BuildBlock(file, GameConfig_BlockName(file, b), w.Targets(), fields))
					continue;
				for (int i = 0; i < fields.Count(); ++i)
				{
					const ConfigField& field = fields.At(i);
					switch (field.type)
					{
					case FieldType::Float:
					{
						const double v = *static_cast<const float*>(field.target);
						if (!std::isfinite(v) || v < field.minValue || v > field.maxValue)
							return false;
						break;
					}
					case FieldType::Double:
					{
						const double v = *static_cast<const double*>(field.target);
						if (!std::isfinite(v) || v < field.minValue || v > field.maxValue)
							return false;
						break;
					}
					case FieldType::Int:
					{
						const int v = *static_cast<const int*>(field.target);
						if (v < field.minValue || v > field.maxValue)
							return false;
						break;
					}
					case FieldType::Choice:
					{
						const int v = *static_cast<const int*>(field.target);
						if (v < 0 || v >= field.choiceCount)
							return false;
						break;
					}
					case FieldType::Text:
						if (std::memchr(field.target, '\0', field.textSize) == nullptr)
							return false;
						break;
					case FieldType::Bool:
						break;
					}
				}
			}
		}
		return true;
	}

	void TestFuzz(const std::vector<std::string>& seeds)
	{
		Random random{ 0x9E3779B97F4A7C15ull };
		World w;
		int sane = 0;
		const int rounds = 6000;
		for (int round = 0; round < rounds; ++round)
		{
			std::string text;
			const unsigned kind = random.Next() % 4;
			if (kind == 0 || seeds.empty())
			{
				// Random bytes, with plenty of the characters the format cares about
				const size_t length = random.Next() % 600;
				static const char kInteresting[] = "[]\"/ \t\r\n.0123456789-+eE_abc\x01";
				for (size_t i = 0; i < length; ++i)
					text += (random.Next() % 3 == 0) ? static_cast<char>(random.Next() & 0xFF) : kInteresting[random.Next() % (sizeof(kInteresting) - 1)];
			}
			else
			{
				// A real file, damaged: bytes changed, cut out, doubled, or the file cut short
				text = seeds[random.Next() % seeds.size()];
				const int edits = 1 + static_cast<int>(random.Next() % 12);
				for (int e = 0; e < edits && !text.empty(); ++e)
				{
					const size_t at = random.Next() % text.size();
					switch (random.Next() % 5)
					{
					case 0: text[at] = static_cast<char>(random.Next() & 0xFF); break;
					case 1: text.erase(at, 1 + random.Next() % 20); break;
					case 2: text.insert(at, text.substr(at, random.Next() % 40)); break;
					case 3: text.resize(at); break;
					default: text.insert(at, 1, "[]\"/-.\n\r"[random.Next() % 8]); break;
					}
				}
			}
			const ConfigFile file = static_cast<ConfigFile>(random.Next() % kConfigFileCount);
			Messages log;
			const ConfigStats stats = w.Apply(file, text, &log);
			if (stats.entries < 0 || stats.rejected < 0 || stats.lines < 0 || log.lines.size() > static_cast<size_t>(kConfigMaxLoggedProblems) + 1)
			{
				CHECK(false);
				return;
			}
			if (FieldsAreSane(w))
				++sane;
			else
			{
				CHECK(false);
				std::printf("  field out of range after round %d\n", round);
				return;
			}
			if (round % 500 == 499)
				w.Reset();
		}
		CHECK(sane == rounds);
		// And the parser alone on a long block of noise
		std::string noise;
		for (int i = 0; i < 200000; ++i)
			noise += static_cast<char>(random.Next() & 0xFF);
		Collected got;
		Parse(noise, Accept, &got, nullptr);
		CHECK(true);
	}
}

int main(int argc, char** argv)
{
	if (argc >= 3 && std::strcmp(argv[1], "--write-defaults") == 0)
	{
		World defaults;
		for (int f = 0; f < kConfigFileCount; ++f)
		{
			const ConfigFile file = static_cast<ConfigFile>(f);
			const std::string path = std::string(argv[2]) + "/" + (GameConfig_FileName(file) + std::strlen("config/"));
			std::ofstream out(path, std::ios::binary);
			if (!out)
			{
				std::printf("cannot write %s\n", path.c_str());
				return 1;
			}
			out << defaults.Dump(file);
			std::printf("wrote %s\n", path.c_str());
		}
		return 0;
	}

	TestParser();
	TestFields();
	TestFiles();
	std::vector<std::string> seeds;
	if (argc >= 2)
	{
		TestShippedFiles(argv[1]);
		for (int f = 0; f < kConfigFileCount; ++f)
		{
			std::string text;
			const std::string path = std::string(argv[1]) + "/" + (GameConfig_FileName(static_cast<ConfigFile>(f)) + std::strlen("config/"));
			if (ReadFile(path, text))
				seeds.push_back(text);
		}
	}
	TestFuzz(seeds);
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
