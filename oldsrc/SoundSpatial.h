#pragma once

#include <api.h>

#include <algorithm>
#include <cmath>

// GoldSrc's sound spatialisation, kept free of miniaudio and engine state so a test can check
// the numbers. Positions are in GoldSrc units; the listener's right vector decides panning.

struct StereoGains
{
	float left = 0.0f;
	float right = 0.0f;
};

// Per-ear gain of a sound: volume faded linearly to silence at
// SOUND_NOMINAL_CLIP_DIST / attenuation units, then panned by how far the sound is to the
// listener's right (dot = 1) or left (dot = -1): each ear gets (1 +/- dot) of it, like GoldSrc,
// so a sound straight ahead is heard at full volume in both ears. Each ear is capped at 1.
// attenuation <= 0 (ATTN_NONE) is not positional: full volume, centred.
inline StereoGains Sound_ComputeGains(Vec3f origin, float volume, float attenuation,
	Vec3f listenerOrigin, Vec3f listenerRight)
{
	StereoGains gains;
	if (attenuation <= 0.0f)
	{
		gains.left = gains.right = std::clamp(volume, 0.0f, 1.0f);
		return gains;
	}

	const float dx = origin.x - listenerOrigin.x;
	const float dy = origin.y - listenerOrigin.y;
	const float dz = origin.z - listenerOrigin.z;
	const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
	// A sound at the listener's own position has no direction: centred
	const float dot = distance > 0.001f
		? (dx * listenerRight.x + dy * listenerRight.y + dz * listenerRight.z) / distance
		: 0.0f;
	const float fade = 1.0f - distance * (attenuation / SOUND_NOMINAL_CLIP_DIST);

	gains.left = std::clamp(volume * fade * (1.0f - dot), 0.0f, 1.0f);
	gains.right = std::clamp(volume * fade * (1.0f + dot), 0.0f, 1.0f);
	return gains;
}

// The same ear gains as one volume and a balance pan, which is what a miniaudio sound takes:
// in balance mode a positive pan scales only the left ear by (1 - pan), a negative one only the
// right ear by (1 + pan). So the louder ear gets the volume and the other one its ratio.
inline void Sound_GainsToVolumePan(StereoGains gains, float& outVolume, float& outPan)
{
	outVolume = (std::max)(gains.left, gains.right);
	if (outVolume <= 0.0f)
	{
		outPan = 0.0f;
	}
	else if (gains.right >= gains.left)
	{
		outPan = 1.0f - gains.left / outVolume;
	}
	else
	{
		outPan = gains.right / outVolume - 1.0f;
	}
}
