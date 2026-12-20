#include "weapons.h"
#include "ConfigFiles.h"
#include "Gameplay.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

extern EngineAPI* api;

// weapon_* and ammo_* items lying on the map, and a target that takes damage by hit group for
// testing the weapons. They only hold handles: the entity data lives in the engine.

namespace
{
	constexpr u32 kPlayerIndex = 1;
	constexpr float kDropDistance = 128.0f; // how far down an item looks for the floor
	constexpr double kDropDelay = 0.05;     // the map is only there to trace against after every entity spawned

	// What the item gives when the player touches it
	enum class PickupKind { Crowbar, Pistol, PistolAmmo, HealthKit };

	PickupKind KindOf(EntityHandle self)
	{
		char classname[64] = {};
		api->GetEntityKeyValue_a(self, "classname", classname, sizeof(classname));
		if (std::strcmp(classname, "weapon_crowbar") == 0)
			return PickupKind::Crowbar;
		if (std::strncmp(classname, "ammo_", 5) == 0)
			return PickupKind::PistolAmmo;
		if (std::strcmp(classname, "item_healthkit") == 0)
			return PickupKind::HealthKit;
		return PickupKind::Pistol;
	}

	void PickupTouch(EntityHandle self, EntityHandle other)
	{
		if (other != api->GetEntityByIndex_a(kPlayerIndex))
			return;
		char health[16] = {};
		if (api->GetEntityKeyValue_a(other, "health", health, sizeof(health)) && std::atof(health) <= 0.0)
			return; // the dead pick nothing up
		bool taken = false;
		switch (KindOf(self))
		{
		case PickupKind::Crowbar: taken = Weapons_Give(WEAPON_CROWBAR); break;
		case PickupKind::Pistol: taken = Weapons_Give(WEAPON_PISTOL); break;
		case PickupKind::PistolAmmo: taken = Weapons_GiveAmmo(WEAPON_PISTOL, Game_Weapons().pistol.ammoPerPickup); break;
		case PickupKind::HealthKit: taken = Gameplay_GiveHealth(Game_Settings().healthKitAmount); break;
		}
		// Ammo for a full reserve, and a health kit at full health, stay on the floor
		if (taken)
		{
			const PickupKind kind = KindOf(self);
			api->Print_a(kind == PickupKind::PistolAmmo ? "Picked up 9mm ammo" : kind == PickupKind::HealthKit ? "Picked up a health kit" : "Picked up a weapon", SYS_OK);
			api->RemoveEntity_a(self);
		}
	}

	void PickupDropToFloor(EntityHandle self)
	{
		Vec3f origin = {};
		if (!api->GetEntityOrigin_a(self, &origin))
			return;
		const Vec3f end = { origin.x, origin.y, origin.z - kDropDistance };
		TraceInfo trace = {};
		if (api->TraceLine_a(origin, end, &trace) && !trace.startSolid && trace.fraction < 1.0f)
			api->SetEntityOrigin_a(self, trace.endPos);
	}

	void PickupSpawn(EntityHandle self)
	{
		// The class defaults already gave the model and the box; the game class adds touching
		api->SetEntityKeyValue_a(self, "solid", "1");
		api->SetEntityTouch_a(self, PickupTouch);
		api->SetEntityThink_a(self, PickupDropToFloor, api->GetEntityTime_a() + kDropDelay);
	}

	// game_target: a model with hit boxes that logs what it was hit on, and falls over when it dies
	constexpr float kTargetHealth = 100.0f;
	constexpr const char* kTargetModel = "models/oldsrc_target.mdl";

	void TargetDamaged(EntityHandle self, const DamageInfo* info, f32 applied)
	{
		char health[16] = {};
		api->GetEntityKeyValue_a(self, "health", health, sizeof(health));
		char text[160];
		std::snprintf(text, sizeof(text), "Target hit: group %d, %.1f damage taken, health %s", info ? info->hitGroup : -1, applied, health);
		api->Print_a(text, SYS_OK);
	}

	void TargetKilled(EntityHandle self, const DamageInfo*)
	{
		api->Print_a("Target killed", SYS_OK);
		// The model's "death" sequence is its second one
		api->SetEntityKeyValue_a(self, "sequence", "1");
	}

	void TargetSpawn(EntityHandle self)
	{
		char model[260] = {};
		api->GetEntityKeyValue_a(self, "model", model, sizeof(model));
		if (model[0] == '\0')
			api->SetEntityModel_a(self, kTargetModel);
		api->SetEntityKeyValue_a(self, "solid", "3");
		api->SetEntityKeyValue_a(self, "mins", "-16 -16 0");
		api->SetEntityKeyValue_a(self, "maxs", "16 16 72");
		char health[32] = {};
		std::snprintf(health, sizeof(health), "%g", kTargetHealth);
		api->SetEntityKeyValue_a(self, "health", health);
		api->SetEntityDamageHandlers_a(self, TargetDamaged, TargetKilled);
	}
}

bool RegisterWeaponEntities()
{
	bool ok = true;
	static const char* const kPickupClasses[] = { "weapon_crowbar", "weapon_9mmhandgun", "weapon_glock", "ammo_9mmclip", "ammo_glockclip" };
	for (const char* classname : kPickupClasses)
		ok = api->RegisterEntityClass_a(classname, PickupSpawn) && ok;
	ok = api->RegisterEntityClass_a("item_healthkit", PickupSpawn) && ok;
	ok = api->RegisterEntityClass_a("game_target", TargetSpawn) && ok;
	return ok;
}
