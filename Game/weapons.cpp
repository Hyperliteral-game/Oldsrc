#include "weapons.h"
#include "Ai.h"
#include "ConfigFiles.h"
#include "Gameplay.h"
#include "WeaponLogic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern EngineAPI* api;

// Everything the weapons need from the engine, in one place. The player is entity 1.
namespace
{
	constexpr u32 kPlayerIndex = 1;
	constexpr u32 kWorldIndex = 0;
	constexpr int kMaxModelEvents = 8;

	// Numbers of the animation events the view models carry (the studio format's own numbers)
	constexpr i32 kEventMuzzleFlash = 5001; // options: the attachment, "0" if empty
	constexpr i32 kEventSound = 5004;       // options: the sound's name

	constexpr float kViewModelFov = 75.0f;
	constexpr float kMuzzleFlashSize = 9.0f;
	constexpr float kMuzzleFlashSeconds = 0.06f;
	constexpr float kBulletDecalSize = 3.5f;
	constexpr float kMeleeDecalSize = 7.0f;
	constexpr float kPlayerStartHealth = 100.0f; // what the engine gives the player; Game_Settings().maxHealth is the cap for kits

	struct WeaponInfo
	{
		const char* classname;
		const char* viewModel;
		float viewOffset[3]; // forward, right, up from the eye
	};
	const WeaponInfo kInfo[WEAPON_COUNT] =
	{
		{ "weapon_crowbar", "models/v_crowbar.mdl", { 14.0f, 5.0f, -7.0f } },
		{ "weapon_9mmhandgun", "models/v_9mmhandgun.mdl", { 14.0f, 5.0f, -6.0f } },
	};

	struct Held
	{
		bool owned = false;
		WeaponState state;
		ModelHandle model = INVALID_HANDLE;
		ModelInstanceHandle instance = INVALID_HANDLE;
		i32 sequenceIdle = -1, sequenceDraw = -1, sequenceHolster = -1, sequenceAttack = -1, sequenceAttack2 = -1, sequenceReload = -1;
	};

	Held g_held[WEAPON_COUNT];
	int g_current = -1;   // the weapon in hand, -1 none
	int g_last = -1;      // the one before it, for lastinv
	int g_pending = -1;   // the weapon to draw as soon as the current one is away
	bool g_playerDead = false;
	EntityHandle g_playerHandle = INVALID_HANDLE;
	bool g_haveMap = false;
	double g_lastTime = 0.0; // the entity clock at the last update
	unsigned g_randomState = 0x1234567u;

	SoundHandle g_soundCrowbarHit = INVALID_HANDLE;
	SoundHandle g_soundCrowbarHitBody = INVALID_HANDLE;
	SoundHandle g_soundCrowbarMiss = INVALID_HANDLE;
	SoundHandle g_soundEmpty = INVALID_HANDLE;
	SoundHandle g_soundPickupWeapon = INVALID_HANDLE;
	SoundHandle g_soundPickupAmmo = INVALID_HANDLE;
	SoundHandle g_soundImpact[SURFACE_COUNT] = {};

	const WeaponConfig& ConfigOf(int slot)
	{
		return slot == WEAPON_CROWBAR ? Game_Weapons().crowbar.config : Game_Weapons().pistol.config;
	}

	float RandomSigned()
	{
		g_randomState = g_randomState * 1664525u + 1013904223u;
		return static_cast<float>(g_randomState >> 8) / 8388608.0f - 1.0f; // -1..1
	}

