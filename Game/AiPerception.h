#pragma once

#include "AiWorld.h"

// What a monster notices: sight (a view cone with a range and a clear line to the target),
// hearing (noises that carry a distance, less through walls) and the memory of where an enemy was
// last seen. Pure code over AiWorld, so the tests can run it without the engine.

struct SenseConfig
{
	float eyeHeight = 64.0f;     // above the monster's origin (the floor under it)
	float viewRange = 2048.0f;
	float fieldOfView = 150.0f;  // whole angle of the cone in degrees; 360 sees all around
	float hearingScale = 1.0f;   // multiplies how far noises carry for this monster; 0 is deaf
	float occludedHearing = 0.5f; // part of a noise's range left when something solid is in the way
};

// Whether the point is inside the cone that opens from eyePosition along yaw. Only the angle is
// tested, not the range or whether anything is in the way.
bool Perception_InCone(const float eyePosition[3], float yawDegrees, float fieldOfView, const float target[3]);

// Sight: inside range and cone, and the line from the eye to the point is clear of the map
bool Perception_CanSee(const SenseConfig& sense, const AiWorld& world, const float eyePosition[3], float yawDegrees, const float target[3]);

// Whether the line between two points is free of the map
bool Perception_LineClear(const AiWorld& world, const float a[3], const float b[3]);

// ---- Noises ----

enum class SoundKind
{
	Footstep,
	Gunshot,
	Combat, // fighting: a swing, a bite, a monster crying out
	Explosion,
};

// How far each kind carries by default, world units
constexpr float kFootstepRadius = 360.0f;
constexpr float kGunshotRadius = 1500.0f;
constexpr float kCombatRadius = 700.0f;
constexpr float kExplosionRadius = 2500.0f;

struct SoundEvent
{
	unsigned id = 0; // grows with every noise; 0 is never used
	SoundKind kind = SoundKind::Footstep;
	float origin[3] = {};
	float radius = 0.0f;
	double time = 0.0;
	unsigned source = 0; // the entity that made it (a handle), 0 when unknown
};

// The most recent noises, as a ring: a monster looks at those newer than the last it heard.
class SoundBus
{
public:
	static constexpr int kCapacity = 64;
	void Clear();
	// Returns the id given to the noise. A radius that is not positive is ignored (returns 0).
	unsigned Emit(SoundKind kind, const float origin[3], float radius, double time, unsigned source);
	unsigned LastId() const { return nextId - 1; }
	// Calls visit for every noise with an id above afterId that is still in the ring, oldest first
	template <typename Visit>
	void ForEachAfter(unsigned afterId, Visit&& visit) const
	{
		const unsigned oldest = nextId > kCapacity ? nextId - kCapacity : 1;
		for (unsigned id = (afterId + 1 > oldest ? afterId + 1 : oldest); id < nextId; ++id)
			visit(events[id % kCapacity]);
	}

private:
	SoundEvent events[kCapacity];
	unsigned nextId = 1;
};

// Whether a listener at ear hears the noise. throughWalls is false when the map blocks the line
// between them, which cuts the range to sense.occludedHearing.
bool Perception_CanHear(const SenseConfig& sense, const SoundEvent& event, const float ear[3], bool lineClear);
// The distance a listener of this kind hears the noise from
float Perception_HearingRange(const SenseConfig& sense, const SoundEvent& event, bool lineClear);

// ---- Memory of an enemy ----

struct EnemyMemory
{
	bool valid = false;
	unsigned enemy = 0;          // handle of the enemy the position belongs to
	float position[3] = {};      // where it was last seen (its feet)
	double seenTime = 0.0;
	bool visible = false;        // seen at the last update
};

// Records a sighting (position of the enemy's feet) and makes it the monster's enemy
void Memory_Sighted(EnemyMemory& memory, unsigned enemy, const float position[3], double now);
// Called every update for the remembered enemy: not seen this time keeps the old position
void Memory_NotSeen(EnemyMemory& memory);
// Forgets an enemy not seen for more than forgetSeconds. Returns whether it forgot.
bool Memory_Expire(EnemyMemory& memory, double now, float forgetSeconds);
float Memory_Age(const EnemyMemory& memory, double now);
