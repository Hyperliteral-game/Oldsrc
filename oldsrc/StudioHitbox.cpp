#include "StudioHitbox.h"

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float kPi = 3.14159265358979f;

	// A ray with a NaN or infinite end would make every slab comparison false or meaningless
	bool RayIsFinite(const float start[3], const float end[3])
	{
		for (int i = 0; i < 3; ++i)
		{
			if (!std::isfinite(start[i]) || !std::isfinite(end[i]))
				return false;
		}
		return true;
	}

	struct Mat3
	{
		float m[3][3];
	};

	// The model's x axis is forward, y is left, z is up. Rows of the result are the world axes
	// each model axis points along (columns of the model-to-world rotation).
	Mat3 PlacementAxes(const float angles[3])
	{
		const float pitch = -angles[0] * (kPi / 180.0f); // positive model pitch raises the nose
		const float yaw = angles[1] * (kPi / 180.0f);
		const float roll = angles[2] * (kPi / 180.0f);
		const float sp = std::sin(pitch), cp = std::cos(pitch);
		const float sy = std::sin(yaw), cy = std::cos(yaw);
		const float sr = std::sin(roll), cr = std::cos(roll);
		const float forward[3] = { cp * cy, cp * sy, -sp };
		const float right[3] = { -sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp };
		const float up[3] = { cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp };
		Mat3 axes;
		for (int row = 0; row < 3; ++row)
		{
			axes.m[row][0] = forward[row];
			axes.m[row][1] = -right[row];
			axes.m[row][2] = up[row];
		}
		return axes;
	}

	// False for a matrix that cannot be inverted (a bone scaled to nothing)
	bool Invert(const Mat3& a, Mat3& out)
	{
		const float c00 = a.m[1][1] * a.m[2][2] - a.m[1][2] * a.m[2][1];
		const float c01 = a.m[1][2] * a.m[2][0] - a.m[1][0] * a.m[2][2];
		const float c02 = a.m[1][0] * a.m[2][1] - a.m[1][1] * a.m[2][0];
		const float det = a.m[0][0] * c00 + a.m[0][1] * c01 + a.m[0][2] * c02;
		if (std::fabs(det) < 1e-12f)
			return false;
		const float inv = 1.0f / det;
		out.m[0][0] = c00 * inv;
		out.m[0][1] = (a.m[0][2] * a.m[2][1] - a.m[0][1] * a.m[2][2]) * inv;
		out.m[0][2] = (a.m[0][1] * a.m[1][2] - a.m[0][2] * a.m[1][1]) * inv;
		out.m[1][0] = c01 * inv;
		out.m[1][1] = (a.m[0][0] * a.m[2][2] - a.m[0][2] * a.m[2][0]) * inv;
		out.m[1][2] = (a.m[0][2] * a.m[1][0] - a.m[0][0] * a.m[1][2]) * inv;
		out.m[2][0] = c02 * inv;
		out.m[2][1] = (a.m[0][1] * a.m[2][0] - a.m[0][0] * a.m[2][1]) * inv;
		out.m[2][2] = (a.m[0][0] * a.m[1][1] - a.m[0][1] * a.m[1][0]) * inv;
		return true;
	}

	// Slab test of start + t * (end - start), t in [0, 1], against the box. On a hit: the entry
	// fraction (0 if it starts inside), and the axis and side of the face entered (axis -1 and
	// side 0 when it starts inside).
	bool SlabTest(const float mins[3], const float maxs[3], const float start[3], const float end[3],
		float& outFraction, int& outAxis, float& outSide)
	{
		float tEnter = 0.0f;
		float tLeave = 1.0f;
		int axis = -1;
		float side = 0.0f;
		for (int i = 0; i < 3; ++i)
		{
			const float d = end[i] - start[i];
			if (std::fabs(d) < 1e-9f)
			{
				if (start[i] < mins[i] || start[i] > maxs[i])
					return false;
				continue;
			}
			float t0 = (mins[i] - start[i]) / d;
			float t1 = (maxs[i] - start[i]) / d;
			// Entering through the min face when moving up the axis, through the max face when down
			float entrySide = -1.0f;
			if (t0 > t1)
			{
				std::swap(t0, t1);
				entrySide = 1.0f;
			}
			if (t0 > tEnter)
			{
				tEnter = t0;
				axis = i;
				side = entrySide;
			}
			tLeave = (std::min)(tLeave, t1);
			if (tEnter > tLeave)
				return false;
		}
		outFraction = tEnter;
		outAxis = axis;
		outSide = side;
		return true;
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

	void FillHit(const float start[3], const float end[3], float fraction, HitboxHit& out)
	{
		out.fraction = fraction;
		for (int i = 0; i < 3; ++i)
			out.point[i] = start[i] + (end[i] - start[i]) * fraction;
	}
}