	Vec3f Add(Vec3f a, Vec3f b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	Vec3f Scale(Vec3f a, float s) { return { a.x * s, a.y * s, a.z * s }; }

	Vec3f Normalized(Vec3f v)
	{
		const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
		return length > 1e-6f ? Scale(v, 1.0f / length) : Vec3f{ 1.0f, 0.0f, 0.0f };
	}

	i32 FindSequence(ModelHandle model, const char* name)
	{
		ModelInfo info = {};
		if (!api->GetModelInfo_a(model, &info))
			return -1;
		for (u32 i = 0; i < info.sequenceCount; ++i)
		{
			ModelSequenceInfo sequence = {};
			if (api->GetModelSequenceInfo_a(model, i, &sequence) && std::strcmp(sequence.name, name) == 0)
				return static_cast<i32>(i);
		}
		return -1;
	}

	void Play(int slot, i32 sequence)
	{
		Held& held = g_held[slot];
		if (held.instance != INVALID_HANDLE && sequence >= 0)
			api->SetModelInstanceSequence_a(held.instance, sequence, 0.0f, 1.0f);
	}

	void PlayIdle(int slot)
	{
		Play(slot, g_held[slot].sequenceIdle);
	}

	bool ReadFloatKey(EntityHandle entity, const char* key, float& out)
	{
		char value[32] = {};
		if (!api->GetEntityKeyValue_a(entity, key, value, sizeof(value)))
			return false;
		out = static_cast<float>(std::atof(value));
		return true;
	}

	void PlayerDamaged(EntityHandle, const DamageInfo* info, f32 applied)
	{
		char text[128];
		std::snprintf(text, sizeof(text), "Player took %.1f damage (kind %d)", applied, info ? info->kind : 0);
		api->Print_a(text, SYS_OK);
	}

	void PlayerKilled(EntityHandle, const DamageInfo*)
	{
		g_playerDead = true;
		api->Print_a("Player died", SYS_OK);
	}

	// The entity clock starts over with every map, but a weapon's phase ends at an absolute time of the
	// old one: a reload or a draw still running at a level change would wait for the old clock to be
	// reached on the new map. Letting the phases that were running end now loses at most a fraction
	// of a second of animation.
	void RebaseTimes()
	{
		for (Held& held : g_held)
			Weapon_ClockRestarted(held.state);
	}

	// The player entity is made again on a map change, and its handle with it
	void EnsurePlayer()
	{
		const EntityHandle player = api->GetEntityByIndex_a(kPlayerIndex);
		if (player == g_playerHandle)
			return;
		g_playerHandle = player;
		g_playerDead = false;
		if (player != INVALID_HANDLE)
			api->SetEntityDamageHandlers_a(player, PlayerDamaged, PlayerKilled);
	}

	void Emit(SoundHandle sound, Vec3f at, float volume = 1.0f, float attenuation = ATTN_NORM)
	{
		if (sound != INVALID_HANDLE)
			api->EmitSound_a(sound, at, volume, attenuation, SOUND_NONE);
	}

	void ImpactEffects(const BulletTraceInfo& hit, int decalKind, float decalSize)
	{
		const Vec3f at = hit.trace.endPos;
		if (hit.material >= 0 && hit.material < SURFACE_COUNT)
			Emit(g_soundImpact[hit.material], at);
		const bool world = hit.trace.hitEntity == api->GetEntityByIndex_a(kWorldIndex);
		if (world && hit.material != SURFACE_SKY)
			api->AddDecal_a(decalKind, at, hit.trace.planeNormal, decalSize);
	}

	void DealDamage(const BulletTraceInfo& hit, Vec3f direction, float baseDamage, const float* groupMultiplier, i32 kind, float knockback)
	{
		if (hit.trace.hitEntity == INVALID_HANDLE || hit.trace.hitEntity == api->GetEntityByIndex_a(kWorldIndex))
			return;
		const int group = (hit.hitGroup >= 0 && hit.hitGroup < HITGROUP_COUNT) ? hit.hitGroup : HITGROUP_GENERIC;
		DamageInfo info = {};
		info.attacker = g_playerHandle;
		info.amount = baseDamage * groupMultiplier[group];
		info.kind = kind;
		info.direction = direction;
		info.point = hit.trace.endPos;
		info.hitGroup = group;
		info.knockback = knockback;
		api->DamageEntity_a(hit.trace.hitEntity, &info);
	}

	void FirePistol(bool secondary)
	{
		ViewInfo view = {};
		if (!api->GetView_a(&view))
			return;
		// A shot carries far: monsters that are against the player hear it
		Ai_EmitSound(SoundKind::Gunshot, view.eye, 0.0f, g_playerHandle);
		const float spread = secondary ? Game_Weapons().pistol.secondarySpread : Game_Weapons().pistol.spread;
		const Vec3f direction = Normalized(Add(view.forward, Add(Scale(view.right, RandomSigned() * spread), Scale(view.up, RandomSigned() * spread))));
		BulletTraceInfo hit = {};
		const Vec3f end = Add(view.eye, Scale(direction, Game_Weapons().pistol.range));
		if (!api->TraceBullet_a(view.eye, end, g_playerHandle, &hit) || hit.trace.fraction >= 1.0f)
			return;
		ImpactEffects(hit, DECAL_BULLET_HOLE, kBulletDecalSize);
		DealDamage(hit, direction, secondary ? Game_Weapons().pistol.secondaryDamage : Game_Weapons().pistol.damage, Game_Weapons().pistol.hitGroupMultiplier, DAMAGEKIND_BULLET,
			Game_Weapons().pistol.knockback);
	}

	void SwingCrowbar()
	{
		ViewInfo view = {};
		if (!api->GetView_a(&view))
			return;
		Ai_EmitSound(SoundKind::Combat, view.eye, Game_Settings().crowbarSwingRadius, g_playerHandle);
		BulletTraceInfo hit = {};
		const Vec3f end = Add(view.eye, Scale(view.forward, Game_Weapons().crowbar.range));
		if (!api->TraceBullet_a(view.eye, end, g_playerHandle, &hit) || hit.trace.fraction >= 1.0f)
		{
			Emit(g_soundCrowbarMiss, view.eye);
			return;
		}
		const bool livingTarget = hit.material == SURFACE_FLESH;
		Emit(livingTarget ? g_soundCrowbarHitBody : g_soundCrowbarHit, hit.trace.endPos);
		if (!livingTarget && hit.material != SURFACE_SKY)
			api->AddDecal_a(DECAL_MELEE_MARK, hit.trace.endPos, hit.trace.planeNormal, kMeleeDecalSize);
		DealDamage(hit, view.forward, Game_Weapons().crowbar.damage, Game_Weapons().crowbar.hitGroupMultiplier, DAMAGEKIND_MELEE, Game_Weapons().crowbar.knockback);
	}

	void HandleModelEvents(int slot)
	{
		Held& held = g_held[slot];
		if (held.instance == INVALID_HANDLE)
			return;
		ModelEvent events[kMaxModelEvents];
		const u32 count = api->PollModelEvents_a(held.instance, events, kMaxModelEvents);
		for (u32 i = 0; i < count; ++i)
		{
			if (events[i].event == kEventMuzzleFlash)
				api->AddMuzzleFlash_a(held.instance, std::atoi(events[i].options), kMuzzleFlashSize, kMuzzleFlashSeconds);
			else if (events[i].event == kEventSound && events[i].options[0] != '\0')
			{
				ViewInfo view = {};
				if (api->GetView_a(&view))
					Emit(api->PrecacheSound_a(events[i].options), view.eye);
			}
		}
	}

	void ShowViewModel(int slot, bool visible)
	{
		if (g_held[slot].instance != INVALID_HANDLE)
			api->SetModelInstanceVisible_a(g_held[slot].instance, visible);
	}

	void StartDraw(int slot, double now)
	{
		g_current = slot;
		Weapon_Draw(g_held[slot].state, ConfigOf(slot), now);
		ShowViewModel(slot, true);
		Play(slot, g_held[slot].sequenceDraw);
	}

	void RequestWeapon(int slot, double now)
	{
		if (slot < 0 || slot >= WEAPON_COUNT || !g_held[slot].owned)
			return;
		if (slot == g_current)
		{
			// Asking for the weapon that is on its way out changes the mind: it comes back up
			g_pending = -1;
			if (Weapon_Draw(g_held[slot].state, ConfigOf(slot), now) != WEAPON_EVENT_NONE)
				Play(slot, g_held[slot].sequenceDraw);
			return;
		}
		if (g_current < 0)
		{
			StartDraw(slot, now);
			return;
		}
		g_pending = slot;
		if (Weapon_Holster(g_held[g_current].state, ConfigOf(g_current), now) != WEAPON_EVENT_NONE)
			Play(g_current, g_held[g_current].sequenceHolster);
	}

	void ReleaseViewModels()
	{
		for (Held& held : g_held)
		{
			if (held.instance != INVALID_HANDLE)
				api->FreeModelInstance_a(held.instance);
			if (held.model != INVALID_HANDLE)
				api->FreeModel_a(held.model);
			held.instance = INVALID_HANDLE;
			held.model = INVALID_HANDLE;
		}
	}

	bool LoadViewModels()
	{
		bool allLoaded = true;
		for (int slot = 0; slot < WEAPON_COUNT; ++slot)
		{
			Held& held = g_held[slot];
			held.model = api->LoadModel_a(kInfo[slot].viewModel);
			if (held.model == INVALID_HANDLE)
			{
				allLoaded = false;
				continue;
			}
			const f32 origin[3] = {};
			held.instance = api->SpawnModelInstance_a(held.model, origin, origin);
			api->SetModelInstanceViewModel_a(held.instance, true, kViewModelFov, kInfo[slot].viewOffset);
			api->SetModelInstanceVisible_a(held.instance, false);
			held.sequenceIdle = FindSequence(held.model, "idle");
			held.sequenceDraw = FindSequence(held.model, "draw");
			held.sequenceHolster = FindSequence(held.model, "holster");
			held.sequenceAttack = FindSequence(held.model, "attack");
			held.sequenceAttack2 = FindSequence(held.model, "attack2");
			held.sequenceReload = FindSequence(held.model, "reload");
		}
		return allLoaded;
	}

	void OnGiveCvar(const char*, const char* value, void*)
	{
		if (!value || value[0] == '\0')
			return;
		if (std::strcmp(value, "weapon_crowbar") == 0)
			Weapons_Give(WEAPON_CROWBAR);
		else if (std::strcmp(value, "weapon_9mmhandgun") == 0 || std::strcmp(value, "weapon_glock") == 0)
			Weapons_Give(WEAPON_PISTOL);
		else if (std::strcmp(value, "ammo_9mmclip") == 0)
			Weapons_GiveAmmo(WEAPON_PISTOL, Game_Weapons().pistol.ammoPerPickup);
		else
			api->Print_a("give: unknown item", SYS_WARNING);
		// A cvar only calls back when its value changes: emptying it again lets the same item be given
		// twice in a row (a second ammo clip, or the pistol again after the map restarted)
		api->SetCvar_a("give", "");
	}
}

bool Weapons_Init()
{
	g_held[WEAPON_CROWBAR].state = WeaponState();
	g_held[WEAPON_PISTOL].state = WeaponState();
	g_held[WEAPON_PISTOL].state.clip = Game_Weapons().pistol.config.clipSize;
	g_current = g_last = g_pending = -1;
	LoadViewModels(); // a missing view model only means the weapon is invisible
	g_soundCrowbarHit = api->PrecacheSound_a("weapons/cbar_hit1.wav");
	g_soundCrowbarHitBody = api->PrecacheSound_a("weapons/cbar_hitbod1.wav");
	g_soundCrowbarMiss = api->PrecacheSound_a("weapons/cbar_miss1.wav");
	g_soundEmpty = api->PrecacheSound_a("weapons/357_cock1.wav");
	g_soundPickupWeapon = api->PrecacheSound_a("items/gunpickup2.wav");
	g_soundPickupAmmo = api->PrecacheSound_a("items/9mmclip1.wav");
	static const char* const kImpactNames[SURFACE_COUNT] = { "concrete", "metal", "dirt", "vent", "grate", "tile", "wood", "computer", "glass", "flesh", "sky" };
	for (int i = 0; i < SURFACE_COUNT; ++i)
	{
		char name[64];
		std::snprintf(name, sizeof(name), "impact/%s.wav", kImpactNames[i]);
		g_soundImpact[i] = api->PrecacheSound_a(name);
	}
	api->RegisterCvar_a("give", "", CVAR_CHEAT, "Give the player an item: give weapon_crowbar, weapon_9mmhandgun, ammo_9mmclip", OnGiveCvar, nullptr);
	return true;
}

void Weapons_Shutdown()
{
	ReleaseViewModels();
}

void Weapons_LevelChanged()
{
	g_playerHandle = INVALID_HANDLE;
	g_playerDead = false;
	RebaseTimes();
}

void Weapons_Reset()
{
	// A new game: nothing in hand or in the pockets, as after the map starts over
	for (int slot = 0; slot < WEAPON_COUNT; ++slot)
	{
		if (g_held[slot].instance != INVALID_HANDLE)
			api->SetModelInstanceVisible_a(g_held[slot].instance, false);
		g_held[slot].owned = false;
		g_held[slot].state = WeaponState();
	}
	g_current = g_last = g_pending = -1;
}

void Weapons_ConfigChanged()
{
	// A smaller clip or reserve in the file cuts what is already loaded
	for (int slot = 0; slot < WEAPON_COUNT; ++slot)
	{
		const WeaponConfig& config = ConfigOf(slot);
		WeaponState& state = g_held[slot].state;
		state.clip = std::min(state.clip, config.clipSize);
		state.reserve = std::min(state.reserve, config.reserveMax);
	}
}

bool Weapons_Give(WeaponSlot slot)
{
	Held& held = g_held[slot];
	const double now = api->GetEntityTime_a();
	if (!held.owned)
	{
		held.owned = true;
		held.state = WeaponState();
		held.state.clip = ConfigOf(slot).clipSize;
		// A new weapon is taken out when nothing is in hand, or when it is the better one
		if (g_current < 0 || slot > g_current)
			RequestWeapon(slot, now);
		return true;
	}
	// Already owned: a second pistol is only worth its rounds
	return slot == WEAPON_PISTOL && Weapons_GiveAmmo(slot, Game_Weapons().pistol.ammoPerPickup);
}

bool Weapons_GiveAmmo(WeaponSlot slot, int rounds)
{
	if (slot != WEAPON_PISTOL)
		return false;
	return Weapon_AddReserve(g_held[slot].state, Game_Weapons().pistol.config, rounds) > 0;
}

void Weapons_Update(float)
{
	ViewInfo view = {};
	g_haveMap = api->GetView_a(&view);
	if (!g_haveMap)
	{
		if (g_current >= 0)
			ShowViewModel(g_current, false);
		return;
	}
	EnsurePlayer();
	if (g_playerHandle == INVALID_HANDLE)
		return;
	const double now = api->GetEntityTime_a();
	// A map loaded with the map command starts the clock over without telling the game
	if (now < g_lastTime)
		RebaseTimes();
	g_lastTime = now;
	float health = kPlayerStartHealth;
	ReadFloatKey(g_playerHandle, "health", health);
	// From the health each tick, not remembered: sethealth brings a dead player back, and the weapon with it
	const bool wasDead = g_playerDead;
	g_playerDead = health <= 0.0f;

	if (g_playerDead)
	{
		// The weapon goes down with the player
		if (g_current >= 0)
			ShowViewModel(g_current, false);
		return;
	}
	if (wasDead && g_current >= 0)
		ShowViewModel(g_current, true);

	if (const i32 request = api->TakeWeaponSelect_a())
	{
		if (request > 0)
			RequestWeapon(request - 1, now);
		else
			RequestWeapon(g_last, now);
	}

	if (g_current < 0)
		return;
	const int slot = g_current;
	Held& held = g_held[slot];
	const WeaponConfig& config = ConfigOf(slot);
	const WeaponPhase before = held.state.phase;
	const u32 buttonBits = api->GetInputButtons_a();
	WeaponButtons buttons;
	buttons.attack = (buttonBits & INPUT_ATTACK) != 0;
	buttons.attack2 = (buttonBits & INPUT_ATTACK2) != 0;
	buttons.reload = (buttonBits & INPUT_RELOAD) != 0;
	const unsigned events = Weapon_Update(held.state, config, now, buttons);

	if (events & WEAPON_EVENT_PRIMARY)
	{
		Play(slot, held.sequenceAttack);
		if (slot == WEAPON_PISTOL)
			FirePistol(false);
		else
			SwingCrowbar();
	}
	if (events & WEAPON_EVENT_SECONDARY)
	{
		Play(slot, held.sequenceAttack2 >= 0 ? held.sequenceAttack2 : held.sequenceAttack);
		FirePistol(true);
	}
	if (events & WEAPON_EVENT_EMPTY_CLICK)
		Emit(g_soundEmpty, view.eye);
	if (events & WEAPON_EVENT_RELOAD_STARTED)
		Play(slot, held.sequenceReload);
	// Back to the idle pose when an animation has run its course
	if ((events & (WEAPON_EVENT_DRAW_DONE | WEAPON_EVENT_RELOAD_DONE)) || (before == WeaponPhase::Attacking && held.state.phase == WeaponPhase::Ready))
		PlayIdle(slot);
	if (events & WEAPON_EVENT_HOLSTER_DONE)
	{
		ShowViewModel(slot, false);
		g_last = slot;
		g_current = -1;
		if (g_pending >= 0)
		{
			const int next = g_pending;
			g_pending = -1;
			StartDraw(next, now);
		}
	}
	HandleModelEvents(slot);
}

void Weapons_Render()
{
	if (!g_haveMap || g_playerHandle == INVALID_HANDLE)
		return;
	i32 width = 0, height = 0;
	api->GetScreenSize_a(&width, &height);
	if (width <= 0 || height <= 0)
		return;
	const float w = static_cast<float>(width), h = static_cast<float>(height);
	const Color4f orange = { 1.0f, 0.65f, 0.1f, 1.0f };
	char text[64];
	float health = 0.0f;
	ReadFloatKey(g_playerHandle, "health", health);
	std::snprintf(text, sizeof(text), "HEALTH %d", static_cast<int>(std::ceil(std::max(health, 0.0f))));
	// A quarter of the health or less is shown in red
	const Color4f lowHealth = { 1.0f, 0.2f, 0.1f, 1.0f };
	api->DrawText_a(24.0f, h - 56.0f, text, health <= Game_Settings().maxHealth * 0.25f ? lowHealth : orange, 2.0f);
	if (g_playerDead)
	{
		const Color4f red = { 1.0f, 0.15f, 0.1f, 1.0f };
		api->DrawText_a(w * 0.5f - 60.0f, h * 0.4f, "YOU DIED", red, 3.0f);
		const float seconds = Gameplay_RestartCountdown();
		if (seconds > 0.0f)
		{
			std::snprintf(text, sizeof(text), "RESTARTING IN %d", static_cast<int>(std::ceil(seconds)));
			api->DrawText_a(w * 0.5f - 90.0f, h * 0.4f + 56.0f, text, orange, 1.6f);
		}
		return;
	}
	if (g_current == WEAPON_PISTOL)
	{
		const WeaponState& state = g_held[WEAPON_PISTOL].state;
		std::snprintf(text, sizeof(text), "AMMO %d / %d", state.clip, state.reserve);
		api->DrawText_a(w - 260.0f, h - 56.0f, text, orange, 2.0f);
	}
	if (g_current >= 0)
		api->DrawText_a(w * 0.5f - 6.0f, h * 0.5f - 9.0f, "+", Color4f{ 0.3f, 1.0f, 0.3f, 0.9f }, 1.6f);
}
