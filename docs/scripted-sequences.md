# Scripted sequences

Entities a map uses to make a monster do something on cue: walk to a mark, face a direction,
play an animation (once, several times or until told to stop), say something, and tell the rest of
the map when it began, ended or was cut short. Also the helpers that set them going:
`trigger_auto`, `monstermaker` and the `info_node` points.

| File | What it holds |
| --- | --- |
| `oldsrc/ScriptMachine.h/.cpp` | The rules of one script's life as a state machine. It knows nothing of entities. |
| `oldsrc/EntityScripts.cpp` | `scripted_sequence`, `aiscripted_sequence`, `scripted_sentence`: reads the keys, finds the monster, turns what the machine asks into calls on it. |
| `oldsrc/EntityScripts.h` | What a script asks of a monster the engine animates from [class defaults](entities.md#class-defaults-monsters-items-and-weapons) (implemented in `EntityMonsters.cpp`). |
| `oldsrc/EntityHelpers.cpp` | `trigger_auto`, `monstermaker`, `info_node`, `info_node_air`. |
| `Game/Monster.cpp` (end of file) | What a script asks of a monster of `game.dll` (`ScriptActorOps`, see [game-api.md](game-api.md#scripted-sequences)). |

## scripted_sequence and aiscripted_sequence

Both names are the same class. The script entity is the **mark**: the place and the angle the
monster ends up in. Without a `targetname` it starts by itself a second after the map begins;
with one it waits to be used.

### Keys

| Key | Meaning |
| --- | --- |
| `m_iszEntity` | The monster. A `targetname` is tried first; failing that, a class name (a `*` matches any run of characters, `monster_*`) within `m_flRadius`. Of the class matches, the nearest free one is taken. |
| `m_flRadius` | Radius for finding the monster by class. Default 512. |
| `m_iszPlay` | The action: a sequence name (any case) of the monster's model. A model without it ends the script at once (logged once). |
| `m_iszIdle` | A sequence the monster is held in, looping, from a second after the map starts until the script is used. |
| `m_fMoveTo` | What the monster does before the action. 0 play in place (the default), 1 walk to the mark, 2 run to the mark, 4 be put on the mark at once, 5 stay and turn to the mark's yaw. |
| `m_iszMoveTarget` | The name of another entity (an `info_target`, an `info_node`) to use as the mark instead of the script itself. |
| `m_iRepeat` | Passes of the action. Default 1. 0 plays until the script is used again. |
| `target` | Fired when the action ends (through `delay` and `killtarget`, as any target), the monster as activator. |
| `m_iszFireOnBegin` | Fired when the script starts: the monster was taken and the script goes on to walk or play. |
| `m_iszFireOnCancel` | Fired when the script stops early: the monster was hurt (without flag 32), died (without flag 256), was removed, or could not get to the mark. |

The key names `m_iszFireOnBegin`, `m_iszFireOnCancel`, `m_iszMoveTarget` and `m_iRepeat` are
oldsrc's own. The others follow the FGD files of the editors that place these entities.

### Spawnflags

| Flag | Name | Effect |
| --- | --- | --- |
| 1 | Wait till seen | The script does not begin until the player is within 60 degrees of looking at the monster with a clear line to it. The monster is held meanwhile. |
| 2 | (not used) | The editors' "exit against wall" is not implemented; the flag does nothing. |
| 4 | Repeatable | A use plays it again. Without it the script entity is removed when it is over, whether it ended or was cancelled. |
| 8 | Leave corpse | When it ends, the monster stays in the last pose, dead (`deadflag` 1), not solid and no longer damageable, instead of going back to its idles or its AI. |
| 16 | Start on spawn | A named script also starts by itself, one second after the map starts. |
| 32 | No interruptions | Damage does not end the script. A game monster does not even note who hurt it while the script holds it. |
| 64 | Override AI | The script may take a monster that is fighting. Without it a game monster in combat is not taken, and the script keeps looking for it. |
| 128 | No script movement | The monster is never walked, turned or placed: it plays where it stands, whatever `m_fMoveTo` says. |
| 256 | Continue on death | A monster that dies during the script counts as having finished it: the end target fires, not the cancel target. |

### What happens, step by step

1. **Waiting.** A script with `m_iszIdle` looks for its monster a second after the map starts (and
   every second until it finds one), takes it and plays the idle. A script without goes straight to
   waiting for a use.
2. **A use** (any use type) starts it. The script looks for a free monster: the named ones first, then the class
   within the radius, nearest first. A monster that is dead, that another script holds, or that
   (for a game monster) is fighting and the script has no flag 64, is skipped. With no monster the
   script waits and looks again every second, and says so once in the log (developer 1). A second use
   while it waits changes nothing.
3. **Wait till seen** (flag 1) holds it here, checking every tenth of a second.
4. **Begin.** `m_iszFireOnBegin` fires. A use arriving through that target is ignored.
5. **Getting to the mark** (`m_fMoveTo`):
   - walk or run: the monster walks to the mark's x and y with its walk or run cycle. A game
     monster uses its walking graph and its own speeds; a class-defaults monster walks in a straight
     line at 70 (walk) or 150 (run) units per second, stepping up 18 units and down onto the floor.
     When it is close (20 units for a game monster, 4 for the other kind) it is put exactly on the
     mark and takes its angle. A walk is given up (the script is cancelled) when the monster is blocked
     for a second (class-defaults monsters) or three times (game monsters), when no way is found,
     or after 30 seconds;
   - instant: put on the mark and its angle at once;
   - turn: turns on the spot to the mark's yaw (360 degrees per second for class-defaults monsters, the
     class's turn speed for game monsters), for at most 3 seconds;
   - in place, or flag 128: nothing.
6. **The action** plays from its first frame, `m_iRepeat` times; each pass lasts as long as the
   sequence does (frames over fps; a one-frame sequence lasts a second) and the next one starts
   from the first frame again. With `m_iRepeat 0` the passes go on until the script is used again,
   which ends it at once.
7. **The end.** The monster is released (to its idles, or its AI, or as a corpse with flag 8), then
   `target` fires. A repeatable script goes back to waiting; any other is removed.

### Interrupting

While the monster walks, turns or plays, the script looks at it every tick (moving) or every
tenth of a second (playing):

| What it sees | Result |
| --- | --- |
| The monster was removed | Cancel (nothing to release). |

The other way round, a script entity that is removed while it holds a monster (a `killtarget`) does not
release it. A monster of `game.dll` notices at its next think that the entity holding it is gone and goes
back to its own behaviour.
| The monster died | Cancel, or the end with flag 256. |
| The monster was hurt | Cancel and release, unless flag 32. |
| The walk failed or timed out | Cancel and release. |

A cancel fires `m_iszFireOnCancel`. A game monster released after a cancel decides again at its next brain tick and
remembers having been hurt.

### Who can be a monster for a script

- a monster of a class with defaults (`monster_scientist`, `monster_generic`, ...) that the engine animates
  by itself: it gets the walk cycle (sequence `run`, else `walk`) while it moves, and its idles back at the end;
- a monster of `game.dll` (`monster_barney`, `monster_scientist`, `monster_zombie`, `monster_headcrab`
  in this game) that registered itself through `ScriptActorOps`: while held its brain is off (mood
  `scripted`), it walks the way the AI walks, and gets its idles and attacks back when released.

Anything else with `FL_MONSTER` is not a monster for a script.

### Limits

- The monster is only turned and walked on the ground plane; a mark in the air makes a class-defaults
  monster land on whatever is below it.
- `m_fMoveTo` values 3 and above 5 count as 0.
- There is no "exit against wall" and no schedule to run after the script.
- A script holds one monster. For several, use several scripts and a `multi_manager`.

## scripted_sentence

A monster says a sound file. There is no sentence table in this engine, so `sentence` is a WAV.

| Key | Meaning |
| --- | --- |
| `sentence` | The sound: a path under `sound/`; `.wav` may be left out. |
| `entity` | The speaker, found as `m_iszEntity` is (a name, else a class within `radius`); it must be a living monster. |
| `radius` | Default 512. |
| `duration` | Seconds the sentence takes; the target fires then. Default 3. |
| `refire` | Seconds after the end before it can be used again. Default 3. |
| `volume` | 0 to 10, default 10 (full). |
| `attenuation` | 0 small radius, 1 medium (default), 2 large, 3 everywhere. |
| `target` | Fired when the sentence is over, the speaker as activator. |

Spawnflags: 1 fire once (the entity goes after the end), 4 interrupt speech, 8 concurrent (4 and 8 say it
even while the speaker is saying another sentence; otherwise it waits for the speaker). A use while it
is being said, or inside the refire time, is ignored. With no speaker free it looks again every half
second for ten seconds, then gives up (logged). Not implemented: followers only (flag 2), `listener`.

## trigger_auto

Fires its targets once, 0.1 s after it spawned (so every entity of the map exists). `triggerstate`: 0 off,
1 on, 2 toggle (the default), as `trigger_relay`. Spawnflag 1 removes it after firing; without it the
entity stays but never fires again.

## monstermaker

Makes monsters of a class where it stands (its `origin` and `angles`).

| Key | Meaning |
| --- | --- |
| `monstertype` | Class name of the monsters. |
| `m_cNumMonsters` | How many to make in all. Default 1; -1 has no end. When all exist the maker is removed. |
| `m_imaxlivechildren` | Most that may be alive at once (a dead monster, `deadflag` 1, does not count). Default 5. |
| `spawn_interval` | Seconds from one monster to the next while it is on (at least 0.1). Default 0. |
| `child_name` | `targetname` given to every monster. |
| `child_<key>` | Any key starting with `child_` is given to every monster without the prefix (`child_body 1` gives `body 1`). |
| `target` | Fired after every monster is made, the monster as activator. |

Spawnflags: 1 start on (starts 0.1 s after it spawned), 4 cyclic (each use makes one monster, nothing is
timed, flag 1 is ignored), 16 do not check that the spot is free. Without flag 16 a monster is made only when its box
fits at the maker's place (a trace with the class's box); otherwise the maker looks again every half second. A
non-cyclic maker is toggled by a use (on, off, toggle).

`delay` is not the interval: it is the common `delay` that postpones `target`.

## info_node, info_node_air

Points, with no behaviour, that a script can use as its mark (`m_iszMoveTarget`).

## Cost

All of this runs on the entity tick. A script that waits costs nothing, apart from a look for its monster once a second
(a pass over all entities, comparing class names) when it has none. A script that holds a monster in an idle checks it
twice a second. A walking class-defaults monster does one box trace forward and one down per tick; a game monster's walk is its normal path following. No allocation
happens in the per-tick path other than the candidate list of a search for a monster by class.

## Tests

`Tests/EntityTest` (see [testing.md](testing.md)): `TestScriptMachine` runs the state machine on a made-up actor
(arrive, play, repeat, end, interrupt, lose the actor, wait for an actor or for the player's eyes);
`TestScriptEntities` runs the entities on class-defaults monsters (walking to marks, instant and turn,
targeting by name and class, events, a wall in the way); `TestScriptHelpers` covers `trigger_auto`, `monstermaker`
and `scripted_sentence`. The game's side was checked in a hidden run of `test_people`
with `sc_play.cfg` (see testing.md).
