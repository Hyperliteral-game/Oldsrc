#include "Effects.h"

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float kPi = 3.14159265358979f;
	// How far a decal sits off its surface. Depth is 24 bit over a 4..16384 range, so anything
	// much smaller than this z-fights at a few hundred units.
	constexpr float kDecalLift = 0.35f;
	constexpr size_t kMaxFlashes = 16;

	std::vector<EffectDecal> g_decals; // ring buffer once full
	size_t g_nextDecal = 0;
	std::vector<EffectFlash> g_flashes;
	std::vector<EffectDebugLine> g_debugLines;
	double g_now = 0.0;
	// Marks are not meant to repeat in a pattern, but tests and replays need the same result
	uint32_t g_random = 0x2545F491u;

	float NextRandom()
	{
		g_random = g_random * 1664525u + 1013904223u;
		return static_cast<float>(g_random >> 8) / 16777216.0f;
	}

	float Smooth(float edge0, float edge1, float x)
	{
		const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	void Cross(const float a[3], const float b[3], float out[3])
	{
		out[0] = a[1] * b[2] - a[2] * b[1];
		out[1] = a[2] * b[0] - a[0] * b[2];
		out[2] = a[0] * b[1] - a[1] * b[0];
	}

	void Normalize(float v[3])
	{
		const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
		if (length > 1e-9f)
		{
			for (int i = 0; i < 3; ++i)
				v[i] /= length;
		}
	}

	// Two unit axes in the surface's plane
	void SurfaceAxes(const float normal[3], float roll, float right[3], float up[3])
	{
		// Any vector not along the normal; the world's up unless the surface faces up or down
		const float reference[3] = { 0.0f, 0.0f, std::fabs(normal[2]) > 0.95f ? 0.0f : 1.0f };
		const float other[3] = { std::fabs(normal[2]) > 0.95f ? 1.0f : 0.0f, 0.0f, 0.0f };
		const float* chosen = std::fabs(normal[2]) > 0.95f ? other : reference;
		Cross(chosen, normal, right);
		Normalize(right);
		Cross(normal, right, up);
		Normalize(up);
		const float angle = roll * (kPi / 180.0f);
		const float c = std::cos(angle), s = std::sin(angle);
		float turnedRight[3], turnedUp[3];
		for (int i = 0; i < 3; ++i)
		{
			turnedRight[i] = right[i] * c + up[i] * s;
			turnedUp[i] = -right[i] * s + up[i] * c;
		}
		for (int i = 0; i < 3; ++i)
		{
			right[i] = turnedRight[i];
			up[i] = turnedUp[i];
		}
	}

	void Put(std::vector<uint8_t>& rgba, int x, int y, int r, int g, int b, int a)
	{
		uint8_t* texel = rgba.data() + (static_cast<size_t>(y) * kEffectTextureSize + x) * 4;
		texel[0] = static_cast<uint8_t>(std::clamp(r, 0, 255));
		texel[1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
		texel[2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
		texel[3] = static_cast<uint8_t>(std::clamp(a, 0, 255));
	}
}

void Effects_Clear()
{
	g_decals.clear();
	g_nextDecal = 0;
	g_flashes.clear();
	g_debugLines.clear();
}

void Effects_SetTime(double now)
{
	g_now = now;
	g_flashes.erase(std::remove_if(g_flashes.begin(), g_flashes.end(), [now](const EffectFlash& flash) { return now >= flash.end; }),
		g_flashes.end());
}

void Effects_AddDebugLine(const float from[3], const float to[3], const float color[4])
{
	if (g_debugLines.size() >= kMaxDebugLines)
		return;
	EffectDebugLine line;
	for (int i = 0; i < 3; ++i)
	{
		if (!std::isfinite(from[i]) || !std::isfinite(to[i]))
			return;
		line.from[i] = from[i];
		line.to[i] = to[i];
	}
	for (int i = 0; i < 4; ++i)
		line.color[i] = std::isfinite(color[i]) ? std::clamp(color[i], 0.0f, 1.0f) : 1.0f;
	g_debugLines.push_back(line);
}

const std::vector<EffectDebugLine>& Effects_GetDebugLines()
{
	return g_debugLines;
}

void Effects_ClearDebugLines()
{
	g_debugLines.clear();
}

void Effects_AddDecal(int kind, const float position[3], const float normal[3], float size)
{
	if (kind < 0 || kind >= kDecalKindCount || !(size >= 0.5f))
		return;
	for (int i = 0; i < 3; ++i)
	{
		if (!std::isfinite(position[i]) || !std::isfinite(normal[i]))
			return;
	}
	const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
	if (std::fabs(length - 1.0f) > 0.05f)
		return;
	EffectDecal decal;
	decal.kind = kind;
	decal.size = (std::min)(size, 64.0f);
	for (int i = 0; i < 3; ++i)
	{
		decal.normal[i] = normal[i] / length;
		decal.position[i] = position[i] + decal.normal[i] * kDecalLift;
	}
	decal.roll = NextRandom() * 360.0f;
	if (g_decals.size() < kMaxDecals)
	{
		g_decals.push_back(decal);
	}
	else
	{
		g_decals[g_nextDecal] = decal;
		g_nextDecal = (g_nextDecal + 1) % kMaxDecals;
	}
}

void Effects_AddFlash(u32 instance, int attachment, float size, float seconds)
{
	if (instance == 0 || attachment < 0 || !(size > 0.0f) || !(seconds > 0.0f))
		return;
	if (g_flashes.size() >= kMaxFlashes)
		g_flashes.erase(g_flashes.begin());
	EffectFlash flash;
	flash.instance = instance;
	flash.attachment = attachment;
	flash.size = (std::min)(size, 64.0f);
	flash.roll = NextRandom() * 360.0f;
	flash.start = g_now;
	flash.end = g_now + (std::min)(seconds, 2.0f);
	g_flashes.push_back(flash);
}

const std::vector<EffectDecal>& Effects_GetDecals()
{
	// Hand out oldest first: once the ring is full the oldest is at g_nextDecal
	static std::vector<EffectDecal> ordered;
	ordered.clear();
	ordered.reserve(g_decals.size());
	const size_t start = g_decals.size() < kMaxDecals ? 0 : g_nextDecal;
	for (size_t i = 0; i < g_decals.size(); ++i)
		ordered.push_back(g_decals[(start + i) % g_decals.size()]);
	return ordered;
}

const std::vector<EffectFlash>& Effects_GetFlashes()
{
	return g_flashes;
}

float Effects_FlashAge(const EffectFlash& flash)
{
	const double length = flash.end - flash.start;
	return length > 0.0 ? static_cast<float>(std::clamp((g_now - flash.start) / length, 0.0, 1.0)) : 1.0f;
}

void Effects_DecalQuad(const EffectDecal& decal, float outCorners[4][3])
{
	float right[3], up[3];
	SurfaceAxes(decal.normal, decal.roll, right, up);
	const float half = decal.size * 0.5f;
	const float signs[4][2] = { { -1, 1 }, { 1, 1 }, { 1, -1 }, { -1, -1 } };
	for (int corner = 0; corner < 4; ++corner)
	{
		for (int i = 0; i < 3; ++i)
			outCorners[corner][i] = decal.position[i] + right[i] * half * signs[corner][0] + up[i] * half * signs[corner][1];
	}
}

void Effects_MakeDecalTexture(int kind, std::vector<uint8_t>& outRgba)
{
	outRgba.assign(static_cast<size_t>(kEffectTextureSize) * kEffectTextureSize * 4, 0);
	const float centre = (kEffectTextureSize - 1) * 0.5f;
	for (int y = 0; y < kEffectTextureSize; ++y)
	{
		for (int x = 0; x < kEffectTextureSize; ++x)
		{
			const float dx = (x - centre) / centre;
			const float dy = (y - centre) / centre;
			const float radius = std::sqrt(dx * dx + dy * dy);
			if (kind == DECAL_BULLET_HOLE)
			{
				// A dark hole, a soft scorched rim and six cracks running out of it
				const float angle = std::atan2(dy, dx);
				const float crack = std::pow((std::cos(angle * 3.0f + 0.4f) * 0.5f + 0.5f), 24.0f);
				const float hole = 1.0f - Smooth(0.14f, 0.2f, radius);
				const float rim = (1.0f - Smooth(0.2f, 0.55f, radius)) * 0.55f;
				const float cracks = crack * (1.0f - Smooth(0.2f, 0.85f, radius)) * 0.8f;
				const float alpha = (std::max)({ hole, rim, cracks });
				const float shade = 12.0f + 40.0f * (1.0f - hole);
				Put(outRgba, x, y, static_cast<int>(shade), static_cast<int>(shade), static_cast<int>(shade), static_cast<int>(alpha * 255.0f));
			}
			else
			{
				// A scrape: a bright dent in the middle of a darker streak across the quad
				const float along = (dx + dy) * 0.7071f;
				const float across = (dx - dy) * 0.7071f;
				const float streak = (1.0f - Smooth(0.05f, 0.16f, std::fabs(across))) * (1.0f - Smooth(0.55f, 0.9f, std::fabs(along)));
				const float chip = (1.0f - Smooth(0.0f, 0.22f, std::sqrt(along * along * 4.0f + across * across * 0.5f))) * 0.7f;
				const float alpha = (std::max)(streak * 0.75f, chip);
				const float shade = 25.0f + 80.0f * chip;
				Put(outRgba, x, y, static_cast<int>(shade), static_cast<int>(shade), static_cast<int>(shade), static_cast<int>(alpha * 255.0f));
			}
		}
	}
}

void Effects_MakeFlashTexture(std::vector<uint8_t>& outRgba)
{
	outRgba.assign(static_cast<size_t>(kEffectTextureSize) * kEffectTextureSize * 4, 0);
	const float centre = (kEffectTextureSize - 1) * 0.5f;
	for (int y = 0; y < kEffectTextureSize; ++y)
	{
		for (int x = 0; x < kEffectTextureSize; ++x)
		{
			const float dx = (x - centre) / centre;
			const float dy = (y - centre) / centre;
			const float radius = std::sqrt(dx * dx + dy * dy);
			// A hot core and a four point star: spikes are thin where either axis is near zero
			const float core = 1.0f - Smooth(0.0f, 0.5f, radius);
			const float spikeX = (1.0f - Smooth(0.0f, 0.12f, std::fabs(dy))) * (1.0f - Smooth(0.3f, 1.0f, std::fabs(dx)));
			const float spikeY = (1.0f - Smooth(0.0f, 0.12f, std::fabs(dx))) * (1.0f - Smooth(0.3f, 1.0f, std::fabs(dy)));
			const float intensity = std::clamp(core * core + (std::max)(spikeX, spikeY) * 0.9f, 0.0f, 1.0f);
			Put(outRgba, x, y, static_cast<int>(255.0f * intensity), static_cast<int>(215.0f * intensity), static_cast<int>(140.0f * intensity),
				static_cast<int>(255.0f * intensity));
		}
	}
}
