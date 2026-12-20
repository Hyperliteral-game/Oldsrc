#include "AiNav.h"

#include <algorithm>
#include <chrono>
#include <cmath>

const int kNavDirX[kNavDirections] = { 1, 1, 0, -1, -1, -1, 0, 1 };
const int kNavDirY[kNavDirections] = { 0, 1, 1, 1, 0, -1, -1, -1 };

namespace
{
	void Trace(const AiWorld& world, const NavConfig& config, const float a[3], const float b[3], AiTrace& out, int* counter)
	{
		if (counter)
			++*counter;
		world.traceBox(world.user, a, b, config.mins, config.maxs, out);
	}

	// A floor under (x, y) at or below z: the origin height a monster would stand at. Used by the
	// scan and by the walking test.
	bool FindFloor(const AiWorld& world, const NavConfig& config, float x, float y, float fromZ, float toZ, float& outZ, int* counter)
	{
		const float start[3] = { x, y, fromZ };
		const float end[3] = { x, y, toZ };
		AiTrace trace;
		Trace(world, config, start, end, trace, counter);
		if (trace.allSolid || trace.startSolid || trace.fraction >= 1.0f || trace.normal[2] < config.minFloorNormalZ)
			return false;
		outZ = trace.endPos[2];
		return true;
	}

	bool WalkClearCounted(const AiWorld& world, const NavConfig& config, const float from[3], const float to[3], float tolerance, int* counter)
	{
		const float dx = to[0] - from[0];
		const float dy = to[1] - from[1];
		const float length = std::sqrt(dx * dx + dy * dy);
		const int steps = std::max(1, static_cast<int>(std::ceil(length / std::max(config.cellSize, 4.0f))));
		float current[3] = { from[0], from[1], from[2] };
		for (int i = 1; i <= steps; ++i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(steps);
			const float x = from[0] + dx * t;
			const float y = from[1] + dy * t;
			// Up first (as far as a step and the ceiling allow), then across, then down onto the floor
			const float lifted[3] = { current[0], current[1], current[2] + config.stepHeight };
			AiTrace up;
			Trace(world, config, current, lifted, up, counter);
			if (up.allSolid || up.startSolid)
				return false;
			const float topZ = up.endPos[2];
			const float across0[3] = { current[0], current[1], topZ };
			const float across1[3] = { x, y, topZ };
			AiTrace across;
			Trace(world, config, across0, across1, across, counter);
			if (across.allSolid || across.startSolid || across.fraction < 1.0f)
				return false;
			float floorZ = 0.0f;
			if (!FindFloor(world, config, x, y, topZ, current[2] - config.maxDrop, floorZ, counter))
				return false;
			current[0] = x;
			current[1] = y;
			current[2] = floorZ;
		}
		return std::fabs(current[2] - to[2]) <= tolerance;
	}

	bool Liquid(const AiWorld& world, const float point[3])
	{
		return world.pointContents && world.pointContents(world.user, point) == AiContents::Liquid;
	}
}

void NavGrid::Clear()
{
	nodes.clear();
	columnStart.clear();
	columnsX = columnsY = 0;
	stats = NavBuildStats();
	built = false;
}

bool Nav_WalkClear(const AiWorld& world, const NavConfig& config, const float from[3], const float to[3], float heightTolerance)
{
	if (!world.traceBox)
		return false;
	return WalkClearCounted(world, config, from, to, heightTolerance, nullptr);
}

