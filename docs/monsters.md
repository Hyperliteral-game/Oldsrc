# Monster AI

The monster AI lives in the game layer (`Game/`). The engine only gives it traces, entity keys,
damage and a debug line (see [game-api.md](game-api.md)). Almost all of it is plain code over a
small interface, `AiWorld` (`Game/AiWorld.h`: a box trace, a line trace and a point contents
query), so it is tested without the engine (`Tests/AiTest`, see [testing.md](testing.md)).

| File | Content |
| --- | --- |
| `AiWorld.h`, `AiMath.cpp` | The world interface the AI code sees, and the small vector and angle helpers. |
| `AiRelations.h`/`.cpp` | Who is an ally, neutral or enemy of whom, and who turns hostile when attacked. |
| `AiPerception.h`/`.cpp` | The view cone, sight lines, the noise bus, hearing, and the memory of an enemy. |
| `AiBrain.h`/`.cpp` | Moods and intents, chosen from the senses. |
| `AiNav.h`/`.cpp` | The walking graph built from the clip hulls, and path queries on it. |
| `AiMover.h`/`.cpp` | Walking along a path: turning, steps, gravity, steering round other monsters. |
| `AiSequences.h`/`.cpp` | Choosing an animation by name pattern. |
| `AiCover.h`/`.cpp` | Finding a place hidden from an enemy, checked against the walking graph. |
| `AiSpeech.h`/`.cpp` | Which spoken line fits a situation, with cooldowns. |
| `AiFollow.h`/`.cpp` | Following whoever used a person, and picking the person in front of the player. |
| `MonsterClasses.h`/`.cpp` | The numbers of the five classes (health, speeds, attacks, speech lines). Plain data. |
| `Monster.h`/`.cpp` | A monster as a game entity: spawning, thinking, attacking, damage, flinching, dying, corpses, debug drawing. |
| `Ai.h`/`.cpp` | The manager: cvars, the engine adapter, the shared noise bus and graph, the class table. |

## Timing

The engine ticks entities at a fixed 60 Hz. A monster's entity think runs every tick and does the
cheap work: looking for enemies in the candidate list, listening to new noises, walking and
animation. Its **brain** runs on its own fixed 10 Hz clock (`kBrainTickSeconds`), so a decision
takes at most 0.1 s to follow what the senses say. Nothing is allocated per tick: the instances,
the candidate list, the noise ring and the path buffers are fixed arrays, and the graph search
reuses its scratch arrays between queries.

## Perception

- **Sight.** An enemy is seen when it is inside the view range (`SenseConfig::viewRange`), inside
  the view cone (`fieldOfView`, in degrees, centred on the facing) and a line from the monster's
  eye (`eyeHeight` above its feet) to the enemy's body is not blocked by the world. The line is
  tested to the enemy's head, middle and feet, so a low barrier hides the feet but not the head.
- **Hearing.** Noises go on a ring of 64 events (`SoundBus`): footsteps (the player, from `Ai_Update`,
  when moving faster than 130 units/s on the ground, louder when faster), gunshots (the pistol),
  combat noise (a crowbar swing, a monster being hurt) and explosions. Each event has a radius
  (360, 1500, 700 and 2500 by default). A monster hears an event whose source it has a reason
  to care about when it is closer than the radius times `hearingScale`; the radius is halved when
  the world blocks the line to the noise (`occludedHearing`). A heard noise becomes a place to
  investigate. Every monster reads each event once (it keeps the id of the last one it saw).
- **Memory.** `EnemyMemory` keeps the last seen position of the current enemy. It is refreshed while
  the enemy is visible and forgotten after `forgetSeconds` without a sighting.

## Relationships

`RelationTable` maps a *from* class to a *to* class to ally, neutral or enemy. Lookup order is the
exact pair, then (from, `*`), then (`*`, to), then (`*`, `*`). A class is its own ally unless a
pair rule says otherwise (a `*` rule never turns a class against itself). The player's class is
`player`. A rule may also say *turns hostile*: the monster then treats a single attacker of that
class as an enemy (`GrudgeList`, 8 entries, the oldest is forgotten) after being hurt by it, and
only that attacker. `Relations_SetDefaults` fills the table of this game and `Relations_Parse` reads
the same rules from text lines (`from to ally|neutral|enemy [hostile]`, `#` and `//` comments);
`config/relationships.cfg` has the same rules in `[from class]` blocks ([config.md](config.md)).

## Brain

Moods: `idle`, `alert`, `combat`, `scripted`, `dead`. Intents: `stand`, `investigate`, `chase`,
`attack`, `flee`, `script`, `follow`, `cover`.

- Combat starts when an enemy has been in sight for `reactionSeconds`, or at once when the monster is
  hurt. It lasts `combatSeconds` after the last sight or hit, then it is alert for `alertSeconds`,
  then idle. A noise or a glimpse makes it alert.
