#include "AiWorld.h"

#include <cmath>

namespace AiMath
{
	float Length(const float v[3])
	{
		return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	}

	float Length2D(const float v[3])
	{
		return std::sqrt(v[0] * v[0] + v[1] * v[1]);
	}

	float Distance(const float a[3], const float b[3])
	{
		const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		return Length(d);
	}

	float Distance2D(const float a[3], const float b[3])
	{
		const float d[3] = { b[0] - a[0], b[1] - a[1], 0.0f };
		return Length(d);
	}

	float NormalizeAngle(float degrees)
	{
		if (!std::isfinite(degrees))
			return 0.0f;
		degrees = std::fmod(degrees, 360.0f);
		if (degrees > 180.0f)
			degrees -= 360.0f;
		else if (degrees < -180.0f)
			degrees += 360.0f;
		return degrees;
	}

	float YawTo(const float from[3], const float to[3])
	{
		return std::atan2(to[1] - from[1], to[0] - from[0]) * 180.0f / kPi;
	}

	float ApproachAngle(float current, float target, float maxStep)
	{
		const float diff = NormalizeAngle(target - current);
		if (std::fabs(diff) <= maxStep)
			return NormalizeAngle(target);
		return NormalizeAngle(current + (diff > 0.0f ? maxStep : -maxStep));
	}

	void YawVector(float yaw, float out[3])
	{
		const float radians = yaw * kPi / 180.0f;
		out[0] = std::cos(radians);
		out[1] = std::sin(radians);
		out[2] = 0.0f;
	}
}
