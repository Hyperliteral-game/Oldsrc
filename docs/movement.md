# Player movement and collision

This page describes how the local player walks a loaded map: the player state, the clip hulls,
the collision traces, the movement steps, the cvars and input commands, and how the player
interacts with triggers and doors. For the entity system itself see [entities.md](entities.md);
for the trace functions the game DLL can call see [game-api.md](game-api.md); for how to run
`MovementTest` see [testing.md](testing.md).

The code lives in these files:

| File | What it holds |
| --- | --- |
| `oldsrc/Collision.h`, `Collision.cpp` | Hull sizes, point contents and box traces through a map's clip hulls. Pure code on a parsed `BspFile`. |
| `oldsrc/WorldCollision.h`, `WorldCollision.cpp` | Traces against the loaded map: the world plus the solid brush entities. Also the EngineAPI trace entry points. |
| `oldsrc/PlayerMove.h`, `PlayerMove.cpp` | The movement rules (`PlayerMove_Run`). Pure code: it sees the world only through `PlayerMoveWorld`. |
| `oldsrc/Player.h`, `Player.cpp` | The local player: cvars, command building, the 100 Hz command loop, `noclip`, pushes from movers. |
| `oldsrc/Camera.h`, `Camera.cpp` | The movement buttons (`+forward` ...), mouse look, the free camera, `setpos`, `setang`, `getpos`. |
| `Tests/MovementTest/main.cpp` | Runs the traces and the movement on the test map without a window. |
| `tools/make_test_bsp.py` | Writes the test map, including its expanded clip hulls. |

## Player state and eye height

The player is a box. Its origin is the centre of the box, not the feet. The eye is
`viewHeight` units above the origin.

