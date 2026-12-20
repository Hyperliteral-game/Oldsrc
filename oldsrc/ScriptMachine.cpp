#include "ScriptMachine.h"

#include <algorithm>

namespace
{
	// One entity tick: an actor on the move is looked at this often
	constexpr double kMoveLook = 1.0 / 60.0;
	// A held or playing actor is checked this often for being hurt, lost or dead
	constexpr double kWatchLook = 0.1;
	constexpr double kHoldLook = 0.5;
	// A clip with no length still lasts a tick, or a repeating script would never come back
	constexpr double kShortestPass = 1.0 / 60.0;
}

void ScriptMachine::Arm(double startAt, bool startByItself)
{
	m_nextLook = startAt;
	m_passes = 0;
	if (startByItself)
		m_state = ScriptState::Pending;
	else if (m_settings.hasIdle)
		m_state = ScriptState::Seeking;
	else
		m_state = ScriptState::Dormant;
}

void ScriptMachine::Rest(double)
{
	// The idle only holds the actor until the first use: afterwards it goes back to its own behaviour
	m_state = (m_settings.flags & SCRIPT_REPEATABLE) ? ScriptState::Dormant : ScriptState::Finished;
}

void ScriptMachine::Use(double now, ScriptActorPort& port)
{
	switch (m_state)
	{
	case ScriptState::Dormant:
	case ScriptState::Seeking:
	case ScriptState::Holding:
		m_state = ScriptState::Pending;
		m_nextLook = now;
		TryStart(now, port);
		break;
	case ScriptState::Playing:
		// A loop that has no end of its own stops when the script is used again
		if (m_settings.repeat == 0)
			Finish(now, port, false);
		break;
	default:
		// Starting, walking or finished: another use changes nothing
		break;
	}
}

void ScriptMachine::TryStart(double now, ScriptActorPort& port)
{
	if (!port.Acquire((m_settings.flags & SCRIPT_OVERRIDE_AI) != 0))
	{
		// No actor yet, or only one busy with another script: look again, it may spawn or walk into range
		m_state = ScriptState::Pending;
		m_nextLook = now + m_settings.retrySeconds;
		return;
	}
	if ((m_settings.flags & SCRIPT_WAIT_SEEN) && !port.SeenByPlayer())
	{
		m_state = ScriptState::WaitSeen;
		return;
	}
	Begin(now, port);
}

void ScriptMachine::Begin(double now, ScriptActorPort& port)
{
	m_passes = 0;
	// Still Pending (or WaitSeen) while the map hears of it, so a target that uses this script
	// again changes nothing
	m_state = ScriptState::Pending;
	m_nextLook = now;
	port.Fire(ScriptEvent::Begin);
	if (m_state != ScriptState::Pending)
		return;
	StartMark(now, port);
}

void ScriptMachine::StartMark(double now, ScriptActorPort& port)
{
	const ScriptMove move = (m_settings.flags & SCRIPT_NO_MOVEMENT) ? ScriptMove::InPlace : m_settings.move;
	switch (move)
	{
	case ScriptMove::Walk:
	case ScriptMove::Run:
		if (!port.BeginMove(move == ScriptMove::Run))
		{
			Cancel(now, port, true);
			return;
		}
		m_state = ScriptState::Moving;
		m_deadline = now + m_settings.moveTimeout;
		return;
	case ScriptMove::Turn:
		m_state = ScriptState::Turning;
		m_deadline = now + m_settings.turnTimeout;
		return;
	case ScriptMove::Instant:
		port.PlaceOnMark();
		break;
	case ScriptMove::InPlace:
		break;
	}
	StartPass(now, port);
}

void ScriptMachine::StartPass(double now, ScriptActorPort& port)
{
	m_state = ScriptState::Playing;
	const double length = port.Play(ScriptClip::Action);
	if (length < 0.0)
	{
		// The actor has no such clip: there is nothing to wait for
		Finish(now, port, false);
		return;
	}
	m_passEnd = now + std::max(length, kShortestPass);
}

