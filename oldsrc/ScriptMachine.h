#pragma once

// The life of one scripted sequence as a small state machine: wait to be used, find and take over
// an actor, walk (or jump, or turn) to the mark, play the action some number of times, give the
// actor back and tell the map about it. The machine knows nothing of entities or models: it asks
// a ScriptActorPort for everything it needs, so the same rules run in the entity test with a
// made-up actor and in the engine with real monsters. See docs/scripted-sequences.md.

enum ScriptFlags
{
	SCRIPT_WAIT_SEEN = 1,        // does not begin until the player can see the actor
	SCRIPT_REPEATABLE = 4,       // plays again whenever it is used; otherwise it is removed when over
	SCRIPT_LEAVE_CORPSE = 8,     // the actor stays where the action ended, as a corpse, instead of going back to its own behaviour
	SCRIPT_START_ON_SPAWN = 16,  // begins one second after the map starts without being used
	SCRIPT_NO_INTERRUPTION = 32, // damage does not end it
	SCRIPT_OVERRIDE_AI = 64,     // takes an actor that is busy fighting
	SCRIPT_NO_MOVEMENT = 128,    // never walks, turns or jumps the actor to the mark: plays where it stands
	SCRIPT_CONTINUE_ON_DEATH = 256, // an actor that dies during the script counts as having finished it
};

// m_fMoveTo: what the actor does before the action
enum class ScriptMove
{
	InPlace = 0, // plays the action where it stands
	Walk = 1,    // walks to the mark, then faces its angle
	Run = 2,
	Instant = 4, // is put on the mark at once
	Turn = 5,    // stays where it is and turns to the mark's angle
};

struct ScriptSettings
{
	int flags = 0;
	ScriptMove move = ScriptMove::InPlace;
	int repeat = 1;             // passes of the action; 0 plays until the script is used again
	bool hasIdle = false;       // m_iszIdle: the actor is held in it until the script is used
	double moveTimeout = 30.0;  // seconds before a walk that has not arrived is given up
	double turnTimeout = 3.0;
	double retrySeconds = 1.0;  // how often a script looks again for an actor it does not have
};

enum class ScriptState
{
	Dormant,  // waiting for a use; nothing is held
	Seeking,  // looking for an actor to hold in the idle
	Holding,  // the actor stands in the idle until the script is used
	Pending,  // started, but no actor is free yet
	WaitSeen, // actor found, waiting for the player to look at it
	Moving,   // walking or running to the mark
	Turning,  // turning to the mark's angle
	Playing,  // the action
	Finished, // over for good: the entity can go
};

// What a script tells the map
enum class ScriptEvent
{
	Begin,  // the actor was taken over and the script starts
	End,    // the action finished (or the actor died with the continue on death flag)
	Cancel, // the script stopped early: the actor was lost, hurt or could not get there
};

enum class ScriptMoveResult
{
	Busy,
	Arrived,
	Failed,
};

// Which of the two animations a script asks for
enum class ScriptClip
{
	Idle,
	Action,
};

// What the machine needs from the world. Everything is about the one actor the port is holding.
class ScriptActorPort
{
public:
	virtual ~ScriptActorPort() = default;
	// Finds a free actor and takes it over. True while one is held (also on later calls).
	virtual bool Acquire(bool overrideAi) = 0;
	// The held actor still exists
	virtual bool Present() = 0;
	virtual bool Alive() = 0;
	// Whether the actor was hurt since the last call
	virtual bool TakeHurt() = 0;
	// Whether the player can see the actor
	virtual bool SeenByPlayer() = 0;
	// Lets the actor go: back to its own behaviour, or left as it is as a corpse
	virtual void Release(bool leaveCorpse) = 0;
	virtual bool BeginMove(bool run) = 0;
	virtual ScriptMoveResult PollMove(double now) = 0;
	virtual void PlaceOnMark() = 0;
	// Turns towards the mark's angle; true once it faces it
	virtual bool TurnToMark(double now) = 0;
	// Starts the clip from its first frame. Returns the seconds it lasts, or a negative number when
	// the actor has no such clip.
	virtual double Play(ScriptClip clip) = 0;
	virtual void Fire(ScriptEvent event) = 0;
};

class ScriptMachine
{
public:
	void Configure(const ScriptSettings& settings) { m_settings = settings; }
	const ScriptSettings& Settings() const { return m_settings; }
	ScriptState State() const { return m_state; }
	// The script was created: an idle holds the actor from startAt, a script that starts by itself begins then
	void Arm(double startAt, bool startByItself);
	// The script was used
	void Use(double now, ScriptActorPort& port);
	// One look at the world. Call it when NextThink() says so.
	void Update(double now, ScriptActorPort& port);
	// When Update is wanted next, 0 for never
	double NextThink(double now) const;
	bool Finished() const { return m_state == ScriptState::Finished; }
	// For the debug display and the tests
	int PassesPlayed() const { return m_passes; }

private:
	void TryStart(double now, ScriptActorPort& port);
	void Begin(double now, ScriptActorPort& port);
	void StartMark(double now, ScriptActorPort& port);
	void StartPass(double now, ScriptActorPort& port);
	void Finish(double now, ScriptActorPort& port, bool leaveCorpse);
	void Cancel(double now, ScriptActorPort& port, bool release);
	// Where a script goes when it is over: waiting to be used again, or gone
	void Rest(double now);
	// Looks at the actor of a running script; true when that ended the script
	bool CheckActor(double now, ScriptActorPort& port);

	ScriptSettings m_settings;
	ScriptState m_state = ScriptState::Dormant;
	double m_nextLook = 0.0;   // Seeking, Pending
	double m_deadline = 0.0;   // Moving, Turning
	double m_passEnd = 0.0;    // Playing
	int m_passes = 0;
};
