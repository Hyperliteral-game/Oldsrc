# Combat: damage, hit boxes, view model and effects

The engine services the game layer builds weapons on. The weapons themselves are in
[weapons.md](weapons.md). Declarations are in `shared/api.h` (API version 13), listed in
[game-api.md](game-api.md#combat).

## Damage

| File | Content |
| --- | --- |
| `oldsrc/Damage.cpp`/`.h` | `Damage_Apply`, knockback hook. Depends only on the entity system. |
| `oldsrc/Combat.cpp`/`.h` | The `EngineAPI` entry points and the console commands. |

An entity has `takeDamage` (key `takedamage`), `deadFlag` (key `deadflag`) and `health`. The player
(entity 1) can be hurt from the start. Any other entity becomes damageable when the game calls
`SetEntityDamageHandlers_a` for it.

`DamageEntity_a` calls `Damage_Apply` with a `DamageInfo`. The caller has already applied its
own multipliers, so `amount` is exactly what is taken:

1. Nothing happens (returns 0) when the entity is removed, cannot be hurt, is dead, or the amount
   is not a positive finite number.
2. Health drops by `amount`. The return value is `amount`, also when it was more than the health left.
3. Knockback: `direction * knockback` is added to the velocity, unless the entity is held in
   place (`MOVETYPE_NONE`, `MOVETYPE_PUSH`, `MOVETYPE_NOCLIP`). The player's velocity belongs to
   player movement, so the engine installs a knockback hook that calls `Player_AddVelocity`.
4. At 0 health or less, health is set to 0 and `deadFlag` to 1.
5. The `damaged` handler runs, then, when this hit killed it, the `killed` handler once. They
   run last because they may remove the entity.

A dead player does not move (keys are ignored; gravity and friction still apply).
`Entity_Remove` and `Entity_GameUnloading` clear the handlers.

## Hit boxes and bullet traces

`oldsrc/StudioHitbox.cpp` is pure code. A hit box is an axis aligned box in one bone's space with a
group number (the model author's `$hgroup`). `Hitbox_PlaceBones` turns the model-space bones into
world matrices for the entity's origin, angles and scale (the same convention as the renderer).
`Hitbox_Trace` carries the ray into each box's bone space through the inverse matrix, does a slab
test, and returns the nearest box with its point and a unit normal facing the ray. A ray that starts
inside a box hits it at fraction 0. Rays with a NaN or infinite end hit nothing.

`TraceBullet_a(start, end, ignore, &out)` (`Combat_TraceBullet`):

1. The map and its solid brush entities are traced with the point hull (`World_TraceLineForGame`).
2. Every entity except the world, `ignore`, removed ones, hidden ones (`EF_NODRAW`, except the
   player) and brush models is looked at when it can take damage or is `SOLID_BBOX`/`SOLID_SLIDEBOX`.
   Its world bounds, grown by one unit, are tested first.
3. A studio model entity is then traced against its hit boxes in the pose the renderer draws (the
   sequence and frame its instance is at now). A miss means no hit even when the bounds were hit. A
   model without hit boxes, or an entity without a model, is hit as its bounding box with group 0.
4. The nearest of all wins. `out.trace.hitEntity` is the entity (worldspawn for the map),
   `out.hitbox` and `out.hitGroup` say which box (-1 and 0 for none) and `out.material` what was
   hit: `SURFACE_FLESH` for any entity, otherwise the material of the map surface.

The return value is true when something was hit before `end`.

### Surface material

`SurfaceMaterial_FromTextureName` (`oldsrc/SurfaceMaterial.cpp`) maps a BSP texture name to a
`SurfaceMaterial` by its first letter after the prefixes `{`, `~`, `+N` and `-N`: `m` metal, `d`
dirt, `v` vent, `g` grate, `t` tile, `w` wood, `p` computer, `y` glass, `f` flesh, a name starting
`sky` sky. Anything else, and water (`!`), is concrete. The collision hulls do not say which face a
trace ended on, so the engine finds the face of the brush model hit whose plane is within 2 units
of the hit point, faces the same way as the hit normal and contains the point (1 unit of slack at
the edges), and reads its texture. If no face matches the material is concrete.

## Model events

Studio sequences carry events (`StudioEventGS`: frame, event number, type, options text).
`StudioEventsBetweenGS` returns those passed between two frames: frame after the previous one up to
and including the current one. A sequence that has just started counts frame 0 (previous frame -1).
A looping sequence that wrapped returns the rest of the lap and then the start of the next, in order.
`PollModelEvents_a(instance, out, max)` returns the events since its last call for an instance the
game spawned; restarting the sequence plays frame 0's events again.

## View model

`SetModelInstanceViewModel_a(instance, true, fov, offset)` makes a game instance the player's view
model. Every draw, the engine places it at the eye plus `offset` along the view axes (forward,
right, up) with the camera's angles, so it never lags. It is drawn after the world, sprites and
flashes, with the depth buffer cleared and a projection with its own horizontal field of view (given
on a 4:3 screen like the `fov` cvar), so the weapon neither sinks into walls nor changes shape when
the world's `fov` does. It is lit by the map like other models. `Studio_GetAttachmentPosition`
(engine side) gives world positions of model attachments for flashes.

## Decals and muzzle flashes

`oldsrc/Effects.cpp` keeps the data, `MapRender.cpp` draws it.

- **Decals** (`AddDecal_a`, `DECAL_BULLET_HOLE`, `DECAL_MELEE_MARK`): up to 256 flat quads in a ring (the oldest
  is replaced), laid 0.35 units off the surface along its normal with a random roll. Size 0.5 to 64
  units. Pictures are made in code, so no asset is needed. They are drawn after the opaque world and brush
  entities, alpha blended with depth testing, before models. Not clipped to the polygon: a mark near a
  corner sticks out past it. A decal stays where it was made, so it should not be placed on a moving
  brush entity (the weapons place them only on the world). All are cleared on a map unload.
- **Muzzle flashes** (`AddMuzzleFlash_a(instance, attachment, size, seconds)`): an additive,
  camera facing star at an attachment of an instance, up to 16 at once, up to 2 seconds. It follows the
  instance, fades and shrinks as it ends. Flashes on a view model are drawn in the view model pass.

## Input and text

`GameInput.cpp`: `+attack`, `+attack2`, `+reload` (and `-`) set buttons read by `GetInputButtons_a`.
Two keys can hold one button (a counter per button). `slot1` ... `slot5` and `lastinv` are requests
returned once by `TakeWeaponSelect_a` (slot number, -1 for last). Default binds, added at startup only when
the command is not bound anywhere and the key is free: `mouse1` `+attack`, `mouse2` `+attack2`, `r`
`+reload`, `1` to `5` `slot1` to `slot5`, `q` `lastinv`.

`DrawText_a(x, y, text, color, scale)` queues text in window pixels. It is drawn in the engine's
ImGui pass of the same frame (background draw list, so under the console), with a one pixel shadow,
at most 128 entries of 256 characters per frame.

## Console commands

| Command | Arguments | Description |
| --- | --- | --- |
| `hurtme` | `[amount]` | Hurt the player (default 10). Needs a map. |
| `sethealth` | `<amount>` | Set the player's health. 0 or less also sets `deadflag`. |
| `ent_damage` | `<entity index> <amount> [hit group]` | Hurt any entity; logs the result. |
| `+attack`/`-attack`, `+attack2`/`-attack2`, `+reload`/`-reload` | | Weapon buttons. |
| `slot1` ... `slot5`, `lastinv` | | Weapon select requests. |

## Player death

When the player's `deadflag` is set (by damage or `sethealth 0`) the engine counts the seconds dead (`Player.cpp`).
The eye eases down over 0.8 s to 10 units above the floor while the camera rolls 38 degrees; the roll is reset when the
player is alive again. The game's HUD shows health in red at 25% or less, `YOU DIED` and `RESTARTING IN n`. After
`restart_delay_seconds` (default 3, `restart_on_death 0` turns it off, see [config.md](config.md)) the game asks for
`ChangeLevel_a(current map, "")`: the map is reloaded, the player is at the start, and health and weapons are as in a
new game. `item_healthkit` gives `[healthkit] amount` health (default 15), up to `max_health`, and is not taken when the
player is dead or full. `god` makes `Damage_Apply` return 0 for the player ([debug-panel.md](debug-panel.md)).

## Cost

All of it is event driven. Per frame with no decals, flashes or view model: nothing is drawn and
nothing is allocated. With decals: one dynamic buffer upload of up to 6 vertices per decal (at most
256 decals, a few tens of kilobytes) and one draw per decal kind. With a view model: one depth clear
and the model's normal draw cost (a few hundred triangles for the test models). A shot costs one map
trace plus, per entity whose bounds the ray touches, one hit box test per box (7 for the test
target). Effects use fixed arrays and static vectors; the only growth is on the first use.
