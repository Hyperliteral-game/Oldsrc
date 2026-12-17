// The built-in class defaults: for each Half-Life class whose game code picks its own model in
// Spawn(), the model it sets (SET_MODEL), the box (UTIL_SetSize) and how it is placed and
// animated. Maps leave these keys out because the game fills them in, so without this table a
// monster_scientist would have no model at all. Only paths are listed; no game file ships with
// the engine. To support another class, add a row.

#include "EntityDefaults.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <string>

namespace
{
	struct Box
	{
		float mins[3];
		float maxs[3];
	};

	// The boxes Half-Life's classes use
	constexpr Box kHumanHull = { { -16, -16, 0 }, { 16, 16, 72 } }; // VEC_HUMAN_HULL_MIN/MAX
	constexpr Box kHull = { { -16, -16, -36 }, { 16, 16, 36 } }; // VEC_HULL_MIN/MAX, around the origin
	constexpr Box kLargeHull = { { -32, -32, 0 }, { 32, 32, 64 } };
	constexpr Box kCrabHull = { { -12, -12, 0 }, { 12, 12, 24 } };
	constexpr Box kHoundeyeHull = { { -16, -16, 0 }, { 16, 16, 36 } };
	constexpr Box kSittingHull = { { -14, -14, 0 }, { 14, 14, 36 } };
	constexpr Box kBugHull = { { -1, -1, 0 }, { 1, 1, 2 } };
	constexpr Box kSnarkHull = { { -4, -4, 0 }, { 4, 4, 8 } };
	constexpr Box kIchthyosaurHull = { { -32, -32, -32 }, { 32, 32, 32 } };
	constexpr Box kApacheHull = { { -32, -32, -64 }, { 32, 32, 0 } };
	constexpr Box kOspreyHull = { { -400, -400, -100 }, { 400, 400, 32 } };
	constexpr Box kBarnacleHull = { { -16, -16, -32 }, { 16, 16, 0 } };
	constexpr Box kItemHull = { { -16, -16, 0 }, { 16, 16, 16 } }; // CItem and CBasePlayerAmmo
	constexpr Box kAirtankHull = { { -16, -16, 0 }, { 16, 16, 36 } };
	constexpr Box kTripmineHull = { { -8, -8, -8 }, { 8, 8, 8 } };
	constexpr Box kPlantLightHull = { { -80, -80, 0 }, { 80, 80, 32 } };
	constexpr Box kHairHull = { { -4, -4, 0 }, { 4, 4, 32 } };
	constexpr Box kTreeHull = { { -30, -30, 0 }, { 30, 30, 188 } };

	constexpr u32 kMonster = ENTITY_DEFAULTS_MONSTER;
	constexpr u32 kFloating = ENTITY_DEFAULTS_MONSTER | ENTITY_DEFAULTS_NO_DROP;
	constexpr u32 kItem = ENTITY_DEFAULTS_FROZEN;
	constexpr u32 kFloatingItem = ENTITY_DEFAULTS_NO_DROP | ENTITY_DEFAULTS_FROZEN;
	constexpr u32 kCorpse = ENTITY_DEFAULTS_MONSTER | ENTITY_DEFAULTS_FROZEN;
	// Xen's plants: animated in place, not monsters
	constexpr u32 kPlant = ENTITY_DEFAULTS_NO_DROP;

	// The scientist's four heads (NUM_SCIENTIST_HEADS); "body" -1 picks one at random
	constexpr int kScientistHeads = 4;
	constexpr u32 kScientist = kMonster | ENTITY_DEFAULTS_SCIENTIST_SKIN;

	struct BuiltIn
	{
		const char* classname;
		const char* model; // nullptr: the map's "model" key
		u32 flags;
		const Box* box = nullptr; // nullptr: no box (weapons fall as a point, CBasePlayerItem::FallInit)
		int randomBodies = 0;
		const char* sequenceNames = nullptr; // see EntityClassDefaults::sequenceNames
		int body = -1;
		int sequence = -1;
	};

