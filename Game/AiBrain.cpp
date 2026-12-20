#include "AiBrain.h"

#include <algorithm>

namespace
{
	constexpr int kIntentCount = kBrainIntentCount;

	void SetMood(BrainState& state, Mood mood, double now, BrainDecision& decision)
	{
		if (state.mood == mood)
			return;
		state.mood = mood;
		state.moodSince = now;
		decision.moodChanged = true;
	}

	// The mood follows evidence of trouble. Combat needs an enemy in sight for a moment, or a hit;
	// from then on it lasts combatSeconds past the last sight or hit. Alert covers everything from
	// the first sign until alertSeconds after the last one.
	void UpdateMood(BrainState& state, const BrainConfig& config, const BrainInputs& in, BrainDecision& decision)
	{
		if (in.dead)
		{
			SetMood(state, Mood::Dead, in.now, decision);
			return;
		}
		if (in.scripted)
		{
			SetMood(state, Mood::Scripted, in.now, decision);
			state.firstSightTime = -1.0;
			return;
		}
		if (state.mood == Mood::Scripted || state.mood == Mood::Dead)
			SetMood(state, Mood::Idle, in.now, decision); // back to ordinary life, then judged below

		const bool fighting = in.enemyVisible || in.damaged;
		if (fighting || in.heardSound)
			state.lastThreatTime = in.now;
		if (in.enemyVisible)
		{
			if (state.firstSightTime < 0.0)
				state.firstSightTime = in.now;
		}
		else if (state.mood != Mood::Combat)
		{
			state.firstSightTime = -1.0;
		}

		const bool reacted = in.enemyVisible && in.now - state.firstSightTime >= config.reactionSeconds;
		if (reacted || in.damaged)
		{
			state.combatLastEvidence = in.now;
			SetMood(state, Mood::Combat, in.now, decision);
			return;
		}
		if (state.mood == Mood::Combat)
		{
			if (in.enemyVisible)
				state.combatLastEvidence = in.now;
			if (in.now - state.combatLastEvidence <= config.combatSeconds)
				return;
			state.firstSightTime = -1.0;
			// The alert period counts from the end of the fight, not from the last shot
			state.lastThreatTime = in.now;
			SetMood(state, Mood::Alert, in.now, decision);
		}
		if (state.mood == Mood::Idle)
		{
			if (in.enemyVisible || in.heardSound)
				SetMood(state, Mood::Alert, in.now, decision);
		}
		else if (state.mood == Mood::Alert && in.now - state.lastThreatTime > config.alertSeconds)
		{
			SetMood(state, Mood::Idle, in.now, decision);
		}
	}
}

void Brain_NoteSound(BrainState& state, const float position[3], double now)
{
	state.investigating = true;
	state.investigatePosition[0] = position[0];
	state.investigatePosition[1] = position[1];
	state.investigatePosition[2] = position[2];
	state.investigateSince = now;
}

void Brain_ClearInvestigation(BrainState& state)
{
	state.investigating = false;
}

