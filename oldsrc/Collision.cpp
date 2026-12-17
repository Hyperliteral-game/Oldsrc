#include "Collision.h"

#include <cmath>

const float kCollisionHullMins[BSP_MAX_HULLS][3] =
{
	{ 0.0f, 0.0f, 0.0f },
	{ -16.0f, -16.0f, -36.0f },
	{ -32.0f, -32.0f, -32.0f },
	{ -16.0f, -16.0f, -18.0f },
};

const float kCollisionHullMaxs[BSP_MAX_HULLS][3] =
{
	{ 0.0f, 0.0f, 0.0f },
	{ 16.0f, 16.0f, 36.0f },
	{ 32.0f, 32.0f, 32.0f },
	{ 16.0f, 16.0f, 18.0f },
};

namespace
{
	constexpr float kPi = 3.14159265358979f;
	// A corrupt map could make the recursion loop through shared nodes; no real tree is deeper
	constexpr int kMaxDepth = 1024;

	// One hull of one brush model. Hull 0 is the render tree (nodes whose leaf children carry
	// the contents), hulls 1..3 are clipnodes whose negative children are contents directly.
	struct Hull
	{
		const BspFile* bsp = nullptr;
		int index = 0;
		int32_t head = 0;
	};

	bool IsNode(const Hull& hull, int32_t num)
	{
		if (num < 0)
			return false;
		return hull.index == 0 ? static_cast<size_t>(num) < hull.bsp->nodes.size() : static_cast<size_t>(num) < hull.bsp->clipNodes.size();
	}

	// Contents of a negative child reference: a leaf in hull 0, the contents value elsewhere.
	// Out of range references count as solid, so a broken map cannot be walked out of.
	int32_t ChildContents(const Hull& hull, int32_t num)
	{
		if (hull.index != 0)
			return num;
		const size_t leaf = static_cast<size_t>(-(num + 1));
		return leaf < hull.bsp->leafs.size() ? hull.bsp->leafs[leaf].contents : BSP_CONTENTS_SOLID;
	}

	const BspPlane* NodePlane(const Hull& hull, int32_t num, int32_t children[2])
	{
		int32_t planeNum = 0;
		if (hull.index == 0)
		{
			const BspNode& node = hull.bsp->nodes[static_cast<size_t>(num)];
			planeNum = node.planeNum;
			children[0] = node.children[0];
			children[1] = node.children[1];
		}
		else
		{
			const BspClipNode& node = hull.bsp->clipNodes[static_cast<size_t>(num)];
			planeNum = node.planeNum;
			children[0] = node.children[0];
			children[1] = node.children[1];
		}
		if (planeNum < 0 || static_cast<size_t>(planeNum) >= hull.bsp->planes.size())
			return nullptr;
		return &hull.bsp->planes[static_cast<size_t>(planeNum)];
	}

	float PlaneDistance(const BspPlane& plane, const float p[3])
	{
		// Axial planes skip the dot product, as the engine's own point classification does
		if (plane.type < 3)
			return p[plane.type] - plane.dist;
		return plane.normal.x * p[0] + plane.normal.y * p[1] + plane.normal.z * p[2] - plane.dist;
	}

	int32_t PointContents(const Hull& hull, int32_t num, const float p[3])
	{
		for (int depth = 0; depth < kMaxDepth; ++depth)
		{
			if (num < 0)
				return ChildContents(hull, num);
			if (!IsNode(hull, num))
				return BSP_CONTENTS_SOLID;
			int32_t children[2];
			const BspPlane* plane = NodePlane(hull, num, children);
			if (!plane)
				return BSP_CONTENTS_SOLID;
			num = PlaneDistance(*plane, p) < 0.0f ? children[1] : children[0];
		}
		return BSP_CONTENTS_SOLID;
	}