void ScriptMachine::Finish(double now, ScriptActorPort& port, bool leaveCorpse)
{
	port.Release(leaveCorpse || (m_settings.flags & SCRIPT_LEAVE_CORPSE) != 0);
	// The state changes before the map hears of it: what the end target does may use this script
	Rest(now);
	port.Fire(ScriptEvent::End);
}

void ScriptMachine::Cancel(double now, ScriptActorPort& port, bool release)
{
	if (release)
		port.Release(false);
	Rest(now);
	port.Fire(ScriptEvent::Cancel);
}

bool ScriptMachine::CheckActor(double now, ScriptActorPort& port)
{
	if (!port.Present())
	{
		Cancel(now, port, false);
		return true;
	}
	if (!port.Alive())
	{
		if (m_settings.flags & SCRIPT_CONTINUE_ON_DEATH)
			Finish(now, port, true);
		else
			Cancel(now, port, true);
		return true;
	}
	// Always taken, so a hit during a script that cannot be interrupted is not held against it later
	const bool hurt = port.TakeHurt();
	if (hurt && !(m_settings.flags & SCRIPT_NO_INTERRUPTION))
	{
		Cancel(now, port, true);
		return true;
	}
	return false;
}

void ScriptMachine::Update(double now, ScriptActorPort& port)
{
	switch (m_state)
	{
	case ScriptState::Dormant:
	case ScriptState::Finished:
		break;
	case ScriptState::Seeking:
		if (now < m_nextLook)
			break;
		if (port.Acquire((m_settings.flags & SCRIPT_OVERRIDE_AI) != 0))
		{
			port.Play(ScriptClip::Idle);
			m_state = ScriptState::Holding;
		}
		else
		{
			m_nextLook = now + m_settings.retrySeconds;
		}
		break;
	case ScriptState::Holding:
		if (!port.Present() || !port.Alive())
		{
			if (port.Present())
				port.Release(false);
			m_state = ScriptState::Seeking;
			m_nextLook = now + m_settings.retrySeconds;
		}
		else if (port.TakeHurt() && !(m_settings.flags & SCRIPT_NO_INTERRUPTION))
		{
			port.Release(false);
			m_state = ScriptState::Seeking;
			m_nextLook = now + m_settings.retrySeconds;
		}
		break;
	case ScriptState::Pending:
		if (now >= m_nextLook)
			TryStart(now, port);
		break;
	case ScriptState::WaitSeen:
		if (CheckActor(now, port))
			break;
		if (port.SeenByPlayer())
			Begin(now, port);
		break;
	case ScriptState::Moving:
		if (CheckActor(now, port))
			break;
		switch (port.PollMove(now))
		{
		case ScriptMoveResult::Arrived:
			// Aligned exactly on the mark, whatever way the walk ended
			port.PlaceOnMark();
			StartPass(now, port);
			break;
		case ScriptMoveResult::Failed:
			Cancel(now, port, true);
			break;
		case ScriptMoveResult::Busy:
			if (now >= m_deadline)
				Cancel(now, port, true);
			break;
		}
		break;
	case ScriptState::Turning:
		if (CheckActor(now, port))
			break;
		if (port.TurnToMark(now) || now >= m_deadline)
			StartPass(now, port);
		break;
	case ScriptState::Playing:
		if (CheckActor(now, port))
			break;
		if (now >= m_passEnd)
		{
			++m_passes;
			if (m_settings.repeat > 0 && m_passes >= m_settings.repeat)
				Finish(now, port, false);
			else
				StartPass(now, port);
		}
		break;
	}
}

double ScriptMachine::NextThink(double now) const
{
	switch (m_state)
	{
	case ScriptState::Dormant:
	case ScriptState::Finished:
		return 0.0;
	case ScriptState::Seeking:
	case ScriptState::Pending:
		return std::max(m_nextLook, now);
	case ScriptState::Holding:
		return now + kHoldLook;
	case ScriptState::WaitSeen:
		return now + kWatchLook;
	case ScriptState::Moving:
	case ScriptState::Turning:
		return now + kMoveLook;
	case ScriptState::Playing:
		return std::min(m_passEnd, now + kWatchLook);
	}
	return 0.0;
}