void Brain_Scores(const BrainState& state, const BrainConfig& config, const BrainInputs& in, float outScores[kBrainIntentCount])
{
	for (int i = 0; i < kIntentCount; ++i)
		outScores[i] = 0.0f;
	if (in.dead)
		return;
	if (in.scripted)
	{
		outScores[static_cast<int>(Intent::Script)] = 1.0f;
		return;
	}
	const bool knowsEnemy = in.enemyVisible || (in.hasMemory && in.memoryAge < config.forgetSeconds);
	const bool combat = state.mood == Mood::Combat;
	outScores[static_cast<int>(Intent::Stand)] = state.mood == Mood::Alert ? 0.15f : 0.1f;

	if (config.fleeBelowHealth > 0.0f && in.healthFraction < config.fleeBelowHealth && knowsEnemy)
		outScores[static_cast<int>(Intent::Flee)] = 1.5f;
	else if (config.fleeOnSight && knowsEnemy)
		outScores[static_cast<int>(Intent::Flee)] = 1.4f;
	// Hurt badly but armed: hide instead of running, and only when a hiding place exists
	else if (config.coverBelowHealth > 0.0f && in.healthFraction < config.coverBelowHealth && knowsEnemy && in.coverAvailable)
		outScores[static_cast<int>(Intent::Cover)] = 1.2f;
	if (combat && in.enemyVisible && in.enemyInAttackRange)
		outScores[static_cast<int>(Intent::Attack)] = 0.7f + 0.3f * config.aggression;
	if (combat && knowsEnemy)
	{
		float chase = 0.55f + 0.3f * config.aggression;
		if (!in.enemyVisible)
		{
			// Fades as the trail goes cold, but stays above standing still until it is forgotten
			const float fresh = 1.0f - std::min(1.0f, in.memoryAge / std::max(config.forgetSeconds, 0.001f));
			chase = (0.3f + 0.4f * config.aggression) * (0.4f + 0.6f * fresh);
		}
		outScores[static_cast<int>(Intent::Chase)] = chase;
	}
	if (in.followActive)
	{
		// Hysteresis: it starts walking only once the leader is clearly away, and keeps walking until
		// it has caught up, so standing at the edge of the distance does not make it twitch
		const float limit = state.intent == Intent::Follow ? config.followNear : config.followFar;
		if (in.leaderDistance > limit)
			outScores[static_cast<int>(Intent::Follow)] = 0.5f;
	}
	if (state.investigating && !in.investigateReached && in.now - state.investigateSince < config.investigateSeconds && !(combat && knowsEnemy))
		outScores[static_cast<int>(Intent::Investigate)] = 0.45f;
}

BrainDecision Brain_Think(BrainState& state, const BrainConfig& config, const BrainInputs& inputs)
{
	BrainDecision decision;
	UpdateMood(state, config, inputs, decision);
	if (inputs.enemyVisible && state.investigating)
		state.investigating = false; // seen it for itself
	if (inputs.investigateReached)
		state.investigating = false;

	float scores[kIntentCount];
	Brain_Scores(state, config, inputs, scores);
	// The intent it already has gets a small bonus (only while it still scores at all), so two close scores do not make it switch back and forth
	if (scores[static_cast<int>(state.intent)] > 0.0f)
		scores[static_cast<int>(state.intent)] += config.switchBonus;
	int best = static_cast<int>(Intent::Stand);
	if (state.mood == Mood::Dead)
		best = static_cast<int>(Intent::None);
	else if (state.mood == Mood::Scripted)
		best = static_cast<int>(Intent::Script);
	else
	{
		for (int i = 0; i < kIntentCount; ++i)
		{
			if (i != static_cast<int>(Intent::None) && i != static_cast<int>(Intent::Script) && scores[i] > scores[best])
				best = i;
		}
	}
	const Intent chosen = static_cast<Intent>(best);
	if (chosen != state.intent)
	{
		state.intent = chosen;
		state.intentSince = inputs.now;
		decision.intentChanged = true;
	}
	decision.mood = state.mood;
	decision.intent = state.intent;
	return decision;
}

const char* Brain_MoodName(Mood mood)
{
	switch (mood)
	{
	case Mood::Idle: return "idle";
	case Mood::Alert: return "alert";
	case Mood::Combat: return "combat";
	case Mood::Scripted: return "scripted";
	case Mood::Dead: return "dead";
	}
	return "?";
}

const char* Brain_IntentName(Intent intent)
{
	switch (intent)
	{
	case Intent::None: return "none";
	case Intent::Stand: return "stand";
	case Intent::Investigate: return "investigate";
	case Intent::Chase: return "chase";
	case Intent::Attack: return "attack";
	case Intent::Flee: return "flee";
	case Intent::Script: return "script";
	case Intent::Follow: return "follow";
	case Intent::Cover: return "cover";
	}
	return "?";
}