	// GoldSrc's SV_RecursiveHullCheck. Walks the segment p1..p2 (fractions p1f..p2f of the whole
	// move) down the tree, splitting it at node planes, and stops at the first point where the
	// far side of a plane is solid. Returns false once the impact is found.
	bool RecursiveHullCheck(const Hull& hull, int32_t num, float p1f, float p2f, const float p1[3], const float p2[3], CollisionTrace& trace, int depth)
	{
		if (num < 0 || depth >= kMaxDepth || !IsNode(hull, num))
		{
			const int32_t contents = num < 0 ? ChildContents(hull, num) : BSP_CONTENTS_SOLID;
			if (contents != BSP_CONTENTS_SOLID)
			{
				trace.allSolid = false;
				if (contents == BSP_CONTENTS_EMPTY)
					trace.inOpen = true;
				else
					trace.inWater = true;
			}
			else
			{
				trace.startSolid = true;
			}
			return true;
		}

		int32_t children[2];
		const BspPlane* plane = NodePlane(hull, num, children);
		if (!plane)
		{
			trace.startSolid = true;
			return true;
		}
		const float t1 = PlaneDistance(*plane, p1);
		const float t2 = PlaneDistance(*plane, p2);
		if (t1 >= 0.0f && t2 >= 0.0f)
			return RecursiveHullCheck(hull, children[0], p1f, p2f, p1, p2, trace, depth + 1);
		if (t1 < 0.0f && t2 < 0.0f)
			return RecursiveHullCheck(hull, children[1], p1f, p2f, p1, p2, trace, depth + 1);

		// Put the crossing point DIST_EPSILON on the near side of the plane
		float frac = t1 < 0.0f ? (t1 + COLLISION_DIST_EPSILON) / (t1 - t2) : (t1 - COLLISION_DIST_EPSILON) / (t1 - t2);
		frac = frac < 0.0f ? 0.0f : (frac > 1.0f ? 1.0f : frac);
		float midf = p1f + (p2f - p1f) * frac;
		float mid[3];
		for (int i = 0; i < 3; ++i)
			mid[i] = p1[i] + frac * (p2[i] - p1[i]);

		const int side = t1 < 0.0f ? 1 : 0;
		// Move up to the node
		if (!RecursiveHullCheck(hull, children[side], p1f, midf, p1, mid, trace, depth + 1))
			return false;

		// Go past it when the other side is not solid at the crossing point
		if (PointContents(hull, children[side ^ 1], mid) != BSP_CONTENTS_SOLID)
			return RecursiveHullCheck(hull, children[side ^ 1], midf, p2f, mid, p2, trace, depth + 1);

		if (trace.allSolid)
			return false; // never got out of the solid area

		// The other side is solid: this plane is what was hit, facing the side the move came from
		const float sign = side ? -1.0f : 1.0f;
		trace.planeNormal[0] = plane->normal.x * sign;
		trace.planeNormal[1] = plane->normal.y * sign;
		trace.planeNormal[2] = plane->normal.z * sign;
		trace.planeDist = plane->dist * sign;

		// Float rounding can leave the backed-off point inside solid on a sharp corner; step back
		// along the move until it is out, as GoldSrc does
		while (PointContents(hull, hull.head, mid) == BSP_CONTENTS_SOLID)
		{
			frac -= 0.1f;
			if (frac < 0.0f)
			{
				trace.fraction = midf;
				for (int i = 0; i < 3; ++i)
					trace.endPos[i] = mid[i];
				return false;
			}
			midf = p1f + (p2f - p1f) * frac;
			for (int i = 0; i < 3; ++i)
				mid[i] = p1[i] + frac * (p2[i] - p1[i]);
		}

		trace.fraction = midf;
		for (int i = 0; i < 3; ++i)
			trace.endPos[i] = mid[i];
		return false;
	}

	bool MakeHull(const BspFile& bsp, size_t model, int hullIndex, Hull& out)
	{
		if (model >= bsp.models.size() || hullIndex < 0 || hullIndex >= BSP_MAX_HULLS)
			return false;
		out.bsp = &bsp;
		out.index = hullIndex;
		out.head = bsp.models[model].headNode[hullIndex];
		return true;
	}

	bool HasAngles(const float angles[3])
	{
		return angles[0] != 0.0f || angles[1] != 0.0f || angles[2] != 0.0f;
	}

	// World space to a rotated brush model's space: x along its forward, y along its left
	// (-right), z along its up, the same basis MapRender draws it with
	void ToModelSpace(const float forward[3], const float right[3], const float up[3], const float in[3], float out[3])
	{
		out[0] = in[0] * forward[0] + in[1] * forward[1] + in[2] * forward[2];
		out[1] = -(in[0] * right[0] + in[1] * right[1] + in[2] * right[2]);
		out[2] = in[0] * up[0] + in[1] * up[1] + in[2] * up[2];
	}
}

void Collision_AngleVectors(const float angles[3], float forward[3], float right[3], float up[3])
{
	const float pitch = angles[0] * (kPi / 180.0f);
	const float yaw = angles[1] * (kPi / 180.0f);
	const float roll = angles[2] * (kPi / 180.0f);
	const float sp = std::sin(pitch), cp = std::cos(pitch);
	const float sy = std::sin(yaw), cy = std::cos(yaw);
	const float sr = std::sin(roll), cr = std::cos(roll);

	forward[0] = cp * cy;
	forward[1] = cp * sy;
	forward[2] = -sp;
	right[0] = -sr * sp * cy + cr * sy;
	right[1] = -sr * sp * sy - cr * cy;
	right[2] = -sr * cp;
	up[0] = cr * sp * cy + sr * sy;
	up[1] = cr * sp * sy - sr * cy;
	up[2] = cr * cp;
}

int32_t Collision_HullPointContents(const BspFile& bsp, size_t model, int hull, const float point[3])
{
	Hull h;
	if (!MakeHull(bsp, model, hull, h))
		return BSP_CONTENTS_EMPTY;
	return PointContents(h, h.head, point);
}

