#include "AiCover.h"

#include <algorithm>
#include <cmath>

namespace
{
	constexpr int kRingCount = 4;
	constexpr float kRingFractions[kRingCount] = { 0.2f, 0.4f, 0.7f, 1.0f };
	constexpr int kMaxCandidates = 96;
	constexpr int kMaxVerified = 6; // spots checked for a way there, best first
	constexpr float kFloorSearch = 160.0f;

	struct Candidate
	{
		float spot[3];
		float score;
		bool hidden;
	};

	// Drops a point down onto the floor below it; false when there is none within reach or it is a slope
	bool Ground(const AiWorld& world, const float point[3], float out[3])
	{
		const float above[3] = { point[0], point[1], point[2] + 24.0f };
		const float below[3] = { point[0], point[1], point[2] - kFloorSearch };
		AiTrace trace;
		world.traceLine(world.user, above, below, trace);
		if (trace.startSolid || trace.allSolid || trace.fraction >= 1.0f || trace.normal[2] < 0.7f)
			return false;
		AiMath::Copy(out, trace.endPos);
		return true;
	}
}

CoverResult Cover_Find(const AiWorld& world, const NavGrid* grid, NavQuery* query, const CoverQuery& request)
{
	CoverResult result;
	if (!world.traceLine || !world.traceBox)
		return result;

	const float enemyEye[3] = { request.enemyFeet[0], request.enemyFeet[1], request.enemyFeet[2] + request.enemyEyeHeight };
	const float ownDistance = AiMath::Distance2D(request.position, request.enemyFeet);
	const NavConfig walkConfig = grid ? grid->config : NavConfig();

	Candidate candidates[kMaxCandidates];
	int count = 0;
	for (int ring = 0; ring < kRingCount && count < kMaxCandidates; ++ring)
	{
		const float radius = request.maxDistance * kRingFractions[ring];
		if (radius < request.minDistance)
			continue;
		for (int i = 0; i < request.directions && count < kMaxCandidates; ++i)
		{
			// The ring is turned a little each time so the spots of two rings do not line up
			const float yaw = (360.0f * static_cast<float>(i) + 11.0f * static_cast<float>(ring)) / static_cast<float>(request.directions);
			float direction[3];
			AiMath::YawVector(yaw, direction);
			const float raw[3] = { request.position[0] + direction[0] * radius, request.position[1] + direction[1] * radius, request.position[2] };
			float spot[3];
			if (!Ground(world, raw, spot))
				continue;
			const float eye[3] = { spot[0], spot[1], spot[2] + request.spotEyeHeight };
			const bool hidden = !Perception_LineClear(world, enemyEye, eye);
			const float enemyDistance = AiMath::Distance2D(spot, request.enemyFeet);
			const float trip = AiMath::Distance2D(spot, request.position);
			float score = 0.0f;
			if (hidden)
			{
				score = 4.0f;
				if (request.preference == CoverPreference::Near)
					score += 2.0f * (1.0f - std::min(1.0f, trip / request.maxDistance));
				else
					score += 1.5f * std::min(1.0f, enemyDistance / (request.maxDistance + ownDistance)) - 0.5f * std::min(1.0f, trip / request.maxDistance);
			}
			else if (request.allowOpenSpot && enemyDistance > ownDistance + 64.0f)
			{
				// No cover, but away: further from the enemy is better, and nothing beats a hiding place
				score = 1.0f + std::min(1.0f, enemyDistance / (request.maxDistance + ownDistance)) - 0.5f * std::min(1.0f, trip / request.maxDistance);
			}
			else
				continue;
			AiMath::Copy(candidates[count].spot, spot);
			candidates[count].score = score;
			candidates[count].hidden = hidden;
			++count;
		}
	}
	if (count == 0)
		return result;

	std::sort(candidates, candidates + count, [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
	for (int i = 0; i < count && i < kMaxVerified; ++i)
	{
		++result.candidatesTried;
		const Candidate& candidate = candidates[i];
		NavPath path;
		bool reachable = false;
		if (grid && query)
			reachable = query->FindPath(*grid, world, request.position, candidate.spot, path) == NavResult::Found && path.count > 0;
		else if (Nav_WalkClear(world, walkConfig, request.position, candidate.spot, 24.0f))
		{
			AiMath::Copy(path.points[0], candidate.spot);
			path.count = 1;
			reachable = true;
		}
		if (!reachable)
			continue;
		result.found = true;
		result.hidden = candidate.hidden;
		AiMath::Copy(result.spot, candidate.spot);
		result.path = path;
		return result;
	}
	return result;
}