void Hitbox_PlaceBones(const std::vector<StudioMatrix3x4>& modelBones, const float origin[3], const float angles[3], float scale,
	std::vector<StudioMatrix3x4>& outWorldBones)
{
	const Mat3 axes = PlacementAxes(angles);
	outWorldBones.resize(modelBones.size());
	for (size_t b = 0; b < modelBones.size(); ++b)
	{
		for (int row = 0; row < 3; ++row)
		{
			for (int column = 0; column < 4; ++column)
			{
				outWorldBones[b].m[row][column] = scale * (axes.m[row][0] * modelBones[b].m[0][column]
					+ axes.m[row][1] * modelBones[b].m[1][column] + axes.m[row][2] * modelBones[b].m[2][column]);
			}
			outWorldBones[b].m[row][3] += origin[row];
		}
	}
}

bool Hitbox_Trace(const StudioModelGS& model, const std::vector<StudioMatrix3x4>& worldBones,
	const float start[3], const float end[3], HitboxHit& out)
{
	if (!RayIsFinite(start, end))
		return false;
	bool found = false;
	HitboxHit best;
	for (size_t h = 0; h < model.hitboxes.size(); ++h)
	{
		const StudioHitboxGS& box = model.hitboxes[h];
		if (box.bone < 0 || static_cast<size_t>(box.bone) >= worldBones.size())
			continue;
		const StudioMatrix3x4& bone = worldBones[static_cast<size_t>(box.bone)];
		Mat3 rotation, inverse;
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c)
				rotation.m[r][c] = bone.m[r][c];
		if (!Invert(rotation, inverse))
			continue;
		float localStart[3], localEnd[3];
		for (int r = 0; r < 3; ++r)
		{
			float s = 0.0f, e = 0.0f;
			for (int c = 0; c < 3; ++c)
			{
				s += inverse.m[r][c] * (start[c] - bone.m[c][3]);
				e += inverse.m[r][c] * (end[c] - bone.m[c][3]);
			}
			localStart[r] = s;
			localEnd[r] = e;
		}
		const float mins[3] = { (std::min)(box.bbMin[0], box.bbMax[0]), (std::min)(box.bbMin[1], box.bbMax[1]), (std::min)(box.bbMin[2], box.bbMax[2]) };
		const float maxs[3] = { (std::max)(box.bbMin[0], box.bbMax[0]), (std::max)(box.bbMin[1], box.bbMax[1]), (std::max)(box.bbMin[2], box.bbMax[2]) };
		float fraction = 0.0f;
		int axis = -1;
		float side = 0.0f;
		if (!SlabTest(mins, maxs, localStart, localEnd, fraction, axis, side))
			continue;
		if (found && fraction >= best.fraction)
			continue;

		found = true;
		best.hitbox = static_cast<int>(h);
		best.group = box.group;
		FillHit(start, end, fraction, best);
		if (axis < 0)
		{
			// Started inside the box: the surface faces back along the ray
			for (int i = 0; i < 3; ++i)
				best.normal[i] = start[i] - end[i];
		}
		else
		{
			// A normal moves with the inverse transpose of the matrix: n_world[c] = sum_r inverse[r][c] * n_local[r]
			for (int c = 0; c < 3; ++c)
				best.normal[c] = inverse.m[axis][c] * side;
		}
		Normalize(best.normal);
	}
	if (found)
		out = best;
	return found;
}

bool Hitbox_TraceBox(const float mins[3], const float maxs[3], const float start[3], const float end[3], HitboxHit& out)
{
	if (!RayIsFinite(start, end))
		return false;
	float fraction = 0.0f;
	int axis = -1;
	float side = 0.0f;
	if (!SlabTest(mins, maxs, start, end, fraction, axis, side))
		return false;
	HitboxHit hit;
	FillHit(start, end, fraction, hit);
	if (axis < 0)
	{
		for (int i = 0; i < 3; ++i)
			hit.normal[i] = start[i] - end[i];
	}
	else
	{
		hit.normal[axis] = side;
	}
	Normalize(hit.normal);
	out = hit;
	return true;
}