bool Nav_Build(NavGrid& grid, const AiWorld& world, const float boundsMin[3], const float boundsMax[3], const NavConfig& config)
{
	grid.Clear();
	if (!world.traceBox)
		return false;
	for (int i = 0; i < 3; ++i)
	{
		if (!std::isfinite(boundsMin[i]) || !std::isfinite(boundsMax[i]) || boundsMax[i] <= boundsMin[i])
			return false;
	}
	const auto started = std::chrono::steady_clock::now();
	grid.config = config;
	// The grid has to stay a size the scan finishes quickly on: a bigger map gets bigger cells
	float cell = std::max(config.cellSize, 4.0f);
	const float width = boundsMax[0] - boundsMin[0];
	const float depth = boundsMax[1] - boundsMin[1];
	while ((width / cell + 1.0f) * (depth / cell + 1.0f) > static_cast<float>(config.maxColumns))
		cell *= 1.25f;
	grid.cell = cell;
	grid.config.cellSize = cell;
	grid.origin[0] = boundsMin[0];
	grid.origin[1] = boundsMin[1];
	grid.columnsX = std::max(1, static_cast<int>(std::ceil(width / cell)));
	grid.columnsY = std::max(1, static_cast<int>(std::ceil(depth / cell)));
	const size_t columnCount = static_cast<size_t>(grid.columnsX) * static_cast<size_t>(grid.columnsY);
	grid.columnStart.assign(columnCount + 1, 0);
	int traces = 0;

	const float boxCenter = (config.mins[2] + config.maxs[2]) * 0.5f;
	const float stride = std::max(config.scanStride, 8.0f);
	const float bottom = boundsMin[2] - 8.0f;
	for (int iy = 0; iy < grid.columnsY; ++iy)
	{
		for (int ix = 0; ix < grid.columnsX; ++ix)
		{
			const float x = grid.origin[0] + (static_cast<float>(ix) + 0.5f) * cell;
			const float y = grid.origin[1] + (static_cast<float>(iy) + 0.5f) * cell;
			grid.columnStart[static_cast<size_t>(grid.ColumnIndex(ix, iy))] = static_cast<int>(grid.nodes.size());
			// Start with the box's top just under the map's ceiling: a floor with barely room to stand on
			// would fall between two strides if the scan started higher than it needs to.
			float z = std::max(boundsMin[2], boundsMax[2] - config.maxs[2] - 1.0f);
			int layers = 0;
			while (z > bottom && layers < config.maxLayers)
			{
				// A cheap look at the middle of the box first: most of a column is solid or sky
				if (world.pointContents)
				{
					const float probe[3] = { x, y, z + boxCenter };
					if (world.pointContents(world.user, probe) != AiContents::Empty)
					{
						z -= stride;
						continue;
					}
				}
				const float start[3] = { x, y, z };
				const float end[3] = { x, y, bottom - 64.0f };
				AiTrace trace;
				Trace(world, config, start, end, trace, &traces);
				if (trace.allSolid || trace.startSolid)
				{
					z -= stride;
					continue;
				}
				if (trace.fraction >= 1.0f)
					break; // nothing to stand on below
				const float floorZ = trace.endPos[2];
				const float standing[3] = { x, y, floorZ };
				if (trace.normal[2] >= config.minFloorNormalZ && !Liquid(world, standing))
				{
					NavNode node;
					node.position[0] = x;
					node.position[1] = y;
					node.position[2] = floorZ;
					grid.nodes.push_back(node);
					++layers;
				}
				// Anything under this floor has to fit a whole box below the surface
				z = floorZ - (config.maxs[2] - config.mins[2]);
			}
		}
	}
	grid.columnStart[columnCount] = static_cast<int>(grid.nodes.size());

	// Edges: each pair of neighbouring columns is tested once per direction pair
	int edgeCount = 0;
	for (int iy = 0; iy < grid.columnsY; ++iy)
	{
		for (int ix = 0; ix < grid.columnsX; ++ix)
		{
			const int column = grid.ColumnIndex(ix, iy);
			for (int d = 0; d < 4; ++d) // E, NE, N, NW: the other four are their reverse
			{
				const int nx = ix + kNavDirX[d];
				const int ny = iy + kNavDirY[d];
				if (nx < 0 || ny < 0 || nx >= grid.columnsX || ny >= grid.columnsY)
					continue;
				const int other = grid.ColumnIndex(nx, ny);
				for (int a = grid.columnStart[column]; a < grid.columnStart[column + 1]; ++a)
				{
					for (int b = grid.columnStart[other]; b < grid.columnStart[other + 1]; ++b)
					{
						NavNode& na = grid.nodes[static_cast<size_t>(a)];
						NavNode& nb = grid.nodes[static_cast<size_t>(b)];
						const float dz = nb.position[2] - na.position[2];
						if (std::fabs(dz) > std::max(config.stepHeight, config.maxDrop) + 0.5f)
							continue;
						if (WalkClearCounted(world, grid.config, na.position, nb.position, 2.0f, &traces))
						{
							na.edges[d] = b;
							++edgeCount;
						}
						if (WalkClearCounted(world, grid.config, nb.position, na.position, 2.0f, &traces))
						{
							nb.edges[(d + 4) % kNavDirections] = a;
							++edgeCount;
						}
					}
				}
			}
		}
	}

	grid.built = true;
	grid.stats.columns = static_cast<int>(columnCount);
	grid.stats.nodes = static_cast<int>(grid.nodes.size());
	grid.stats.edges = edgeCount;
	grid.stats.traces = traces;
	grid.stats.cellSize = cell;
	grid.stats.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
	return true;
}

