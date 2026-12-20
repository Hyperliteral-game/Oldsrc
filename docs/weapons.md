# Weapons

The weapon system lives in the game layer (`Game/`, built into `Game.dll`) on top of the engine services in
[combat.md](combat.md).

| File | Content |
| --- | --- |
| `Game/WeaponLogic.h`/`.cpp` | The rules of a weapon as a state machine over time, and one settings struct per weapon. No engine calls, so `WeaponTest` compiles it alone. |
| `Game/weapons.cpp`/`.h` | Inventory, view models, attacks, sounds, decals, damage, HUD. |
| `Game/pickups.cpp` | The entity classes `weapon_*`, `ammo_*` and `game_target`. |

## State machine

`WeaponState` holds a phase, the time it ends, the clip and the reserve. `Weapon_Update(state, config, now, buttons)`
advances to `now` and returns `WeaponEvents` bits; the caller reacts to them.

| Phase | Meaning |
| --- | --- |
| `Holstered` | Not in hand. Nothing happens. |
| `Drawing` | `drawTime`. No attacks. Ends with `DRAW_DONE`. |
| `Ready` | Takes the buttons. |
| `Attacking` | Between a shot and the next action (`primaryInterval`, `secondaryInterval` or `emptyClickInterval`). |
| `Reloading` | `reloadTime`; the clip is filled from the reserve when it ends (`RELOAD_DONE`). |
| `Holstering` | `holsterTime`, ends with `HOLSTER_DONE`. A reload in progress is cancelled and takes nothing. |

When Ready, one thing starts per update, in this order: reload (if the clip is not full and the reserve is not
empty), the primary attack, the secondary attack (only if the weapon has one, and only when the primary button is not held).
An attack takes `primaryCost` or `secondaryCost` rounds from the clip. With too few rounds it gives an
`EMPTY_CLICK` instead; if there is a reserve the weapon reloads when the click is over. A weapon with
`clipSize` 0 (the crowbar) never runs dry or reloads. `Weapon_AddReserve` adds to the reserve up to
`reserveMax` and returns how many were taken (0 for a full reserve or a weapon without ammo). An attack button held
down repeats at the weapon's interval; there is no semi-automatic mode yet.

## Settings table

Every number of a weapon is in one struct, set by its constructor in `WeaponLogic.cpp`. These are the built-in
defaults: `config/weapons.cfg` overrides them and can be reloaded while the game runs (see [config.md](config.md)).
The debug panel has a slider for each ([debug-panel.md](debug-panel.md)).

| `CrowbarSettings` | Value |
| --- | --- |
| `config` | no ammo, draw 0.7 s, holster 0.5 s, swing interval 0.5 s |
| `damage`, `range`, `knockback` | 10, 64 units from the eye, 120 units/s |
| `hitGroupMultiplier` | 1 for every group |

| `PistolSettings` | Value |
| --- | --- |
| `config` | clip 17, reserve max 250, draw 0.8 s, holster 0.5 s, reload 1.6 s, primary interval 0.3 s, secondary interval 0.15 s, empty click 0.4 s |
| `damage`, `secondaryDamage` | 12, 12 |
| `spread`, `secondarySpread` | 0.01, 0.08 (half width of the cone, as a tangent) |
| `range`, `knockback` | 8192 units, 90 units/s |
| `ammoPerPickup` | 17 |
| `hitGroupMultiplier` | generic 1, head 3, chest 1, stomach 1, arms 1, legs 0.75 |

## In the game

- **Hitscan (pistol):** the direction is the view's forward plus a random offset on the right and up axes within the
  spread; one `TraceBullet_a` from the eye, up to `range`. The damage is `damage * hitGroupMultiplier[hit group]`.
  The impact sound is by `hit.material`, and a bullet hole goes on the map's surface (not on entities or the sky).
  The random numbers come from a fixed-seed generator, so a run is repeatable.
- **Melee (crowbar):** a trace of `range` along the view. A hit plays `weapons/cbar_hit1.wav` (`cbar_hitbod1.wav`
  on an entity), leaves a scratch decal on the map and hurts what was hit. A miss plays `cbar_miss1.wav`.
- **View models** (`models/v_crowbar.mdl`, `models/v_9mmhandgun.mdl`) are game instances flagged with
  `SetModelInstanceViewModel_a`, hidden when the weapon is not in hand. Sequences are looked up by name: `idle`,
  `draw`, `holster`, `attack`, `attack2`, `reload`. A missing one is skipped.
- **Model events** the game reacts to: `5001` muzzle flash at the attachment in the options text, `5004` plays the
  sound named in the options (relative to `sound/`). The numbers are the format's own.
- **Select:** a new weapon is drawn at once when nothing is in hand or when its slot is higher. `slot1` is the crowbar,
  `slot2` the pistol, `lastinv` the one before. Asking for the weapon that is being put away brings it back.
- **Pickups:** `weapon_crowbar`, `weapon_9mmhandgun`, `weapon_glock` and `ammo_9mmclip`, `ammo_glockclip` are game
  classes. They use the model and box from the engine's class defaults, set `SOLID_TRIGGER`, drop to the floor
  at their first think and are taken when entity 1 touches them. A second pistol only gives its rounds; ammo for a
  full reserve stays on the floor. The dead pick nothing up.
- **Player:** health 100. The game registers handlers on the player entity (it re-registers when the handle changes after a level
  change). At 0 health the weapons are hidden and attacks stop; the HUD shows "YOU DIED".
- **HUD:** health at the lower left, `AMMO clip / reserve` at the lower right with the pistol in hand, and a
  crosshair, all through `DrawText_a`.
- **`give` cvar** (cheat: needs `sv_cheats 1`): `give weapon_crowbar`, `give weapon_9mmhandgun`, `give ammo_9mmclip`.
  The cvar sets itself back to empty after each item, because a cvar only calls back when its value changes and
  the same item must be givable twice in a row.
- **`game_target`:** a damageable model (`models/oldsrc_target.mdl`, health 100) with one hit box per hit group. It logs
  `Target hit: group N ...` and plays its `death` sequence when killed. It exists to test the weapons.

## Test assets

`python tools/make_test_assets.py` writes the weapon and impact sounds (`sound/weapons`, `sound/items`,
`sound/impact`, made-up tones). `python tools/make_test_mdl.py` writes `oldsrc_target.mdl` (hit groups 1 to 7, an
`idle` and a `death` sequence), `v_crowbar.mdl`, `v_9mmhandgun.mdl` (with a `muzzle` attachment and the events above),
`w_9mmhandgun.mdl` and `w_9mmclip.mdl`. `tools/make_test_bsp.py` puts a `game_target`, a pistol and a clip into
`test_box` after all the other entities. Copy `tools/out` into the game folder to play them.