void Collision_TraceSolid(const BspFile& bsp, const CollisionSolid& solid, int hull, const float start[3], const float end[3], CollisionTrace& out)
{
	out = CollisionTrace();
	out.fraction = 1.0f;
	out.allSolid = true;
	for (int i = 0; i < 3; ++i)
		out.endPos[i] = end[i];

	Hull h;
	if (!MakeHull(bsp, solid.model, hull, h))
	{
		out.allSolid = false;
		out.inOpen = true;
		return;
	}

	float startLocal[3], endLocal[3];
	for (int i = 0; i < 3; ++i)
	{
		startLocal[i] = start[i] - solid.origin[i];
		endLocal[i] = end[i] - solid.origin[i];
	}
	const bool rotated = HasAngles(solid.angles);
	float forward[3], right[3], up[3];
	if (rotated)
	{
		Collision_AngleVectors(solid.angles, forward, right, up);
		const float s[3] = { startLocal[0], startLocal[1], startLocal[2] };
		const float e[3] = { endLocal[0], endLocal[1], endLocal[2] };
		ToModelSpace(forward, right, up, s, startLocal);
		ToModelSpace(forward, right, up, e, endLocal);
	}

	RecursiveHullCheck(h, h.head, 0.0f, 1.0f, startLocal, endLocal, out, 0);

	if (out.allSolid)
		out.startSolid = true;
	if (out.startSolid)
		out.fraction = 0.0f;

	if (out.fraction < 1.0f)
	{
		if (rotated)
		{
			// The plane back to world space: the transpose of the model basis
			const float n[3] = { out.planeNormal[0], out.planeNormal[1], out.planeNormal[2] };
			for (int i = 0; i < 3; ++i)
				out.planeNormal[i] = n[0] * forward[i] - n[1] * right[i] + n[2] * up[i];
		}
		// The plane's distance in world space: the model's plane moved by the placed origin
		out.planeDist += out.planeNormal[0] * solid.origin[0] + out.planeNormal[1] * solid.origin[1] + out.planeNormal[2] * solid.origin[2];
		for (int i = 0; i < 3; ++i)
			out.endPos[i] = start[i] + out.fraction * (end[i] - start[i]);
	}
}

void Collision_Trace(const BspFile& bsp, const CollisionSolid* solids, size_t solidCount, int hull,
	const float start[3], const float end[3], CollisionTrace& out)
{
	out = CollisionTrace();
	for (int i = 0; i < 3; ++i)
		out.endPos[i] = end[i];
	out.inOpen = true;

	for (size_t s = 0; s < solidCount; ++s)
	{
		CollisionTrace trace;
		Collision_TraceSolid(bsp, solids[s], hull, start, end, trace);
		// The nearest hit wins, as does a solid the move starts in: GoldSrc's PM_PlayerTrace takes
		// it even when an earlier solid already stopped the move at fraction 0, and keeps
		// startSolid once any solid had it, so being inside one solid is never hidden by
		// touching another
		if (trace.allSolid || trace.startSolid || trace.fraction < out.fraction)
		{
			const bool startedSolid = out.startSolid;
			out = trace;
			out.startSolid = out.startSolid || startedSolid;
			out.hitSolid = static_cast<int32_t>(s);
		}
	}
}

int32_t Collision_PointContents(const BspFile& bsp, const CollisionSolid* solids, size_t solidCount, int hull, const float point[3])
{
	int32_t world = BSP_CONTENTS_EMPTY;
	for (size_t s = 0; s < solidCount; ++s)
	{
		float local[3];
		for (int i = 0; i < 3; ++i)
			local[i] = point[i] - solids[s].origin[i];
		if (HasAngles(solids[s].angles))
		{
			float forward[3], right[3], up[3];
			Collision_AngleVectors(solids[s].angles, forward, right, up);
			const float p[3] = { local[0], local[1], local[2] };
			ToModelSpace(forward, right, up, p, local);
		}
		const int32_t contents = Collision_HullPointContents(bsp, solids[s].model, hull, local);
		if (contents == BSP_CONTENTS_SOLID)
			return contents;
		if (s == 0)
			world = contents;
	}
	return world;
}

int Collision_HullForBox(const float mins[3], const float maxs[3], float outOffset[3])
{
	const float sizeX = maxs[0] - mins[0];
	const float sizeZ = maxs[2] - mins[2];
	int hull = COLLISION_HULL_LARGE;
	if (sizeX <= 8.0f)
		hull = COLLISION_HULL_POINT;
	else if (sizeX <= 36.0f)
		hull = sizeZ <= 36.0f ? COLLISION_HULL_CROUCHING : COLLISION_HULL_STANDING;

	for (int i = 0; i < 3; ++i)
		outOffset[i] = hull == COLLISION_HULL_POINT ? 0.0f : mins[i] - kCollisionHullMins[hull][i];
	return hull;
}