int Nav_FindNode(const NavGrid& grid, const float position[3], float maxHeightDifference)
{
	if (!grid.built || grid.nodes.empty())
		return -1;
	const int cx = static_cast<int>(std::floor((position[0] - grid.origin[0]) / grid.cell));
	const int cy = static_cast<int>(std::floor((position[1] - grid.origin[1]) / grid.cell));
	int best = -1;
	float bestCost = 1.0e30f;
	// Rings of columns around the position; a ring further out can only win by being closer, which
	// it cannot be once something was found one ring nearer, so the search stops a ring later.
	int foundRing = -1;
	for (int ring = 0; ring <= 4; ++ring)
	{
		if (foundRing >= 0 && ring > foundRing + 1)
			break;
		for (int dy = -ring; dy <= ring; ++dy)
		{
			for (int dx = -ring; dx <= ring; ++dx)
			{
				if (std::max(std::abs(dx), std::abs(dy)) != ring)
					continue;
				const int ix = cx + dx;
				const int iy = cy + dy;
				if (ix < 0 || iy < 0 || ix >= grid.columnsX || iy >= grid.columnsY)
					continue;
				const int column = grid.ColumnIndex(ix, iy);
				for (int n = grid.columnStart[column]; n < grid.columnStart[column + 1]; ++n)
				{
					const float* p = grid.nodes[static_cast<size_t>(n)].position;
					const float dz = p[2] - position[2];
					if (std::fabs(dz) > maxHeightDifference)
						continue;
					const float ddx = p[0] - position[0];
					const float ddy = p[1] - position[1];
					const float cost = ddx * ddx + ddy * ddy + 4.0f * dz * dz;
					if (cost < bestCost)
					{
						bestCost = cost;
						best = n;
						foundRing = foundRing < 0 ? ring : foundRing;
					}
				}
			}
		}
	}
	return best;
}

