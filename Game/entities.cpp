#include "api.h"
#include "weapons.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// The game's own entity classes, spawned by the engine for map entities of these classnames
// (and by ent_create). They only hold handles: the entity data lives in the engine.

bool RegisterGameEntities();

namespace
{
	// game_spinner: a model that turns about its up axis. Keys: "model" (default the test model),
	// "speed" in degrees per second (default 90, negative turns the other way). A use stops and
	// starts it. It drops onto the floor (or whatever solid is below it) when it starts turning.
	constexpr const char* kSpinnerDefaultModel = "models/oldsrc_test.mdl";
	constexpr double kSpinnerThinkInterval = 0.05; // 20 steps a second, smoothed by the renderer's 60+ fps
	constexpr float kSpinnerDefaultSpeed = 90.0f;
	// How far down a spinner looks for something to stand on, as GoldSrc's DROP_TO_FLOOR
	constexpr float kDropDistance = 256.0f;

	float KeyFloat(EntityHandle self, const char* key, float fallback)
	{
		char value[64] = {};
		if (!api->GetEntityKeyValue_a(self, key, value, sizeof(value)) || value[0] == '\0')
		{
			return fallback;
		}
		return static_cast<float>(std::atof(value));
	}

	// Whether the entity's key list has the key. GetEntityKeyValue_a cannot tell: keys the engine
	// keeps as fields ("speed" among them) always read back, as 0 when nothing set them.
	bool HasKey(EntityHandle self, const char* key)
	{
		const u32 count = api->GetEntityKeyCount_a(self);
		for (u32 i = 0; i < count; ++i)
		{
			char name[64] = {};
			char value[8] = {};
			if (api->GetEntityKeyByIndex_a(self, i, name, sizeof(name), value, sizeof(value)) && _stricmp(name, key) == 0)
			{
				return true;
			}
		}
		return false;
	}

	void SpinnerThink(EntityHandle self)
	{
		Vec3f angles = {};
		if (!api->GetEntityAngles_a(self, &angles))
		{
			return;
		}
		angles.y += KeyFloat(self, "speed", 0.0f) * static_cast<float>(kSpinnerThinkInterval);
		if (angles.y >= 360.0f || angles.y <= -360.0f)
		{
			angles.y = static_cast<float>(std::fmod(angles.y, 360.0f));
		}
		api->SetEntityAngles_a(self, angles);
		api->SetEntityThink_a(self, SpinnerThink, api->GetEntityTime_a() + kSpinnerThinkInterval);
	}

	// The map is only there to trace against once every entity has spawned, so the drop waits for
	// the first think. Nothing below within kDropDistance (or starting inside a wall): it stays.
	void SpinnerDropToFloor(EntityHandle self)
	{
		Vec3f origin = {};
		if (!api->GetEntityOrigin_a(self, &origin))
		{
			return;
		}
		const Vec3f end = { origin.x, origin.y, origin.z - kDropDistance };
		TraceInfo trace = {};
		if (api->TraceLine_a(origin, end, &trace) && !trace.startSolid && trace.fraction < 1.0f)
		{
			api->SetEntityOrigin_a(self, trace.endPos);
		}
		SpinnerThink(self);
	}

	void SpinnerUse(EntityHandle self, EntityHandle, EntityHandle, i32 useType, f32)
	{
		// Kept as the spinner's own "spinning" key, so ent_info shows it. A game.dll reload spawns
		// the spinner again from its keys, turning.
		const bool spinning = KeyFloat(self, "spinning", 1.0f) != 0.0f;
		const bool turnOn = useType == USE_ON || (useType != USE_OFF && !spinning);
		api->SetEntityKeyValue_a(self, "spinning", turnOn ? "1" : "0");
		api->SetEntityThink_a(self, turnOn ? SpinnerThink : nullptr, turnOn ? api->GetEntityTime_a() + kSpinnerThinkInterval : 0.0);
	}

	void SpinnerSpawn(EntityHandle self)
	{
		char model[260] = {};
		api->GetEntityKeyValue_a(self, "model", model, sizeof(model));
		if (model[0] == '\0')
		{
			api->SetEntityModel_a(self, kSpinnerDefaultModel);
		}
		if (!HasKey(self, "speed"))
		{
			// Through the key, so ent_info shows the speed the spinner turns at
			char speed[32] = {};
			std::snprintf(speed, sizeof(speed), "%g", kSpinnerDefaultSpeed);
			api->SetEntityKeyValue_a(self, "speed", speed);
		}
		api->SetEntityKeyValue_a(self, "spinning", "1");
		api->SetEntityUse_a(self, SpinnerUse);
		api->SetEntityThink_a(self, SpinnerDropToFloor, api->GetEntityTime_a() + kSpinnerThinkInterval);
	}
}

bool RegisterGameEntities()
{
	return api->RegisterEntityClass_a("game_spinner", SpinnerSpawn) && RegisterWeaponEntities();
}
