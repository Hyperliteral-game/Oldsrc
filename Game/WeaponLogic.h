#pragma once

// The rules of a hand held weapon, free of the engine: what a weapon does at each moment, as a
// small state machine over time. The glue in weapons.cpp feeds it the player's buttons and turns
// the events it returns into view model animations, sounds, traces and damage.
//
// All the numbers of a weapon live in one settings struct per weapon below. The constructors give
// the defaults; config/weapons.cfg overrides them (GameConfig.h).

// What the weapon is doing. A weapon only attacks or reloads when Ready.
enum class WeaponPhase
{
	Holstered, // not in hand
	Drawing,
	Ready,
	Attacking, // between a shot and the next one possible
	Reloading,
	Holstering,
};

// What happened in one update. More than one bit can be set.
enum WeaponEvents : unsigned
{
	WEAPON_EVENT_NONE = 0,
	WEAPON_EVENT_DRAW_STARTED = 1u << 0,
	WEAPON_EVENT_DRAW_DONE = 1u << 1,
	WEAPON_EVENT_PRIMARY = 1u << 2,   // the primary attack happened now
	WEAPON_EVENT_SECONDARY = 1u << 3, // the secondary attack happened now
	WEAPON_EVENT_EMPTY_CLICK = 1u << 4,
	WEAPON_EVENT_RELOAD_STARTED = 1u << 5,
	WEAPON_EVENT_RELOAD_DONE = 1u << 6,
	WEAPON_EVENT_HOLSTER_STARTED = 1u << 7,
	WEAPON_EVENT_HOLSTER_DONE = 1u << 8,
};

// The buttons held at this update
struct WeaponButtons
{
	bool attack = false;
	bool attack2 = false;
	bool reload = false;
};

// What a weapon is and how it behaves. clipSize 0 is a weapon without ammo (melee): attacks
// never run dry and it cannot be reloaded.
struct WeaponConfig
{
	int clipSize = 0;
	int reserveMax = 0;
	double drawTime = 0.5;
	double holsterTime = 0.4;
	double reloadTime = 1.5;
	double primaryInterval = 0.3;   // from one primary attack to the next possible action
	double secondaryInterval = 0.0; // 0: the weapon has no secondary attack
	int primaryCost = 1;            // rounds taken from the clip
	int secondaryCost = 1;
	double emptyClickInterval = 0.4;
};

struct WeaponState
{
	WeaponPhase phase = WeaponPhase::Holstered;
	double phaseEnd = 0.0;  // when Drawing, Attacking, Reloading or Holstering ends
	int clip = 0;
	int reserve = 0;
	bool reloadAfterClick = false; // the empty click that started a reload when it ends
};

// Takes the weapon out. Does nothing unless it is Holstered or Holstering.
unsigned Weapon_Draw(WeaponState& state, const WeaponConfig& config, double now);
// Starts putting it away; cancels a reload in progress (the rounds stay in the reserve). Does
// nothing if it is not in hand.
unsigned Weapon_Holster(WeaponState& state, const WeaponConfig& config, double now);
// Advances to time "now" and acts on the buttons. Returns WeaponEvents bits.
unsigned Weapon_Update(WeaponState& state, const WeaponConfig& config, double now, const WeaponButtons& buttons);
// Adds rounds to the reserve up to reserveMax; returns how many were taken.
int Weapon_AddReserve(WeaponState& state, const WeaponConfig& config, int amount);
// Whether the weapon is in hand (drawing, ready, attacking or reloading)
bool Weapon_IsInHand(const WeaponState& state);
// The clock the weapon was timed by started over (a new map): the phase that was running ends at the
// next update instead of waiting for the old clock's time to come round again.
void Weapon_ClockRestarted(WeaponState& state);

// The numbers of one weapon. hitGroupMultiplier is indexed by the engine's HitGroup.
struct CrowbarSettings
{
	WeaponConfig config;
	float damage = 10.0f;
	float range = 64.0f;       // reach of a swing from the eye, world units
	float knockback = 120.0f;  // units per second
	float hitGroupMultiplier[8] = { 1, 1, 1, 1, 1, 1, 1, 1 }; // a bar does not care where it lands
	CrowbarSettings();
};

struct PistolSettings
{
	WeaponConfig config;
	float damage = 12.0f;
	float secondaryDamage = 12.0f;
	float spread = 0.01f;           // primary: half the width of the cone, as a tangent
	float secondarySpread = 0.08f;  // secondary fire is fast and loose
	float range = 8192.0f;
	float knockback = 90.0f;
	int ammoPerPickup = 17;         // rounds one ammo_9mmclip gives
	float hitGroupMultiplier[8] = { 1.0f, 3.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.75f, 0.75f };
	PistolSettings();
};