NavResult NavQuery::FindPath(const NavGrid& grid, const AiWorld& world, const float from[3], const float to[3], NavPath& outPath)
{
	outPath.count = 0;
	outPath.partial = false;
	expanded = 0;
	const int start = Nav_FindNode(grid, from);
	if (start < 0)
		return NavResult::NoStart;
	const int goal = Nav_FindNode(grid, to);
	if (goal < 0)
		return NavResult::NoGoal;

	const size_t count = grid.nodes.size();
	if (stamp.size() != count)
	{
		g.assign(count, 0.0f);
		parent.assign(count, -1);
		stamp.assign(count, 0);
		current = 0;
	}
	if (++current == 0)
	{
		std::fill(stamp.begin(), stamp.end(), 0u);
		current = 1;
	}
	heap.clear();
	auto heuristic = [&](int node)
		{
			const float* p = grid.nodes[static_cast<size_t>(node)].position;
			const float* q = grid.nodes[static_cast<size_t>(goal)].position;
			return AiMath::Distance(p, q);
		};
	auto later = [](const Open& a, const Open& b) { return a.f > b.f; };
	g[static_cast<size_t>(start)] = 0.0f;
	parent[static_cast<size_t>(start)] = -1;
	stamp[static_cast<size_t>(start)] = current;
	heap.push_back({ heuristic(start), start });
	bool found = false;
	while (!heap.empty())
	{
		std::pop_heap(heap.begin(), heap.end(), later);
		const Open top = heap.back();
		heap.pop_back();
		const int node = top.node;
		const float nodeG = g[static_cast<size_t>(node)];
		if (top.f > nodeG + heuristic(node) + 1e-3f)
			continue; // an older, worse entry for a node that was reached again more cheaply
		if (node == goal)
		{
			found = true;
			break;
		}
		if (++expanded > MaxExpansions)
			return NavResult::Budget;
		const NavNode& n = grid.nodes[static_cast<size_t>(node)];
		for (int d = 0; d < kNavDirections; ++d)
		{
			const int next = n.edges[d];
			if (next < 0)
				continue;
			const float* np = grid.nodes[static_cast<size_t>(next)].position;
			float cost = AiMath::Distance(n.position, np);
			// Drops are allowed but not free: a flat route of similar length is better
			if (np[2] < n.position[2] - grid.config.stepHeight)
				cost += 24.0f;
			const float candidate = nodeG + cost;
			if (stamp[static_cast<size_t>(next)] == current && g[static_cast<size_t>(next)] <= candidate)
				continue;
			stamp[static_cast<size_t>(next)] = current;
			g[static_cast<size_t>(next)] = candidate;
			parent[static_cast<size_t>(next)] = node;
			heap.push_back({ candidate + heuristic(next), next });
			std::push_heap(heap.begin(), heap.end(), later);
		}
	}
	if (!found)
		return NavResult::NoPath;

	raw.clear();
	for (int node = goal; node >= 0; node = parent[static_cast<size_t>(node)])
		raw.push_back(node);
	std::reverse(raw.begin(), raw.end());

	// Straighten: from where the monster stands, jump to the furthest of the next nodes it can
	// walk to in a line, and repeat from there
	// A line that only just clears a corner is walked with some slack by a monster that turns and
	// slides, and it catches on the corner. So the straightening tests with a box a little wider.
	constexpr int kLookahead = 12;
	constexpr float kCornerMargin = 6.0f;
	NavConfig wide = grid.config;
	for (int axis = 0; axis < 2; ++axis)
	{
		wide.mins[axis] -= kCornerMargin;
		wide.maxs[axis] += kCornerMargin;
	}
	float anchor[3] = { from[0], from[1], from[2] };
	size_t i = 0;
	while (i < raw.size())
	{
		size_t chosen = i;
		const size_t limit = std::min(raw.size() - 1, i + kLookahead);
		for (size_t k = limit; k > i; --k)
		{
			if (Nav_WalkClear(world, wide, anchor, grid.nodes[static_cast<size_t>(raw[k])].position, 4.0f))
			{
				chosen = k;
				break;
			}
		}
		const float* point = grid.nodes[static_cast<size_t>(raw[chosen])].position;
		if (outPath.count >= kNavMaxPathPoints)
		{
			outPath.partial = true;
			break;
		}
		AiMath::Copy(outPath.points[outPath.count++], point);
		AiMath::Copy(anchor, point);
		i = chosen + 1;
	}
	return NavResult::Found;
}

const char* Nav_ResultName(NavResult result)
{
	switch (result)
	{
	case NavResult::Found: return "found";
	case NavResult::NoStart: return "no start node";
	case NavResult::NoGoal: return "no goal node";
	case NavResult::NoPath: return "no path";
	case NavResult::Budget: return "search budget used up";
	}
	return "?";
}