	const BuiltIn kBuiltIn[] = {
		// ---- Monsters ----
		{ "monster_alien_controller", "models/controller.mdl", kFloating, &kLargeHull },
		{ "monster_alien_grunt", "models/agrunt.mdl", kMonster, &kLargeHull },
		{ "monster_alien_slave", "models/islave.mdl", kMonster, &kHumanHull },
		{ "monster_vortigaunt", "models/islave.mdl", kMonster, &kHumanHull },
		{ "monster_apache", "models/apache.mdl", kFloating, &kApacheHull },
		{ "monster_babycrab", "models/baby_headcrab.mdl", kMonster, &kCrabHull },
		{ "monster_barnacle", "models/barnacle.mdl", kFloating, &kBarnacleHull }, // hangs from the ceiling
		{ "monster_barney", "models/barney.mdl", kMonster, &kHumanHull },
		{ "monster_bigmomma", "models/big_mom.mdl", kMonster, &kLargeHull },
		{ "monster_bloater", "models/floater.mdl", kFloating },
		{ "monster_bullchicken", "models/bullsquid.mdl", kMonster, &kLargeHull },
		{ "monster_cockroach", "models/roach.mdl", kMonster, &kBugHull },
		{ "monster_flyer", "models/boid.mdl", kFloating },
		{ "monster_gargantua", "models/garg.mdl", kMonster, &kLargeHull },
		{ "monster_babygarg", "models/babygarg.mdl", kMonster, &kLargeHull },
		{ "monster_gman", "models/gman.mdl", kMonster, &kHumanHull },
		{ "monster_headcrab", "models/headcrab.mdl", kMonster, &kCrabHull },
		{ "monster_houndeye", "models/houndeye.mdl", kMonster, &kHoundeyeHull },
		{ "monster_human_assassin", "models/hassassin.mdl", kMonster, &kHumanHull },
		{ "monster_human_grunt", "models/hgrunt.mdl", kMonster, &kHumanHull },
		{ "monster_ichthyosaur", "models/icky.mdl", kFloating, &kIchthyosaurHull },
		{ "monster_leech", "models/leech.mdl", kFloating, &kBugHull },
		{ "monster_miniturret", "models/miniturret.mdl", kFloating },
		{ "monster_nihilanth", "models/nihilanth.mdl", kFloating },
		{ "monster_osprey", "models/osprey.mdl", kFloating, &kOspreyHull },
		{ "monster_rat", "models/bigrat.mdl", kMonster },
		{ "monster_scientist", "models/scientist.mdl", kScientist, &kHumanHull, kScientistHeads },
		{ "monster_sentry", "models/sentry.mdl", kFloating },
		{ "monster_sitting_scientist", "models/scientist.mdl", kScientist, &kSittingHull, kScientistHeads, "sitlookleft+4" },
		{ "monster_snark", "models/w_squeak.mdl", kMonster, &kSnarkHull },
		{ "monster_tentacle", "models/tentacle2.mdl", kFloating, &kLargeHull },
		{ "monster_turret", "models/turret.mdl", kFloating },
		{ "monster_zombie", "models/zombie.mdl", kMonster, &kHumanHull },
		// Models chosen by the mapper: monster_generic acts as a monster with an idle,
		// monster_furniture only plays its first sequence. monster_generic's box depends on that
		// model (kModelBoxes).
		{ "monster_generic", nullptr, kMonster, &kHull },
		{ "monster_furniture", nullptr, kMonster, nullptr, 0, nullptr, -1, 0 },
		// Corpses: the "pose" key picks the sequence, in the order of the game's m_szPoses
		{ "monster_scientist_dead", "models/scientist.mdl", kCorpse | ENTITY_DEFAULTS_SCIENTIST_SKIN, nullptr, kScientistHeads,
			"lying_on_back,lying_on_stomach,dead_sitting,dead_hang,dead_table1,dead_table2,dead_table3" },
		{ "monster_barney_dead", "models/barney.mdl", kCorpse, nullptr, 0, "lying_on_back,lying_on_side,lying_on_stomach" },
		{ "monster_hgrunt_dead", "models/hgrunt.mdl", kCorpse, nullptr, 0, "deadstomach,deadside,deadsitting" },
		// The HEV corpse always wears the player model's body 1, whatever the map says
		{ "monster_hevsuit_dead", "models/player.mdl", kCorpse, nullptr, 0, "deadback,deadsitting,deadstomach,deadtable", 1 },
		// A tripmine already on a wall: the view model's body 3, sequence TRIPMINE_WORLD, where it was put
		{ "monster_tripmine", "models/v_tripmine.mdl", kFloatingItem, &kTripmineHull, 0, nullptr, 3, 7 },

		// ---- Xen ----
		{ "xen_plantlight", "models/light.mdl", kPlant, &kPlantLightHull },
		{ "xen_hair", "models/hair.mdl", kPlant, &kHairHull },
		{ "xen_tree", "models/tree.mdl", kFloating, &kTreeHull }, // idles by activity like a monster
		{ "xen_spore_small", "models/fungus(small).mdl", kPlant },
		{ "xen_spore_medium", "models/fungus.mdl", kPlant },
		{ "xen_spore_large", "models/fungus(large).mdl", kPlant },

		// ---- Weapons: the world model, falling as a point, not animated ----
		{ "weapon_crowbar", "models/w_crowbar.mdl", kItem },
		{ "weapon_9mmhandgun", "models/w_9mmhandgun.mdl", kItem },
		{ "weapon_glock", "models/w_9mmhandgun.mdl", kItem },
		{ "weapon_357", "models/w_357.mdl", kItem },
		{ "weapon_python", "models/w_357.mdl", kItem },
		{ "weapon_9mmAR", "models/w_9mmAR.mdl", kItem },
		{ "weapon_mp5", "models/w_9mmAR.mdl", kItem },
		{ "weapon_shotgun", "models/w_shotgun.mdl", kItem },
		{ "weapon_crossbow", "models/w_crossbow.mdl", kItem },
		{ "weapon_rpg", "models/w_rpg.mdl", kItem },
		{ "weapon_gauss", "models/w_gauss.mdl", kItem },
		{ "weapon_egon", "models/w_egon.mdl", kItem },
		{ "weapon_hornetgun", "models/w_hgun.mdl", kItem },
		{ "weapon_handgrenade", "models/w_grenade.mdl", kItem },
		{ "weapon_satchel", "models/w_satchel.mdl", kItem },
		// The tripmine lies on the floor as its view model's body 3, sequence TRIPMINE_GROUND
		{ "weapon_tripmine", "models/v_tripmine.mdl", kItem, nullptr, 0, nullptr, 3, 8 },
		{ "weapon_snark", "models/w_sqknest.mdl", kItem },
		{ "weaponbox", "models/w_weaponbox.mdl", kItem },

		// ---- Ammunition ----
		{ "ammo_9mmclip", "models/w_9mmclip.mdl", kItem, &kItemHull },
		{ "ammo_glockclip", "models/w_9mmclip.mdl", kItem, &kItemHull },
		{ "ammo_9mmAR", "models/w_9mmARclip.mdl", kItem, &kItemHull },
		{ "ammo_mp5clip", "models/w_9mmARclip.mdl", kItem, &kItemHull },
		{ "ammo_9mmbox", "models/w_chainammo.mdl", kItem, &kItemHull },
		{ "ammo_ARgrenades", "models/w_ARgrenade.mdl", kItem, &kItemHull },
		{ "ammo_mp5grenades", "models/w_ARgrenade.mdl", kItem, &kItemHull },
		{ "ammo_buckshot", "models/w_shotbox.mdl", kItem, &kItemHull },
		{ "ammo_357", "models/w_357ammobox.mdl", kItem, &kItemHull },
		{ "ammo_crossbow", "models/w_crossbow_clip.mdl", kItem, &kItemHull },
		{ "ammo_rpgclip", "models/w_rpgammo.mdl", kItem, &kItemHull },
		{ "ammo_gaussclip", "models/w_gaussammo.mdl", kItem, &kItemHull },
		{ "ammo_egonclip", "models/w_chainammo.mdl", kItem, &kItemHull },

		// ---- Items ----
		{ "item_healthkit", "models/w_medkit.mdl", kItem, &kItemHull },
		{ "item_battery", "models/w_battery.mdl", kItem, &kItemHull },
		{ "item_suit", "models/w_suit.mdl", kItem, &kItemHull },
		{ "item_longjump", "models/w_longjump.mdl", kItem, &kItemHull },
		{ "item_security", "models/w_security.mdl", kItem, &kItemHull },
		{ "item_antidote", "models/w_antidote.mdl", kItem, &kItemHull },
		// Flies (MOVETYPE_FLY) where the mapper put it, on a wall or under water
		{ "item_airtank", "models/w_oxygen.mdl", kFloatingItem, &kAirtankHull },
		{ "item_sodacan", "models/can.mdl", kItem },
	};