- Each decision scores the intents and takes the best: flee (above everything, when health is under
  `fleeBelowHealth` and an enemy is known), attack (in range and in sight, in combat), chase
  (the enemy in sight, or the remembered place with a score that fades as the memory ages),
  investigate (a heard noise, not in a fight), cover (health under `coverBelowHealth`, an enemy known and
  a hidden place available), follow (a leader is set and farther than `followNear`; it stops following
  being the best again at `followFar`), stand. A class with `fleeOnSight` flees as soon as it sees an enemy. `aggression` raises the attack and chase scores.
  The current intent gets a small bonus (`switchBonus`) while it still scores, so close scores do
  not make it flip back and forth.
- Scripted monsters ignore their senses (`Ai_SetScripted`), and dead ones do nothing.

## Walking graph

`Nav_Build` scans the map once per map, the first time a monster needs a path (about 20 ms for the
test map in Release): for each column of a grid (16 units, or larger if the map would need more
than 120000 columns) it traces a 32 x 72 box down from the top of the map to find floors, up to
six per column, skipping solid and liquid places and floors steeper than 0.7. Neighbouring nodes
are joined (4 directions) when the box can walk between them: up to 18 units onto a step, across,
and down onto the floor, with drops up to 64 units. The map's bounds come from the `mins` and
`maxs` keys of the world entity. The graph covers the world model only: doors and other brush
entities are not part of it.

The graph, and the monsters' list, belong to one map. `Game_LevelChanged` runs after the new map's
entities spawned, so the monsters of the new map are already in the list and only the ones of the old
map (their handles are stale) are dropped. A `map` command tells the game nothing, so the game also
compares the world entity's handle each tick: a new one means a new map and the graph is scanned
again. The noise bus is kept across maps because monsters hold the number of the last noise they
heard.

`NavQuery::FindPath` is A* over the graph (budget 40000 expansions), then the path is
straightened: from each point it jumps to the furthest of the next 12 nodes that can be walked to
in a line with a little room (6 units) to spare, so a path does not hug corners. A goal in the air
(a noise, an eye position) is first dropped onto the floor below it. It returns `NoStart`,
`NoGoal`, `NoPath`, `Budget` or `Found`.

## Walking

`Mover_Step` turns towards the next path point at `turnSpeed` degrees per second and walks along
its facing; it does not move when the point is more than 75 degrees off, and slows in a turn. A
wall that blocks it is tried as a step first (up to 18 units), otherwise the monster slides along
it. Gravity pulls it down and the floor settles it (small drops are walked down). Other monsters
within 120 units are steered round, sideways across the line of walking. A monster that makes no
progress for a second reports `stuck`, and the monster asks for a new path.

## Monster services

A monster class (`MonsterDef`, defaults in `MonsterClasses.cpp`, overridden by `config/monsters.cfg`)
registers an entity class through `RegisterEntityClass_a`. A spawned monster:

- takes damage through the engine's damage handlers. A hit of at least `flinchDamage` (or a
  smaller hit with a 35% chance) plays a flinch, not more often than `flinchInterval`; the
  attacker's class gets a grudge when the table says so, and the attacker's place is remembered;
- dies with a death sequence chosen by the hit group of the killing hit: names with `headshot`,
  `die_head` or `head` for group 1, chest, stomach, arm and leg variants, then the generic
  `die_simple`, `die` or `death`. It stops being solid and takes no more damage;
- leaves a corpse that stays `corpseSeconds` (0 = until the map ends), then fades out and is removed.
  At most 12 corpses exist at a time; the oldest goes first;
- chooses its animations by **name pattern** (case-insensitive parts of the sequence name):
  idle (`idle`, `stand`, `ambient`), walk, run (`run`, `sprint`; walk if missing), attack (`attack`,
  `shoot`, `fire`, `swing`, `bite`, `claw`, `melee`), flinch (`flinch`, `pain`, `hurt`) and the
  death names above. Looping sequences are preferred for idle, walk and run, and a pick among
  equals is random but seeded. There is no activity number in the game API.
- attacks in melee (hurts the enemy when it is still in reach at the moment of the blow) or with a
  hitscan shot, after a delay from the start of the animation.

`monster_aitest` (model `models/oldsrc_npc.mdl`, made by `tools/make_test_mdl.py`) is the class
used by the tests. The relation classes of this game: `player`, `guard` and `scientist` (allies of
the player who turn hostile when attacked), `zombie` and `headcrab` (enemies of everything but
their own kind) and `aitest`.

## The five classes

All five are game classes (`Ai_RegisterMonsterClasses`). The model and the box come from the engine's
class table (`GetEntityClassDefaults_a`), so a map that leaves out the `model` key gets them as before;
the game adds only what the engine does not know (health, speeds, attacks, speech).

