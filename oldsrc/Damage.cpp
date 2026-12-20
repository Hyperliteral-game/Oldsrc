#include "Damage.h"

#include <cmath>

namespace
{
	KnockbackHook g_knockbackHook = nullptr;
}

void Damage_SetKnockbackHook(KnockbackHook hook)
{
	g_knockbackHook = hook;
}

bool Damage_CanBePushed(const Entity& entity)
{
	switch (entity.movetype)
	{
	case MOVETYPE_NONE:
	case MOVETYPE_PUSH:
	case MOVETYPE_NOCLIP:
		return false;
	default:
		return true;
	}
}

float Damage_Apply(Entity& target, const DamageInfo& info)
{
	if (!target.used || target.IsRemoved() || !target.takeDamage || target.deadFlag != 0 || target.godMode != 0)
		return 0.0f;
	if (!std::isfinite(info.amount) || !(info.amount > 0.0f))
		return 0.0f;

	const EntityHandle handle = target.Handle();
	const float applied = info.amount;
	target.health -= applied;

	// The push first: a damaged handler (or the death) may remove or reposition the entity
	if (std::isfinite(info.knockback) && info.knockback > 0.0f && Damage_CanBePushed(target))
	{
		const float impulse[3] = { info.direction.x * info.knockback, info.direction.y * info.knockback, info.direction.z * info.knockback };
		if (std::isfinite(impulse[0]) && std::isfinite(impulse[1]) && std::isfinite(impulse[2]))
		{
			if (g_knockbackHook)
			{
				g_knockbackHook(target, impulse);
			}
			else
			{
				for (int i = 0; i < 3; ++i)
					target.velocity[i] += impulse[i];
			}
		}
	}

	const bool dies = target.health <= kDeadHealth;
	if (dies)
	{
		target.health = kDeadHealth;
		target.deadFlag = 1;
	}
	// Handlers run last and may remove the entity or hurt others, so nothing reads target after them
	const EntityDamagedFunc_a damaged = target.gameDamaged;
	const EntityKilledFunc_a killed = target.gameKilled;
	if (damaged)
		damaged(handle, &info, applied);
	if (dies && killed)
		killed(handle, &info);
	return applied;
}
