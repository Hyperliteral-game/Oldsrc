// Test for the weapon rules (Game/WeaponLogic.cpp), compiled from the game's own source: draw and
// holster timing, attacking, ammo, the empty click, reloading, the secondary attack, ammo pickups
// and the per weapon settings. No engine, window or files.
//
// Usage: WeaponTest
// Exit code 0 = every check passed.

#include "../../Game/WeaponLogic.h"

#include <cstdio>

namespace
{
	int g_failures = 0;
	int g_checks = 0;

#define CHECK(cond) \
	do { ++g_checks; if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	WeaponButtons Buttons(bool attack, bool attack2 = false, bool reload = false)
	{
		WeaponButtons buttons;
		buttons.attack = attack;
		buttons.attack2 = attack2;
		buttons.reload = reload;
		return buttons;
	}

	// A weapon in hand and ready, with a full clip
	WeaponState Ready(const WeaponConfig& config)
	{
		WeaponState state;
		state.clip = config.clipSize;
		Weapon_Draw(state, config, 0.0);
		Weapon_Update(state, config, config.drawTime + 0.01, Buttons(false));
		return state;
	}

	void TestDraw()
	{
		const PistolSettings pistol;
		WeaponState state;
		CHECK(state.phase == WeaponPhase::Holstered);
		CHECK(Weapon_Update(state, pistol.config, 1.0, Buttons(true)) == WEAPON_EVENT_NONE); // nothing happens holstered
		CHECK(Weapon_Draw(state, pistol.config, 10.0) == WEAPON_EVENT_DRAW_STARTED);
		CHECK(state.phase == WeaponPhase::Drawing && Weapon_IsInHand(state));
		// No shooting while it comes up
		CHECK(Weapon_Update(state, pistol.config, 10.5, Buttons(true)) == WEAPON_EVENT_NONE);
		CHECK(state.clip == 0); // this state started empty; nothing was taken
		state.clip = pistol.config.clipSize;
		// The update that ends the draw takes the held button as the first shot
		const unsigned events = Weapon_Update(state, pistol.config, 10.0 + pistol.config.drawTime, Buttons(true));
		CHECK((events & WEAPON_EVENT_DRAW_DONE) && (events & WEAPON_EVENT_PRIMARY));
		CHECK(Weapon_Draw(state, pistol.config, 11.0) == WEAPON_EVENT_NONE); // already in hand
	}

	void TestPrimary()
	{
		const PistolSettings pistol;
		WeaponState state = Ready(pistol.config);
		double now = 5.0;
		CHECK(Weapon_Update(state, pistol.config, now, Buttons(true)) == WEAPON_EVENT_PRIMARY);
		CHECK(state.clip == pistol.config.clipSize - 1);
		CHECK(state.phase == WeaponPhase::Attacking);
		// Held down: nothing until the interval is over, then the next shot
		CHECK(Weapon_Update(state, pistol.config, now + pistol.config.primaryInterval - 0.01, Buttons(true)) == WEAPON_EVENT_NONE);
		now += pistol.config.primaryInterval;
		CHECK(Weapon_Update(state, pistol.config, now, Buttons(true)) == WEAPON_EVENT_PRIMARY);
		CHECK(state.clip == pistol.config.clipSize - 2);
		// Released: it settles back to ready, and with no button nothing is shot
		now += pistol.config.primaryInterval;
		CHECK(Weapon_Update(state, pistol.config, now, Buttons(false)) == WEAPON_EVENT_NONE);
		CHECK(state.phase == WeaponPhase::Ready);
		// The primary button beats the secondary one when both are held
		CHECK(Weapon_Update(state, pistol.config, now + 1.0, Buttons(true, true)) == WEAPON_EVENT_PRIMARY);
	}

	void TestSecondary()
	{
		const PistolSettings pistol;
		WeaponState state = Ready(pistol.config);
		CHECK(Weapon_Update(state, pistol.config, 5.0, Buttons(false, true)) == WEAPON_EVENT_SECONDARY);
		CHECK(state.clip == pistol.config.clipSize - 1);
		// Its own, shorter, interval
		CHECK(pistol.config.secondaryInterval < pistol.config.primaryInterval);
		CHECK(Weapon_Update(state, pistol.config, 5.0 + pistol.config.secondaryInterval - 0.01, Buttons(false, true)) == WEAPON_EVENT_NONE);
		CHECK(Weapon_Update(state, pistol.config, 5.0 + pistol.config.secondaryInterval, Buttons(false, true)) == WEAPON_EVENT_SECONDARY);
		CHECK(state.clip == pistol.config.clipSize - 2);
		// The crowbar has none
		const CrowbarSettings crowbar;
		WeaponState bar = Ready(crowbar.config);
		CHECK(Weapon_Update(bar, crowbar.config, 6.0, Buttons(false, true)) == WEAPON_EVENT_NONE);
	}

	void TestEmptyClickAndReload()
	{
		const PistolSettings pistol;
		WeaponState state = Ready(pistol.config);
		state.reserve = 20;
		state.clip = 1;
		double now = 5.0;
		CHECK(Weapon_Update(state, pistol.config, now, Buttons(true)) == WEAPON_EVENT_PRIMARY);
		CHECK(state.clip == 0);
		now += pistol.config.primaryInterval;
		// Dry: a click, not a shot, and the weapon reloads once the click is over
		CHECK(Weapon_Update(state, pistol.config, now, Buttons(true)) == WEAPON_EVENT_EMPTY_CLICK);
		CHECK(state.clip == 0 && state.reserve == 20);
		now += pistol.config.emptyClickInterval;
		CHECK(Weapon_Update(state, pistol.config, now, Buttons(false)) == WEAPON_EVENT_RELOAD_STARTED);
		CHECK(state.phase == WeaponPhase::Reloading);
		// Not while reloading
		CHECK(Weapon_Update(state, pistol.config, now + 0.5, Buttons(true)) == WEAPON_EVENT_NONE);
		CHECK(state.clip == 0);
		now += pistol.config.reloadTime;
		CHECK(Weapon_Update(state, pistol.config, now, Buttons(false)) == WEAPON_EVENT_RELOAD_DONE);
		CHECK(state.clip == pistol.config.clipSize && state.reserve == 20 - pistol.config.clipSize);

		// Dry with nothing in reserve: a click every time, never a reload
		WeaponState dry = Ready(pistol.config);
		dry.clip = 0;
		dry.reserve = 0;
		CHECK(Weapon_Update(dry, pistol.config, 5.0, Buttons(true)) == WEAPON_EVENT_EMPTY_CLICK);
		CHECK(Weapon_Update(dry, pistol.config, 5.0 + pistol.config.emptyClickInterval, Buttons(true)) == WEAPON_EVENT_EMPTY_CLICK);
		CHECK(dry.phase == WeaponPhase::Attacking);
		CHECK(Weapon_Update(dry, pistol.config, 9.0, Buttons(false, false, true)) == WEAPON_EVENT_NONE); // nothing to reload
		CHECK(dry.clip == 0);
	}

	void TestManualReload()
	{
		const PistolSettings pistol;
		WeaponState state = Ready(pistol.config);
		// A full clip does not reload
		state.reserve = 50;
		CHECK(Weapon_Update(state, pistol.config, 5.0, Buttons(false, false, true)) == WEAPON_EVENT_NONE);
		// A part used one tops up from the reserve, and only by what is missing
		state.clip = 5;
		CHECK(Weapon_Update(state, pistol.config, 6.0, Buttons(false, false, true)) == WEAPON_EVENT_RELOAD_STARTED);
		CHECK(Weapon_Update(state, pistol.config, 6.0 + pistol.config.reloadTime, Buttons(false)) == WEAPON_EVENT_RELOAD_DONE);
		CHECK(state.clip == pistol.config.clipSize && state.reserve == 50 - (pistol.config.clipSize - 5));
		// A small reserve gives what it has
		state.clip = 2;
		state.reserve = 4;
		Weapon_Update(state, pistol.config, 20.0, Buttons(false, false, true));
		Weapon_Update(state, pistol.config, 20.0 + pistol.config.reloadTime, Buttons(false));
		CHECK(state.clip == 6 && state.reserve == 0);
		// Reload beats attack when both are held and the weapon is ready
		state.clip = 3;
		state.reserve = 10;
		CHECK(Weapon_Update(state, pistol.config, 30.0, Buttons(true, false, true)) == WEAPON_EVENT_RELOAD_STARTED);
		CHECK(state.clip == 3);
	}

	void TestHolster()
	{
		const PistolSettings pistol;
		WeaponState state = Ready(pistol.config);
		state.reserve = 30;
		state.clip = 4;
		// A reload cut short by the holster gives nothing
		Weapon_Update(state, pistol.config, 5.0, Buttons(false, false, true));
		CHECK(state.phase == WeaponPhase::Reloading);
		CHECK(Weapon_Holster(state, pistol.config, 5.5) == WEAPON_EVENT_HOLSTER_STARTED);
		CHECK(state.phase == WeaponPhase::Holstering && !Weapon_IsInHand(state));
		CHECK(Weapon_Update(state, pistol.config, 5.5 + pistol.config.holsterTime - 0.01, Buttons(true)) == WEAPON_EVENT_NONE);
		CHECK(Weapon_Update(state, pistol.config, 5.5 + pistol.config.holsterTime, Buttons(true)) == WEAPON_EVENT_HOLSTER_DONE);
		CHECK(state.phase == WeaponPhase::Holstered);
		CHECK(state.clip == 4 && state.reserve == 30);
		// The clip stays as it was when it comes out again
		CHECK(Weapon_Draw(state, pistol.config, 10.0) == WEAPON_EVENT_DRAW_STARTED);
		CHECK(state.clip == 4);
		// Holstering what is holstered does nothing; a draw during the holster comes straight back
		WeaponState away;
		CHECK(Weapon_Holster(away, pistol.config, 1.0) == WEAPON_EVENT_NONE);
		WeaponState ready = Ready(pistol.config);
		Weapon_Holster(ready, pistol.config, 3.0);
		CHECK(Weapon_Draw(ready, pistol.config, 3.1) == WEAPON_EVENT_DRAW_STARTED && ready.phase == WeaponPhase::Drawing);
	}

	void TestAmmoPickup()
	{
		const PistolSettings pistol;
		WeaponState state = Ready(pistol.config);
		CHECK(Weapon_AddReserve(state, pistol.config, 17) == 17 && state.reserve == 17);
		CHECK(Weapon_AddReserve(state, pistol.config, 1000) == pistol.config.reserveMax - 17);
		CHECK(state.reserve == pistol.config.reserveMax);
		CHECK(Weapon_AddReserve(state, pistol.config, 5) == 0); // full: the pickup stays where it is
		CHECK(Weapon_AddReserve(state, pistol.config, -5) == 0);
		const CrowbarSettings crowbar;
		WeaponState bar;
		CHECK(Weapon_AddReserve(bar, crowbar.config, 10) == 0); // a crowbar takes no ammo
	}

	void TestCrowbar()
	{
		const CrowbarSettings crowbar;
		WeaponState bar = Ready(crowbar.config);
		// Swings forever, never an empty click, never a reload
		double now = 5.0;
		for (int i = 0; i < 40; ++i)
		{
			CHECK(Weapon_Update(bar, crowbar.config, now, Buttons(true)) == WEAPON_EVENT_PRIMARY);
			CHECK(Weapon_Update(bar, crowbar.config, now + 0.1, Buttons(true)) == WEAPON_EVENT_NONE);
			now += crowbar.config.primaryInterval;
		}
		CHECK(Weapon_Update(bar, crowbar.config, now + 1.0, Buttons(false, false, true)) == WEAPON_EVENT_NONE);
		CHECK(bar.clip == 0 && bar.reserve == 0);
	}

	void TestSettings()
	{
		// The numbers a later step moves into config files: every weapon's table is self consistent
		const PistolSettings pistol;
		CHECK(pistol.config.clipSize == 17 && pistol.config.reserveMax == 250);
		CHECK(pistol.damage > 0.0f && pistol.secondaryDamage > 0.0f && pistol.range > 0.0f);
		CHECK(pistol.hitGroupMultiplier[1] > pistol.hitGroupMultiplier[2]); // the head counts for more than the chest
		CHECK(pistol.hitGroupMultiplier[6] < 1.0f && pistol.hitGroupMultiplier[7] < 1.0f); // legs less
		CHECK(pistol.secondarySpread > pistol.spread);
		const CrowbarSettings crowbar;
		CHECK(crowbar.config.clipSize == 0 && crowbar.damage > 0.0f && crowbar.range > 0.0f && crowbar.range < 200.0f);
		for (float multiplier : crowbar.hitGroupMultiplier)
			CHECK(multiplier == 1.0f);
	}

	// A long random session against an independent count of what was fired: the clip never goes
	// below 0 or above its size, and rounds are never made or lost
	// The entity clock starts over on every map: a phase that was timed by the old clock must not wait for it
	void TestClockRestart()
	{
		const PistolSettings pistol;
		WeaponState state;
		state.clip = pistol.config.clipSize;
		Weapon_Draw(state, pistol.config, 500.0);
		Weapon_ClockRestarted(state);
		CHECK((Weapon_Update(state, pistol.config, 1.0, Buttons(false)) & WEAPON_EVENT_DRAW_DONE) != 0);
		CHECK(state.phase == WeaponPhase::Ready);
		// Without the restart it would still be drawing at the new map's time 1
		WeaponState stale;
		Weapon_Draw(stale, pistol.config, 500.0);
		CHECK(Weapon_Update(stale, pistol.config, 1.0, Buttons(false)) == WEAPON_EVENT_NONE);

		// A reload that was running ends the same way and fills the clip
		WeaponState reloading = Ready(pistol.config);
		reloading.clip = 0;
		reloading.reserve = 30;
		Weapon_Update(reloading, pistol.config, 600.0, Buttons(false, false, true));
		CHECK(reloading.phase == WeaponPhase::Reloading);
		Weapon_ClockRestarted(reloading);
		const unsigned events = Weapon_Update(reloading, pistol.config, 2.0, Buttons(false));
		CHECK((events & WEAPON_EVENT_RELOAD_DONE) != 0);
		CHECK(reloading.clip == pistol.config.clipSize && reloading.reserve == 30 - pistol.config.clipSize);
	}

	void TestRandomSession()
	{
		const PistolSettings pistol;
		WeaponState state = Ready(pistol.config);
		state.reserve = 100;
		int total = state.clip + state.reserve;
		unsigned seed = 12345;
		double now = 1.0;
		int shots = 0;
		for (int step = 0; step < 20000; ++step)
		{
			seed = seed * 1664525u + 1013904223u;
			const unsigned roll = (seed >> 16) % 40;
			WeaponButtons buttons = Buttons(roll < 12, roll >= 12 && roll < 16, roll >= 16 && roll < 18);
			if (roll == 38)
				Weapon_Holster(state, pistol.config, now); // rare, so the weapon is in hand most of the time
			else if (roll >= 36 && roll < 38)
				Weapon_Draw(state, pistol.config, now);
			now += 0.05;
			const unsigned events = Weapon_Update(state, pistol.config, now, buttons);
			if (events & (WEAPON_EVENT_PRIMARY | WEAPON_EVENT_SECONDARY))
				++shots;
			CHECK(state.clip >= 0 && state.clip <= pistol.config.clipSize);
			CHECK(state.reserve >= 0 && state.reserve <= pistol.config.reserveMax);
			if (state.clip + state.reserve + shots != total)
			{
				CHECK(false);
				return;
			}
			if (state.reserve == 0 && state.clip == 0)
			{
				state.reserve = 100; // refill so the session goes on
				total += 100;
			}
		}
		CHECK(shots > 100);
	}
}

int main()
{
	TestDraw();
	TestPrimary();
	TestSecondary();
	TestEmptyClickAndReload();
	TestManualReload();
	TestHolster();
	TestAmmoPickup();
	TestCrowbar();
	TestSettings();
	TestClockRestart();
	TestRandomSession();
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