	// A box that replaces a built-in row's for one model the map gives: CGenericMonster uses the
	// human hull for models/player.mdl only, VEC_HULL for every other model
	struct ModelBox
	{
		const char* classname;
		const char* model;
		const Box* box;
	};

	const ModelBox kModelBoxes[] = {
		{ "monster_generic", "models/player.mdl", &kHumanHull },
	};

	std::string ToLower(const char* text)
	{
		std::string lower = text ? text : "";
		for (char& c : lower)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return lower;
	}

	void CopyText(const char* text, char* out, size_t size)
	{
		const size_t length = text ? (std::min)(std::strlen(text), size - 1) : 0;
		if (length > 0)
		{
			std::memcpy(out, text, length);
		}
		out[length] = '\0';
	}

	EntityClassDefaults Convert(const BuiltIn& row)
	{
		EntityClassDefaults defaults = {};
		CopyText(row.model, defaults.model, sizeof(defaults.model));
		defaults.flags = row.flags;
		if (row.box)
		{
			defaults.flags |= ENTITY_DEFAULTS_SIZE;
			defaults.mins = { row.box->mins[0], row.box->mins[1], row.box->mins[2] };
			defaults.maxs = { row.box->maxs[0], row.box->maxs[1], row.box->maxs[2] };
		}
		defaults.body = row.body;
		defaults.randomBodies = row.randomBodies;
		defaults.sequence = row.sequence;
		CopyText(row.sequenceNames, defaults.sequenceNames, sizeof(defaults.sequenceNames));
		return defaults;
	}

