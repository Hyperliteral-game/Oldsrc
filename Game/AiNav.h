#pragma once

#include "AiWorld.h"

#include <cstdint>
#include <vector>

// Walking paths over the map. The graph is built by the game from the map's own collision hulls
// (through AiWorld::traceBox): a grid of columns is scanned from the top down, every floor a
// monster of the configured size can stand on becomes a node, and two neighbouring nodes are
// linked when a box can walk between them, stepping up or down within limits. Paths are found
// with A* and then straightened wherever a walk in a straight line is clear. Built once per
// map; doors and other things that move are not part of it (a path through a closed door is
// found and the monster then waits at it).

constexpr int kNavDirections = 8;
// Neighbour order of NavNode::edges: E, NE, N, NW, W, SW, S, SE
extern const int kNavDirX[kNavDirections];
extern const int kNavDirY[kNavDirections];

struct NavConfig
{
	float mins[3] = { -16.0f, -16.0f, 0.0f }; // the box that must fit, relative to the monster's origin
	float maxs[3] = { 16.0f, 16.0f, 72.0f };
	float cellSize = 16.0f;       // distance between columns; grows if the map would need too many
	float stepHeight = 18.0f;     // what a monster steps up without jumping
	float maxDrop = 64.0f;        // how far down it walks off an edge (one way)
	float minFloorNormalZ = 0.7f; // flatter than this is a slope it slides on
	int maxColumns = 120000;
	int maxLayers = 6;            // floors above each other in one column
	float scanStride = 24.0f;     // vertical step when looking for open space
};

struct NavNode
{
	float position[3] = {};        // where the monster's origin stands
	int edges[kNavDirections] = { -1, -1, -1, -1, -1, -1, -1, -1 }; // node index per direction, -1 none
};

struct NavBuildStats
{
	int columns = 0;
	int nodes = 0;
	int edges = 0;
	int traces = 0;
	float cellSize = 0.0f;
	double milliseconds = 0.0;
};

struct NavGrid
{
	NavConfig config;
	float cell = 16.0f;
	float origin[2] = {};
	int columnsX = 0;
	int columnsY = 0;
	std::vector<NavNode> nodes;
	std::vector<int> columnStart; // columnsX * columnsY + 1: nodes of a column are [start[c], start[c + 1])
	NavBuildStats stats;
	bool built = false;

	void Clear();
	int ColumnIndex(int ix, int iy) const { return iy * columnsX + ix; }
};

// Scans the box bounds (world coordinates, from the world's bounding box). False when the bounds
// are empty or the world cannot trace. Replaces what the grid held.
bool Nav_Build(NavGrid& grid, const AiWorld& world, const float boundsMin[3], const float boundsMax[3], const NavConfig& config);

// The node nearest to a position (an origin: feet), or -1. Nodes more than maxHeightDifference
// above or below, or more than a few cells away, are ignored.
int Nav_FindNode(const NavGrid& grid, const float position[3], float maxHeightDifference = 48.0f);

// Whether a monster standing at "from" can walk in a straight line to "to": no wall in the way,
// steps no higher than stepHeight, no drop beyond maxDrop, and it ends within tolerance of the
// height of "to". Used for edges, path straightening and by monsters to cut corners.
bool Nav_WalkClear(const AiWorld& world, const NavConfig& config, const float from[3], const float to[3], float heightTolerance = 4.0f);

constexpr int kNavMaxPathPoints = 128;

struct NavPath
{
	int count = 0;
	float points[kNavMaxPathPoints][3] = {};
	bool partial = false; // the real path is longer than the points kept: ask again on arrival
};

enum class NavResult
{
	Found,
	NoStart,  // no node near the start
	NoGoal,   // no node near the goal
	NoPath,   // the two are not connected
	Budget,   // gave up after expanding too many nodes
};

// Reusable A* scratch space, so a query does not allocate (after the first one on a grid)
class NavQuery
{
public:
	// Finds a path from "from" to "to" (origins), straightened where a straight walk is clear. The
	// path does not repeat "from". outPath is empty unless the result is Found.
	NavResult FindPath(const NavGrid& grid, const AiWorld& world, const float from[3], const float to[3], NavPath& outPath);
	int LastExpanded() const { return expanded; }
	int MaxExpansions = 40000;

private:
	struct Open
	{
		float f;
		int node;
	};
	std::vector<float> g;
	std::vector<int> parent;
	std::vector<uint32_t> stamp;
	std::vector<Open> heap;
	std::vector<int> raw;
	uint32_t current = 0;
	int expanded = 0;
};

const char* Nav_ResultName(NavResult result);
