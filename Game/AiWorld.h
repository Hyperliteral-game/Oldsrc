#pragma once

// What the monster AI needs from the map: moving a box and a point through the solid parts of the
// world. The AI code only sees this table, so the tests can hand it a world made of a few boxes
// and the game fills it from the engine's traces (AiWorldFromEngine in Monster.cpp).
// Positions are world units; a monster's origin is the middle of the bottom of its box.

struct AiTrace
{
	bool allSolid = false;   // the whole move was inside solid
	bool startSolid = false; // it started inside solid
	float fraction = 1.0f;   // part of the move done before something stopped it, 1 = nothing hit
	float endPos[3] = {};
	float normal[3] = { 0.0f, 0.0f, 1.0f }; // surface that stopped it, facing the start
};

enum class AiContents
{
	Empty,
	Solid,  // the map, or sky
	Liquid, // water, slime or lava: monsters do not walk there
};

struct AiWorld
{
	void* user = nullptr;
	// mins and maxs are relative to the start and end positions
	void (*traceBox)(void* user, const float start[3], const float end[3], const float mins[3], const float maxs[3], AiTrace& out) = nullptr;
	// A point: what sight and shots are checked with
	void (*traceLine)(void* user, const float start[3], const float end[3], AiTrace& out) = nullptr;
	// What a point is inside, for finding floors cheaply; may be null (then every point counts as empty)
	AiContents (*pointContents)(void* user, const float point[3]) = nullptr;
};

// Small vector helpers shared by the AI sources
namespace AiMath
{
	constexpr float kPi = 3.14159265358979f;

	inline void Copy(float out[3], const float in[3]) { out[0] = in[0]; out[1] = in[1]; out[2] = in[2]; }
	inline void Set(float out[3], float x, float y, float z) { out[0] = x; out[1] = y; out[2] = z; }
	float Length(const float v[3]);
	float Length2D(const float v[3]);
	float Distance(const float a[3], const float b[3]);
	float Distance2D(const float a[3], const float b[3]);
	// Degrees in -180..180
	float NormalizeAngle(float degrees);
	// The yaw (degrees, 0 along +X, counter clockwise seen from above) of the direction from a to b
	float YawTo(const float from[3], const float to[3]);
	// Moves an angle towards a target by at most maxStep degrees
	float ApproachAngle(float current, float target, float maxStep);
	void YawVector(float yaw, float out[3]);
}