	// By lower-case classname; built on first use so other files' statics may already ask
	const std::map<std::string, EntityClassDefaults>& BuiltInTable()
	{
		static const std::map<std::string, EntityClassDefaults> table = []
			{
				std::map<std::string, EntityClassDefaults> built;
				for (const BuiltIn& row : kBuiltIn)
				{
					built[ToLower(row.classname)] = Convert(row);
				}
				return built;
			}();
		return table;
	}

	std::map<std::string, EntityClassDefaults> g_gameDefaults;
}

bool EntityDefaults_Find(const char* classname, EntityClassDefaults& outDefaults, const char* model)
{
	const std::string lower = ToLower(classname);
	if (lower.empty())
	{
		return false;
	}
	const auto game = g_gameDefaults.find(lower);
	if (game != g_gameDefaults.end())
	{
		outDefaults = game->second;
		return true;
	}
	const auto& table = BuiltInTable();
	const auto builtIn = table.find(lower);
	if (builtIn == table.end())
	{
		return false;
	}
	outDefaults = builtIn->second;
	if (model && (outDefaults.flags & ENTITY_DEFAULTS_SIZE))
	{
		const std::string lowerModel = ToLower(model);
		for (const ModelBox& row : kModelBoxes)
		{
			if (lower == row.classname && lowerModel == row.model)
			{
				outDefaults.mins = { row.box->mins[0], row.box->mins[1], row.box->mins[2] };
				outDefaults.maxs = { row.box->maxs[0], row.box->maxs[1], row.box->maxs[2] };
			}
		}
	}
	return true;
}

bool EntityDefaults_SetGame(const char* classname, const EntityClassDefaults* defaults)
{
	const std::string lower = ToLower(classname);
	if (lower.empty())
	{
		return false;
	}
	if (!defaults)
	{
		g_gameDefaults.erase(lower);
		return true;
	}
	EntityClassDefaults copy = *defaults;
	// The game's strings come from across the DLL boundary: never trust them to be terminated
	copy.model[sizeof(copy.model) - 1] = '\0';
	copy.sequenceNames[sizeof(copy.sequenceNames) - 1] = '\0';
	g_gameDefaults[lower] = copy;
	return true;
}

void EntityDefaults_ClearGame()
{
	g_gameDefaults.clear();
}