| Constant | Value | Meaning |
| --- | --- | --- |
| `PLAYER_VIEW_HEIGHT` | 28 | Standing eye above the origin (GoldSrc's `VEC_VIEW`). |
| `PLAYER_DUCK_VIEW_HEIGHT` | 12 | Crouched eye above the origin (GoldSrc's `VEC_DUCK_VIEW`). |

A standing player on a floor at z = 0 has its origin at 36.03125 (half the hull height plus
`COLLISION_DIST_EPSILON`), so the eye is at about 64.

`PlayerState` (in `PlayerMove.h`) holds everything that carries over between commands:

| Field | Meaning |
| --- | --- |
| `origin[3]` | Centre of the player's box. |
| `velocity[3]` | Units per second. |
| `viewHeight` | Eye above the origin. Moves between 28 and 12 while crouching. |
| `hull` | `COLLISION_HULL_STANDING` (1) or `COLLISION_HULL_CROUCHING` (3). |
| `ducked` | Fully crouched (GoldSrc's `FL_DUCKING`). |
| `inDuck` | Crouching down, not there yet. |
| `duckTimeMs` | GoldSrc's `flDuckTime`. Set to 1000 on a duck press and counts down. |
| `oldButtons` | Buttons of the last command. A jump needs a new press. |
| `groundSolid` | What the player stands on, as an index in the traced solid list (0 is the world). -1 in the air. |
| `fallVelocity` | Downward speed while in the air. It is tracked but nothing reads it yet (no fall damage). |

A movement command is a `PlayerCommand` (GoldSrc's `usercmd_t`):

| Field | Meaning |
| --- | --- |
| `viewAngles[3]` | Pitch, yaw, roll in degrees. |
| `forwardMove`, `sideMove`, `upMove` | Units per second. Positive is forward, right, up. |
| `buttons` | `PLAYER_IN_JUMP` (bit 0), `PLAYER_IN_DUCK` (bit 1). |
| `frameTime` | Seconds. The engine always sends 0.01. |

### Where the player appears

When a map loads (`Map.cpp`), the camera is put at the spawn point's origin plus 28
(the first `info_player_start`, else the first `info_player_deathmatch`). If the map has
neither, the camera starts at (0, 0, 28) and a warning is logged.

Every `Camera_Set` (map start, `setpos`) counts as a teleport. `setang` only turns the view. When `Player_Update`
sees a new teleport, it calls `PlaceAtCamera`:

1. Try the standing hull with the origin 28 below the eye.
2. If that does not fit, try the crouching hull with the origin 12 below the eye. If it fits,
   the player starts crouched.
3. Otherwise run `PlayerMove_Unstick`. If that fails too, the log says
   `The player is stuck in solid at x y z (noclip gets it out)`.

## Hull sizes

GoldSrc does not sweep arbitrary boxes. A map is compiled with one clip hull per box size, in
which every brush is already grown by that box. Tracing a box is then tracing its origin as a
point through the grown brushes.

| Index | Constant | Mins | Maxs | Used for |
| --- | --- | --- | --- | --- |
| 0 | `COLLISION_HULL_POINT` | (0 0 0) | (0 0 0) | Points and lines. Uses the render tree (nodes and leaves). |
| 1 | `COLLISION_HULL_STANDING` | (-16 -16 -36) | (16 16 36) | Standing player. |
| 2 | `COLLISION_HULL_LARGE` | (-32 -32 -32) | (32 32 32) | Large monsters. |
| 3 | `COLLISION_HULL_CROUCHING` | (-16 -16 -18) | (16 16 18) | Crouching player. |

The tables are `kCollisionHullMins` and `kCollisionHullMaxs` in `Collision.cpp`.

### Hull for a box of any size

`Collision_HullForBox(mins, maxs, outOffset)` picks a hull the way GoldSrc's `SV_HullForBsp`
does. Only the X size and the Z size are read:

| Box | Hull |
| --- | --- |
| X size 8 or less | 0 (point), offset 0 |
| X size 36 or less, Z size 36 or less | 3 (crouching) |
| X size 36 or less, Z size above 36 | 1 (standing) |
| X size above 36 | 2 (large) |

The offset is `mins - hullMins`. It moves the box's origin onto the hull's origin, so the box's
bottom corner lines up with the hull's. Traces run from `start + offset` to `end + offset`, and
the end position is moved back by the offset. Other box sizes collide as the chosen hull does.

Example: a 32x32x72 box with its origin at the feet (mins z = 0) uses hull 1 with offset z = 36.

## Clipnode traces

`Collision.cpp` implements GoldSrc's `SV_RecursiveHullCheck`. Hull 0 walks the render nodes
(leaf children carry the contents). Hulls 1 to 3 walk clipnodes, whose negative children are
contents values directly. Out of range child or plane indices count as solid, and recursion
stops at a depth of 1024, so a broken map cannot be walked out of or loop forever.

A trace stops `COLLISION_DIST_EPSILON` (0.03125, 1/32 unit) in front of the plane it hits.
This keeps the next trace from starting on or behind that plane. If float rounding still
leaves the end point in solid on a sharp corner, the trace steps back in steps of 0.1 of the
segment being split until it is out.

### Trace result

`CollisionTrace` (in `Collision.h`):

| Field | Default | Meaning |
| --- | --- | --- |
| `allSolid` | false | The whole move was inside solid. |
| `startSolid` | false | The move started inside solid. `fraction` is then 0. |
| `inOpen` | false | The move passed through empty space. |
| `inWater` | false | The move passed through water, slime or lava (any non-solid, non-empty contents). |
| `fraction` | 1 | Part of the move done before the hit. 1 means nothing was hit. |
| `endPos[3]` | | Where the move stopped. |
| `planeNormal[3]` | | The plane that was hit, in world space, facing the side the move came from. |
| `planeDist` | 0 | That plane's distance, in world space. |
| `hitSolid` | -1 | Index in the traced solid list of what was hit. 0 is the world, -1 nothing. |

The game DLL receives the same data as `TraceInfo` (in `shared/api.h`). It replaces `hitSolid`
with `hitEntity` (the owner entity handle: worldspawn for the world, `INVALID_HANDLE` for
nothing) and `hitModel` (brush model index, `*N` is N, the world 0, -1 nothing). The boolean
fields are `u32`.

### Functions

| Function | What it does |
| --- | --- |
| `Collision_AngleVectors(angles, forward, right, up)` | GoldSrc's `AngleVectors`. |
| `Collision_HullPointContents(bsp, model, hull, point)` | Contents at a point of one hull of one brush model, in the model's own space. |
| `Collision_TraceSolid(bsp, solid, hull, start, end, out)` | Traces through one placed brush model. Leaves `hitSolid` at -1. |
| `Collision_Trace(bsp, solids, count, hull, start, end, out)` | Traces through several solids and keeps the nearest hit. |
| `Collision_PointContents(bsp, solids, count, hull, point)` | Solid if inside any solid, else the world's (`solids[0]`) contents. |
| `Collision_HullForBox(mins, maxs, outOffset)` | See above. |
| `World_Trace(hull, start, end, out)` | `Collision_Trace` over the loaded map's world and solid brush entities. Returns false without a map (then `fraction` is 1, `inOpen` is true). |
| `World_PointContents(hull, point)` | Same for contents. `BSP_CONTENTS_EMPTY` without a map. |
| `World_SolidOwner(hitSolid)` | The owner (entity handle) of a solid of the last trace, 0 for -1 or an unknown index. |

`Collision_Trace` merges per-solid results like GoldSrc's `PM_PlayerTrace`: a result replaces
the current one when it is `allSolid`, `startSolid`, or nearer. Once any solid set
`startSolid`, it stays set. So starting inside a brush entity is not hidden when the world
already stopped the move at fraction 0.

## Solid brush entities

A `CollisionSolid` is a brush model placed in the world:

| Field | Meaning |
| --- | --- |
| `model` | Brush model index. The world is model 0. |
| `origin[3]` | Where the model is placed. |
| `angles[3]` | Pitch, yaw, roll in degrees, the same as brush entities are drawn. |
| `owner` | Free for the caller. The entity system puts the entity handle here. Traces do not read it. |

For a placed solid, start and end are moved into model space (origin subtracted, then rotated
into the model's basis when any angle is non-zero). The hit plane is rotated back and its
distance moved by the origin, so results are in world space.

`World_SetSolidsProvider` decides which solids exist. The entity system (`EntityWorld.cpp`)
installs a provider that, for every trace, returns:

- the world, with worldspawn's handle as owner;
- every entity with `solid == SOLID_BSP` and a brush model above 0, at its current origin and
  angles, with its handle as owner (`Entity_ForEachSolid`).

So a door is solid where it has moved to, and a `func_wall_toggle` only while it is on. A model
index the map does not have is left out. Without a provider only the world blocks.

## Movement steps

`PlayerMove_Run(state, command, vars, world)` runs one command. It follows GoldSrc's
`PM_PlayerMove` for a walking player. The order is:

1. Return at once if `frameTime <= 0`.
2. Scale `forwardMove`, `sideMove`, `upMove` down so their length is at most `sv_maxspeed`
   (`PM_CheckParamters`).
3. Compute forward, right and up from the view angles.
4. Count `duckTimeMs` down by `frameTime * 1000`, not below 0.
5. `PlayerMove_Unstick`. If no free spot is found, the command ends here.
6. Categorize position (find the ground). In the air, `fallVelocity = -velocity.z`.
7. Duck.
8. Add half the gravity.
9. Jump if `PLAYER_IN_JUMP` is held, else clear the jump bit of `oldButtons`.
10. On the ground: set `velocity.z` to 0 and apply friction.
11. Clamp the velocity.
12. Walk move on the ground, air move in the air.
13. Categorize position again, clamp the velocity, add the second half of the gravity.
14. On the ground: set `velocity.z` and `fallVelocity` to 0.

### Fixed constants

These are in `PlayerMove.cpp` and have no cvar:

| Constant | Value | Meaning |
| --- | --- | --- |
| `kGroundNormalZ` | 0.7 | A plane with normal z below this is a wall: the player cannot stand on it (steeper than about 45 degrees). |
| `kLeaveGroundSpeed` | 180 | Going up faster than this, the player is not on the ground. |
| `kStopEpsilon` | 0.1 | Velocity components this small after clipping become 0. |
| `kNumBumps` | 4 | Moves per `FlyMove`. |
| `kMaxClipPlanes` | 5 | Planes remembered per `FlyMove`. |
| `kDuckSpeedScale` | 0.333 | Movement scale while fully crouched. |
| `kTimeToDuck` | 0.4 | Seconds from a duck press to the hull switch on the ground. |
| `kJumpSpeed` | `sqrt(2 * 800 * 45)`, about 268.3 | Jump speed. Uses 800, not `sv_gravity`. |
| `kBunnyJumpMaxSpeedFactor` | 1.7 | Jumps faster than 1.7 x `sv_maxspeed` are slowed. |
| `kEdgeProbeAhead`, `kEdgeProbeDown` | 16, 34 | Edge friction probe. |

### Categorize position (ground)

`CategorizePosition` is GoldSrc's `PM_CatagorizePosition` without water.

- If `velocity.z > 180`, the player is in the air.
- Else trace the hull from the origin 2 units down. If the hit plane's normal z is below 0.7
  (or nothing is hit, which leaves the normal at 0), the player is in the air.
- Else `groundSolid` is the solid that was hit, and the origin snaps onto the trace's end
  (unless the trace started in solid).
- The solid that was hit is reported to `world.touched` (see [Touching](#touching-solids)).

### Friction

Applied only on the ground, and only when the speed is 0.1 or more.

1. Edge probe: start 16 units ahead along the horizontal velocity, at the bottom of the box
   (`origin.z + hullMins.z`), and trace 34 units down. If it hits nothing, the friction is
   `sv_friction * edgefriction`, else `sv_friction`.
2. `control = max(speed, sv_stopspeed)`.
3. `drop = control * friction * frameTime`.
4. The velocity is scaled by `max(speed - drop, 0) / speed`.

Because of `sv_stopspeed`, slow movement stops quickly instead of creeping. From 320 units/s
the player stops in about 0.54 s (about 0.29 s down to 100, then 4 units/s less per command).

### Accelerate (ground)

The wish direction is the horizontal part of forward and right (each flattened and
normalised), weighted by `forwardMove` and `sideMove`. The wish speed is its length, capped at
`sv_maxspeed`.

```cpp
addSpeed = wishSpeed - dot(velocity, wishDir);
if (addSpeed <= 0) return;
accelSpeed = min(sv_accelerate * frameTime * wishSpeed, addSpeed);
velocity += accelSpeed * wishDir;
```

With the defaults (and friction acting each command), the player reaches 320 from a standstill
in 13 commands, about 0.13 s.

### Air accelerate

The same, but the target speed along `wishDir` is capped at 30, while the acceleration still
scales with the full wish speed:

```cpp
cappedSpeed = min(wishSpeed, 30);
addSpeed = cappedSpeed - dot(velocity, wishDir);
if (addSpeed <= 0) return;
accelSpeed = min(sv_airaccelerate * wishSpeed * frameTime, addSpeed);
velocity += accelSpeed * wishDir;
```

Strafing while turning keeps the velocity's part along `wishDir` under 30, so each command adds
up to 30 units/s sideways. This is air strafing. The air move then calls `FlyMove`.

### Gravity

Gravity is added in two halves, `velocity.z -= sv_gravity * 0.5 * frameTime`, once before the
move and once after. This keeps a jump's arc exact whatever the frame time. Each half is
followed by the velocity clamp: every axis is clamped to `±sv_maxvelocity`, and a non-finite
component becomes 0.

### Jump

- In the air: the jump bit is set in `oldButtons`, so the jump has to be pressed again after
  landing.
- If the jump bit was already set: nothing (holding jump does not jump again).
- Else the player leaves the ground. If its speed is above `1.7 * sv_maxspeed`, the whole
  velocity is scaled by `(1.7 * sv_maxspeed / speed) * 0.65`. Then `velocity.z = kJumpSpeed`,
  half the gravity is applied, and the jump bit is set.

With the defaults a jump peaks 45 units up and lasts about 0.67 s.

### Duck

`Duck` is GoldSrc's `PM_Duck`.

- The duck bit of `oldButtons` follows the command.
- While fully crouched (`ducked`), `forwardMove`, `sideMove` and `upMove` are scaled by 0.333.
  During the 0.4 s transition they are not scaled.
- A new duck press (when not crouched) sets `duckTimeMs = 1000` and `inDuck = true`.
- When 0.4 s have passed, or at once in the air, the hull switches to crouching, the eye goes
  to 12, `ducked` is set and `inDuck` cleared. On the ground the origin is lowered by 18 (the
  difference of the hull mins) so the feet stay put, then `FixCrouchStuck` moves it up one
  unit at a time (36 at most) until it fits, and the position is categorized. In the air the
  box shrinks about its centre, which pulls the feet up.
- During the transition the eye follows a spline from 28 down to 12 - 18 = -6, because the
  origin has not dropped yet.
- Releasing duck runs `UnDuck`:
  - On the ground the new origin is 18 units higher.
  - If the current hull does not fit at the new origin, or the standing hull does not fit
    there, the player stays as it is and tries again next command.
  - Else the hull, eye and flags go back to standing and the position is categorized.

`UnDuck` also raises the origin by 18 when duck is released before the crouch finished, while
the standing hull is still in use. This lifts the player 18 units, as GoldSrc's "duck tap" does.

### Walk move and stepping

`WalkMove` is GoldSrc's `PM_WalkMove`.

1. Set `velocity.z` to 0, accelerate, set `velocity.z` to 0 again.
2. If the speed is below 1, stop.
3. Trace straight to `origin + velocity * frameTime` (horizontal). If nothing is hit, move
   there and stop.
4. Otherwise try two moves from the same start:
   - **Down**: `FlyMove` along the floor.
   - **Up**: trace up `sv_stepsize`, `FlyMove`, then trace down `sv_stepsize`.
5. If the up move does not land on a plane with normal z of at least 0.7, use the down move.
   Else use the one that went further horizontally (the down move wins only if strictly
   further). When the up move wins, `velocity.z` is taken from the down move.

This is how steps up to `sv_stepsize` (18) are walked up. The test map's 16-unit stairs are
climbed one step (16 units) at a time; its 40-unit ledge is not.

### Fly move

`FlyMove` is GoldSrc's `PM_FlyMove`. It moves by `velocity * frameTime` and slides along what
it hits, up to 4 times per command.

- If a trace is `allSolid`, the velocity is cleared and the move ends.
- If the trace covered any distance, the origin moves to its end and the plane list is reset.
- Each hit plane is reported to `world.touched` and stored (up to 5). A hit with 5 planes
  already stored clears the velocity and ends the move.
- In the air, the velocity is clipped by every stored plane in turn (overbounce 1, so no
  bounce).
- On the ground, it looks for a plane whose clipped velocity does not go into any other
  stored plane. If there is none: with exactly two planes it follows their crease (cross
  product); with any other count it stops.
- If the new velocity points back against the velocity at the start of the command, it stops,
  to avoid jitter in corners.
- If no trace moved at all, the velocity is cleared.

It returns GoldSrc's blocked flags (1 floor, 2 wall or step, 4 all solid). The walking code
does not use the return value.

### Unstick

`PlayerMove_Unstick` handles a player inside solid (after a teleport, or a mover that moved into
it). If the current position fits, it returns true. Else, for each distance of 0.125, 1 and 2
units, it tries every combination of 0, +1, -1 on each axis: z is the outer loop (none, then up,
then down), and for each z every x and y offset is tried. It takes the first that fits. If none
fits, it returns false: the player stays put and this command does not move.

## Cvars

All are registered in `Player_RegisterCommands` (`Player.cpp`), except `noclip_speed`
(`Camera.cpp`) and `sensitivity` (`main.cpp`). The `sv_*` and `edgefriction` cvars are
server-side in GoldSrc, so they are not saved (`CVAR_NONE`). The others are saved to
`config.cfg` (`CVAR_ARCHIVE`). All values are read again for every command.

| Cvar | Default | Saved | Meaning |
| --- | --- | --- | --- |
| `sv_gravity` | 800 | no | Gravity, units/s². Does not change the jump speed. |
| `sv_stopspeed` | 100 | no | Below this speed, friction acts as if the player moved this fast. |
| `sv_maxspeed` | 320 | no | Fastest walking speed. Caps the command's speed and the wish speed. |
| `sv_accelerate` | 10 | no | Ground acceleration. |
| `sv_airaccelerate` | 10 | no | Air acceleration (gain along the wish direction capped at 30 per command). |
| `sv_friction` | 4 | no | Ground friction. |
| `edgefriction` | 2 | no | Friction multiplier near a drop. |
| `sv_stepsize` | 18 | no | Highest step walked up without jumping. |
| `sv_maxvelocity` | 2000 | no | Speed limit on each axis. |
| `cl_forwardspeed` | 400 | yes | Speed `+forward` asks for. |
| `cl_backspeed` | 400 | yes | Speed `+back` asks for. |
| `cl_sidespeed` | 400 | yes | Speed `+moveleft` and `+moveright` ask for. |
| `cl_upspeed` | 320 | yes | Speed `+moveup` and `+movedown` ask for. |
| `cl_movespeedkey` | 0.3 | yes | Scale of all three speeds while `+speed` is held. |
| `noclip_speed` | 400 | yes | Free camera speed in units/s. |
| `sensitivity` | 3 | yes | Mouse look. Degrees per mouse count are `sensitivity * 0.022`. |

Because the command speed is capped at `sv_maxspeed`, the default 400 walks at 320, and a
diagonal (400 forward + 400 side) is also capped at 320. With `+speed` the player walks at
400 x 0.3 = 120.

`cl_upspeed` fills the command's `upMove`, but the walking movement does not use `upMove` yet
(there is no water or ladder code). The free camera uses `noclip_speed` instead.

## Input commands and default keys

The buttons live in `Camera.cpp`. Each `+name` command has a matching `-name`. Like GoldSrc's
`kbutton_t`, up to two keys can hold a button, so releasing one key does not stop the button
while the other is still down.

| Command | Walking | Noclip |
| --- | --- | --- |
| `+forward`, `+back` | Walk forward and back. | Fly along the view, pitch included. |
| `+moveleft`, `+moveright` | Strafe. | Strafe. |
| `+moveup`, `+movedown` | No effect yet (see `cl_upspeed`). | Fly up and down along world Z. |
| `+jump` | Jump. | Fly up. |
| `+duck` | Crouch. | Fly down. |
| `+speed` | Walk slowly (`cl_movespeedkey`). | No effect. |

Default binds (`Console.cpp`):

| Key | Command |
| --- | --- |
| W | `+forward` |
| S | `+back` |
| A | `+moveleft` |
| D | `+moveright` |
| Space | `+jump` |
| Ctrl (left) | `+duck` |
| Shift (left) | `+speed` |

These are added after `config.cfg` and `autoexec.cfg` run, only when no key is bound to any of
these seven commands, and only on keys that are free. Then, for configs saved by older builds
that had Space on `+moveup` and Ctrl on `+movedown`: if no key is bound to `+jump` (`+duck`,
`+speed`), Space (Ctrl, Shift) gets it when the key is free or still holds `+moveup`
(`+movedown`). A key bound to anything else is left alone.

Mouse look works while a map or a studio model is shown, the window has focus, the console
is closed and the UI does not take the input. Pitch is clamped to ±89 degrees.

Other commands:

| Command | What it does |
| --- | --- |
| `noclip` | Toggles the free camera. |
| `setpos <x> <y> <z>` | Puts the eye there. A teleport: the walking player is placed under it (crouched if only that fits). |
| `setang <pitch> <yaw> [roll]` | Turns the view. Pitch is clamped to ±89, roll is 0 when left out. Not a teleport. |
| `getpos` | Prints `setpos x y z;setang pitch yaw roll` for the current eye. |

`getpos` prints with two decimals (`setpos %.2f %.2f %.2f;setang %.2f %.2f %.2f`). Paste the
line back into the console to return to the same view, for example for comparable screenshots.

## The command loop

`Player_Update(deltaTime)` runs once per frame, after `Camera_Update`:

- Without a map it does nothing. In noclip it only moves the player entity (see
  [Noclip](#noclip)).
- It runs one command per 0.01 s of real time (100 commands per second), at most 25 per frame.
  A larger backlog is dropped, keeping the phase.
- Each command is built from the buttons (`BuildCommand`, GoldSrc's `CL_BaseMove`):
  `forwardMove = cl_forwardspeed - cl_backspeed` for the held buttons, `sideMove` and
  `upMove` the same way, all scaled by `cl_movespeedkey` while `+speed` is held. The view
  angles are the camera's.
- The eye is interpolated between the origin before and after the last command, with
  `alpha = leftover time / 0.01`, so it moves smoothly at any frame rate.
- Once a level change is waiting (a command touched a `trigger_changelevel`), the rest of the
  frame's commands are skipped, so the player leaves from where it touched the trigger and not
  from up to 25 commands further on.

The main loop (`main.cpp`) then runs the entity ticks at a fixed 60 Hz (`kGameTickRate` in
`FrameTiming.h`). If
at least one tick ran, it calls `Player_UpdateEye` again, so a push or ride from a mover shows
in the same frame. `Player_UpdateEye` does nothing when the camera was teleported since the
player was placed (a new map's start, `setpos`): the player is still where it was, and the
next `Player_Update` places it under the camera instead of the camera going back to it.

## Level changes

A level change (see [entities.md](entities.md#level-changes)) carries the player over to the
next map. Before the old map is unloaded, `Player_SaveForLevelChange` keeps the whole
`PlayerState` (velocity, hull, `ducked`, `inDuck`, duck timer, view height, held jump) and the
camera's angles, and gives the origin (the centre of the box). After the new map loaded,
`Player_RestoreAfterLevelChange(origin)` puts that state at the landmark-relative origin:

- `groundSolid` is cleared (solid indices belong to the old map); the next command finds the
  ground again.
- If the box does not fit there, `PlayerMove_Unstick` moves it to the nearest free spot, else a
  warning says the two maps' landmarks do not line up.
- The eye is set without interpolation and the camera takes the saved angles. That
  `Camera_Set` is a teleport, but the player marks it as seen, so it is not placed afresh
  (which would lose the velocity and the crouch).
- The player entity is synced and touches the triggers it is in, as after any command.

In noclip only the view and the eye's position (the origin plus 28) carry over. When the new
map has no matching landmark, nothing is restored: the map start puts the camera at
`info_player_start` and the player is placed there on the next frame, as after `map` (the
`Player_UpdateEye` after the ticks leaves the camera there). The frame clock restarts after
the load, so a player that arrived with its velocity does not move on for the load's time
before the new map is drawn.

## Triggers, doors and other entities

The player is entity 1 (`ENTITY_PLAYER`, class `player`): `FL_CLIENT`, `SOLID_SLIDEBOX`,
`MOVETYPE_WALK`, not drawn. See [entities.md](entities.md).

### After every command

1. `EntityWorld_MovePlayer` copies the player's origin, the view angles, the velocity and the
   current hull's mins and maxs into the entity, then calls `Entity_TouchTriggers`.
2. Every solid entity collected during the move is touched through `EntityWorld_PlayerImpact`.

### Triggers

`Entity_TouchTriggers` touches every `SOLID_TRIGGER` entity whose bounds overlap the player's
bounds. For a brush trigger, the box must also be inside the brush, as GoldSrc's
`SV_TouchLinks` checks: the box's centre is tested against the trigger's brush model in the
hull for the box's size (`HostBrushModelHasBox`). A trigger given by `mins`/`maxs` keys only
needs the bounds to overlap.

### Touching solids

`PlayerMoveWorld::touched` is called for every solid other than the world that the move ran
into (`FlyMove`) or stands on (`CategorizePosition`). `Player.cpp` stores the owner handles,
without duplicates. After the move, `EntityWorld_PlayerImpact` calls `Entity_Impact`, which
calls each side's touch function (if that side is not `SOLID_NOT`). Touches run after the move,
like GoldSrc's touch list, so a touch cannot change the world in the middle of a move.

A `func_door` without a `targetname` opens when the player touches it (unless spawnflag
`SF_DOOR_USE_ONLY` is set). Standing on such a door counts as touching it.

### Pushes and rides from movers

A brush mover (`MOVETYPE_PUSH`) moves on its own clock in `RunPusher` (`Entity.cpp`). After
each step it asks the host to push what is in the way (`HostPushEntities`, which calls
`Player_PushedBy`). The player is the only entity pushed so far.

`Player_PushedBy(solid, move, amove)`:

- Returns true at once without a map, in noclip, or before the player was placed.
- The player is affected if the mover, where it is now, overlaps the player's box, or if the
  player stands on it (the last command's ground owner is the mover).
- The push is `move`. If the mover turned (`amove` non-zero), the player's offset from the
  mover's old origin is turned too, as GoldSrc's `SV_PushRotate` does, and the view is turned
  by the yaw part of `amove`.
- If the player fits at the pushed position, it moves there (the interpolation start moves
  too, so the push does not show as a jump back), and the entity is synced.
- If it does not fit: a player the mover overlaps blocks the mover (false). A rider the mover
  does not overlap just stays behind (true), for example when a lift would push its head into
  a ceiling.

When the push fails, `RunPusher` puts the mover back where it was and calls its `blocked`
function. A mover without one waits until the way is clear. A `func_door` turns back
(`DoorBlocked`), unless its `wait` is negative: then it waits. Nothing takes damage.

The engine's own movers (`func_door`) only slide. The rotation path is there for game classes
that set `avelocity`.

## Noclip

`noclip` toggles `g_noclip` and logs `noclip ON` or `noclip OFF`.

- While on, `Camera_Update` flies the camera: forward follows the view (pitch included),
  strafing stays level, and `+moveup`/`+jump` and `+movedown`/`+duck` move along world Z. The
  wish vector is normalised, so diagonals are not faster. Speed is `noclip_speed`. There is
  no collision.
- The player entity follows the camera: origin 28 below the eye, standing box, zero velocity,
  `MOVETYPE_NOCLIP`. It still touches triggers. It does not touch solids, and movers do not
  push it.
- Turning noclip off with a map loaded places the player under the camera (`PlaceAtCamera`),
  so it walks on from where the camera flew to.
- Without a map (only studio models shown) there is no player, and the camera always flies
  this way.

## Test map: how the expanded hulls are built

`tools/make_test_bsp.py` writes `test_box.bsp`. Its clip hulls are built the way a map compiler
builds them. Hull sizes are in `HULL_SIZES` and match the engine's.

**Course brushes.** Each brush of `COURSE` is a list of outward planes `(normal, dist)`; a
point is inside when `dot(normal, p) <= dist` for all of them (`course_brush_planes`). Boxes
have six planes; a `ramp-x` wedge replaces its +X face with the slope.

**Expansion** (`expand_brush`). For each hull:

1. Every plane is pushed out by the box's extent along its normal:
   `d' = d - sum(n[i] * (hullMins[i] if n[i] > 0 else hullMaxs[i]))`.
2. Bevel planes are added: the six axis-aligned planes of the grown brush's bounds
   (`max(vertex) - hullMins` and `min(vertex) - hullMaxs` per axis), unless the same plane is
   already there. Without them, a box sliding past a sloped brush would reach further into
   its corners than the brush itself.

**Union** (`clip_union`). The grown brushes become one chain of clipnodes per brush. The inner
side of each plane leads to the brush's next plane and finally to `CONTENTS_SOLID`. The outer
side of every plane leads on to the next brush's chain, and after the last brush to
`CONTENTS_EMPTY`. Chains share the next brush's nodes; this works because nothing walks
clipnodes upwards.

**Room.** For the world, the room box is shrunk by each hull's extents (`ROOM_MIN - hullMins`
to `ROOM_MAX - hullMaxs`). Outside it is solid; inside, the course union decides (`clip_box`
with `inside = course`).

**Brush entities** (the door and the fence). Each hull is the model's box grown by the hull's
box, as a six-clipnode chain: solid inside, empty outside.

The course, west of the player start:

| Brush | Bounds (mins, maxs) | Tests |
| --- | --- | --- |
| `step1`, `step2`, `landing` | 16-unit steps, 32 deep, up to a landing at 48 (y 64..128) | Stepping. |
| `ledge` | (-544 0 0), (-480 64 40) | Too high to step (18), low enough to jump (45). |
| `beam` | (-480 -64 40), (-448 0 128) | Underside at 40: too low to stand under, high enough to crouch under. |
| `steep`, `steepblock` | ramp 48 up over 24 (normal z about 0.45), and a block as high as its top | Slides off. |
| `ramp`, `plateau` | ramp 32 up over 64 (normal z about 0.89), plateau at 32 | Walkable slope. |

The beam gap is 40, not 36. A crouching player is 36 units tall, and traces stop 1/32 unit
off every surface, so a 36-unit gap would be exactly the player's height and not passable.

See [testing.md](testing.md) for what `MovementTest` checks on this map and
[formats.md](formats.md) for the BSP clipnode lump.

## Differences from GoldSrc

The rules follow GoldSrc's `pm_shared` code for a walking player. Known differences:

| Area | oldsrc |
| --- | --- |
| Water, ladders | Not handled. No swimming, water jumps or ladder movement. `CategorizePosition` ignores water. `upMove` is unused while walking. |
| Moving platforms | No base velocity. Riding is done by the mover pushing the player (`Player_PushedBy`) instead. |
| Fall damage | None. `fallVelocity` is tracked but not used. |
| Damage from movers | None. A blocked `func_door` reverses or waits; it does not deal `dmg`. |
| Bounce | Air clipping always uses overbounce 1. GoldSrc uses `1 + sv_bounce * (1 - friction)`, which is also 1 for a player whose friction is 1. There is no `sv_bounce` cvar. |
| Unstick | `PlayerMove_Unstick` tries offsets of 0.125, 1 and 2 units on a fixed pattern, not GoldSrc's stuck table. |
| Command rate | Always 100 commands per second, each 0.01 s, as a GoldSrc client at 100 frames per second sends them. |
| Server | There is no client/server split. `sv_*` cvars are local and not saved. `setpos` and `setang` are plain commands, not cheats. |
| Jump speed | Like GoldSrc's game DLL, it is computed with gravity 800 and does not follow `sv_gravity`. |