| Class | Health | Behaviour |
| --- | --- | --- |
| `monster_aitest` | 40 | The test creature of the AI tests: close melee. |
| `monster_headcrab` | 10 | Leaps at its enemy from up to 280 units (a ballistic arc at 380 units/s, 10 damage on landing within reach, 1.6 s between leaps). Dies on any real damage. |
| `monster_zombie` | 150 | Slow (walk 40, run 60). Claws for 20 damage at 64 units, every 1.3 s, alternating the left and right swipes when the model has both. Does not flinch under 40 damage. |
| `monster_barney` | 60 | Armed guard. Draws and fires a pistol with the same state machine as the player's (`WeaponLogic`), 12 damage a shot, no friendly fire. Friendly to the player; fights headcrabs and zombies; fights the player only after the player hurt it, unless the map gives `hostile 1`. Takes cover under 30% health. Follows when used and waits when used again. |
| `monster_scientist` | 40 | Unarmed. Flees as soon as it sees an enemy, towards a hidden place that is far from it. Follows when used and waits when used again. Screams when hurt. |

Notes:

- **Leap.** `Leap_Velocity` solves the arc for a target at a given distance and speed, then the monster
  flies on its own physics (gravity, box trace against the world) until it lands on a floor (normal
  z of at least 0.7), hits a wall, or 2 s pass. The blow lands once, on the first tick it is within
  reach of the enemy.
- **Cover.** `Cover_Find` tries a ring of places, rejects those the enemy can see (line trace from the enemy's eye
  to the head height), and then checks the places with a path on the graph. It runs at most every 0.5 s,
  and after a failed search not again for 2 s.
- **Speech.** Lines are looked up by situation (`follow`, `wait`, `alert`, `attack`, `cover`, `reload`, `hurt`,
  `scream`, `death`, `idle`); each has a cooldown, and nothing speaks twice within 1.2 s. The death line ignores
  the gates. The sample names (`barney/ba_*.wav`, `scientist/sci_*.wav`) are plausible names only: a missing
  file is remembered and skipped, and the engine logs one warning for it.
- **Use.** The `use` button (`+use`, bound to `E`) picks the person in front of the player (within 96 units,
  a 60 degree cone, a clear line) and calls the engine's use path. `canBeUsed` classes toggle between
  following and waiting. A follower keeps between `followNear` and `followFar` units from the player.
- **Hostile guards.** The map key `hostile 1` gives the guard the relation class `guard_hostile`, which is
  an enemy of the player and of every other class but itself.
- **Scripted sequences.** The engine's `scripted_sequence` takes these monsters through `ScriptActorOps`
  (end of `Game/Monster.cpp`, [scripted-sequences.md](scripted-sequences.md)). A held monster is in the scripted mood
  (`Ai_SetScripted`): its brain is off, the script walks it along the same path finding (`RequestPath`) at its own walk
  or run speed, turns it, picks its sequence by name and puts it on the mark; damage is only noted for the script (or
  ignored with the no interruptions flag). When released it decides again at the next brain tick, or stays as a corpse.
  A monster that is fighting is not taken unless the script has the override AI flag.

## Console variables

| Cvar | Default | Description |
| --- | --- | --- |
| `ai_think` | `1` | 0 stops every monster from thinking and moving. |
| `ai_debug_senses` | `0` | Draws each monster's view cone and the line to its enemy, the remembered place, and the noises it heard. |
| `ai_debug_paths` | `0` | Draws each monster's path; 2 also draws the walking graph around the player. |
| `ai_debug_log` | `0` | Logs mood and intent changes, new paths, stuck monsters and deaths. |
| `ai_nav_cell` | `16` | Distance between graph columns; used the next time the graph is built. |
| `ai_nav_rebuild` | `0` | Set to 1 to scan the map for the graph again. |

The debug drawing uses `DrawDebugLine_a` (at most 256 lines a frame; the lines queued during
`Game_Render` are drawn on the next frame).

## Cost

Measured on the test map in a Release build (not a benchmark): the graph of 1024 nodes and 7424
links takes about 20 ms to build (35000 box traces) once per map, and a path query across the room
expands about 190 nodes. The decision runs at 10 Hz per monster; a cover search adds at most about 40 line traces and a few path queries, at most twice a second, and a leap is one box trace per tick. At run time each monster does, per 60 Hz tick, a few vector operations
and one box trace for walking and settling; once per 0.1 s a decision, and sight lines (up to 3
line traces) to the closest candidates. The ring buffers and the per-monster state are fixed size;
nothing is allocated per frame (the speech and sound caches fill once). The limits are 64 monsters, 12 corpses, 64 noises, 128 path points and 256 debug lines a frame.

## Limits

- The graph and the walking use a single box (32 x 72). Larger or smaller monsters walk with it.
- Doors, lifts and other moving brush entities are not part of the graph, and a path through a
  closed door is not found.
- Monsters do not swim or climb. Liquid and steep floors are left out of the graph.
- A monster whose entity is moved by something else (a script setting its origin) keeps its old
  path until it is stuck.
