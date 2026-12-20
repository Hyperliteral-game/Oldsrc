#include "WeaponLogic.h"

#include <algorithm>

CrowbarSettings::CrowbarSettings()
{
	config.clipSize = 0;
	config.drawTime = 0.7;
	config.holsterTime = 0.5;
	config.primaryInterval = 0.5;
}

PistolSettings::PistolSettings()
{
	config.clipSize = 17;
	config.reserveMax = 250;
	config.drawTime = 0.8;
	config.holsterTime = 0.5;
	config.reloadTime = 1.6;
	config.primaryInterval = 0.3;
	config.secondaryInterval = 0.15;
	config.emptyClickInterval = 0.4;
}

namespace
{
	bool UsesAmmo(const WeaponConfig& config)
	{
		return config.clipSize > 0;
	}

	bool CanReload(const WeaponState& state, const WeaponConfig& config)
	{
		return UsesAmmo(config) && state.clip < config.clipSize && state.reserve > 0;
	}
}

void Weapon_ClockRestarted(WeaponState& state)
{
	state.phaseEnd = 0.0;
}

bool Weapon_IsInHand(const WeaponState& state)
{
	return state.phase == WeaponPhase::Drawing || state.phase == WeaponPhase::Ready || state.phase == WeaponPhase::Attacking
		|| state.phase == WeaponPhase::Reloading;
}

unsigned Weapon_Draw(WeaponState& state, const WeaponConfig& config, double now)
{
	if (state.phase != WeaponPhase::Holstered && state.phase != WeaponPhase::Holstering)
		return WEAPON_EVENT_NONE;
	state.phase = WeaponPhase::Drawing;
	state.phaseEnd = now + config.drawTime;
	state.reloadAfterClick = false;
	return WEAPON_EVENT_DRAW_STARTED;
}

unsigned Weapon_Holster(WeaponState& state, const WeaponConfig& config, double now)
{
	if (!Weapon_IsInHand(state))
		return WEAPON_EVENT_NONE;
	// A reload that is cut short gives nothing: the clip and reserve stay as they were
	state.phase = WeaponPhase::Holstering;
	state.phaseEnd = now + config.holsterTime;
	state.reloadAfterClick = false;
	return WEAPON_EVENT_HOLSTER_STARTED;
}

int Weapon_AddReserve(WeaponState& state, const WeaponConfig& config, int amount)
{
	if (!UsesAmmo(config) || amount <= 0)
		return 0;
	const int taken = std::clamp(config.reserveMax - state.reserve, 0, amount);
	state.reserve += taken;
	return taken;
}

unsigned Weapon_Update(WeaponState& state, const WeaponConfig& config, double now, const WeaponButtons& buttons)
{
	unsigned events = WEAPON_EVENT_NONE;
	switch (state.phase)
	{
	case WeaponPhase::Holstered:
		return events;
	case WeaponPhase::Holstering:
		if (now >= state.phaseEnd)
		{
			state.phase = WeaponPhase::Holstered;
			events |= WEAPON_EVENT_HOLSTER_DONE;
		}
		return events;
	case WeaponPhase::Drawing:
		if (now < state.phaseEnd)
			return events;
		state.phase = WeaponPhase::Ready;
		events |= WEAPON_EVENT_DRAW_DONE;
		break;
	case WeaponPhase::Reloading:
		if (now < state.phaseEnd)
			return events;
		{
			const int moved = std::min(config.clipSize - state.clip, state.reserve);
			state.clip += moved;
			state.reserve -= moved;
		}
		state.phase = WeaponPhase::Ready;
		events |= WEAPON_EVENT_RELOAD_DONE;
		break;
	case WeaponPhase::Attacking:
		if (now < state.phaseEnd)
			return events;
		state.phase = WeaponPhase::Ready;
		if (state.reloadAfterClick)
		{
			state.reloadAfterClick = false;
			if (CanReload(state, config))
			{
				state.phase = WeaponPhase::Reloading;
				state.phaseEnd = now + config.reloadTime;
				events |= WEAPON_EVENT_RELOAD_STARTED;
				return events;
			}
		}
		break;
	case WeaponPhase::Ready:
		break;
	}

	if (state.phase != WeaponPhase::Ready)
		return events;

	// Ready: one thing at most starts per update. Reload beats the attacks, the primary beats the secondary.
	if (buttons.reload && CanReload(state, config))
	{
		state.phase = WeaponPhase::Reloading;
		state.phaseEnd = now + config.reloadTime;
		events |= WEAPON_EVENT_RELOAD_STARTED;
		return events;
	}
	const bool wantsPrimary = buttons.attack;
	const bool wantsSecondary = !wantsPrimary && buttons.attack2 && config.secondaryInterval > 0.0;
	if (!wantsPrimary && !wantsSecondary)
		return events;

	const int cost = wantsPrimary ? config.primaryCost : config.secondaryCost;
	if (UsesAmmo(config) && state.clip < cost)
	{
		// Out of rounds: a click, and when there is a reserve the weapon reloads once it is over
		state.phase = WeaponPhase::Attacking;
		state.phaseEnd = now + config.emptyClickInterval;
		state.reloadAfterClick = state.reserve > 0;
		events |= WEAPON_EVENT_EMPTY_CLICK;
		return events;
	}
	if (UsesAmmo(config))
		state.clip -= cost;
	state.phase = WeaponPhase::Attacking;
	state.phaseEnd = now + (wantsPrimary ? config.primaryInterval : config.secondaryInterval);
	events |= wantsPrimary ? WEAPON_EVENT_PRIMARY : WEAPON_EVENT_SECONDARY;
	return events;
}
