#include "AiPerception.h"

#include <cmath>

bool Perception_InCone(const float eyePosition[3], float yawDegrees, float fieldOfView, const float target[3])
{
	if (fieldOfView >= 359.9f)
		return true;
	const float dx = target[0] - eyePosition[0];
	const float dy = target[1] - eyePosition[1];
	if (dx * dx + dy * dy < 1e-6f)
		return true; // on top of the eye: no direction to compare
	const float toTarget = std::atan2(dy, dx) * 180.0f / AiMath::kPi;
	return std::fabs(AiMath::NormalizeAngle(toTarget - yawDegrees)) <= fieldOfView * 0.5f;
}

bool Perception_LineClear(const AiWorld& world, const float a[3], const float b[3])
{
	if (!world.traceLine)
		return true;
	AiTrace trace;
	world.traceLine(world.user, a, b, trace);
	return !trace.allSolid && trace.fraction >= 1.0f;
}

bool Perception_CanSee(const SenseConfig& sense, const AiWorld& world, const float eyePosition[3], float yawDegrees, const float target[3])
{
	if (!(AiMath::Distance(eyePosition, target) <= sense.viewRange))
		return false;
	if (!Perception_InCone(eyePosition, yawDegrees, sense.fieldOfView, target))
		return false;
	return Perception_LineClear(world, eyePosition, target);
}

void SoundBus::Clear()
{
	nextId = 1;
}

unsigned SoundBus::Emit(SoundKind kind, const float origin[3], float radius, double time, unsigned source)
{
	if (!(radius > 0.0f) || !std::isfinite(origin[0]) || !std::isfinite(origin[1]) || !std::isfinite(origin[2]))
		return 0;
	SoundEvent& event = events[nextId % kCapacity];
	event.id = nextId;
	event.kind = kind;
	AiMath::Copy(event.origin, origin);
	event.radius = radius;
	event.time = time;
	event.source = source;
	return nextId++;
}

float Perception_HearingRange(const SenseConfig& sense, const SoundEvent& event, bool lineClear)
{
	const float range = event.radius * sense.hearingScale;
	return lineClear ? range : range * sense.occludedHearing;
}

bool Perception_CanHear(const SenseConfig& sense, const SoundEvent& event, const float ear[3], bool lineClear)
{
	if (!(sense.hearingScale > 0.0f))
		return false;
	return AiMath::Distance(ear, event.origin) <= Perception_HearingRange(sense, event, lineClear);
}

void Memory_Sighted(EnemyMemory& memory, unsigned enemy, const float position[3], double now)
{
	memory.valid = true;
	memory.enemy = enemy;
	AiMath::Copy(memory.position, position);
	memory.seenTime = now;
	memory.visible = true;
}

void Memory_NotSeen(EnemyMemory& memory)
{
	memory.visible = false;
}

bool Memory_Expire(EnemyMemory& memory, double now, float forgetSeconds)
{
	if (memory.valid && now - memory.seenTime > forgetSeconds)
	{
		memory = EnemyMemory();
		return true;
	}
	return false;
}

float Memory_Age(const EnemyMemory& memory, double now)
{
	return memory.valid ? static_cast<float>(now - memory.seenTime) : 0.0f;
}
