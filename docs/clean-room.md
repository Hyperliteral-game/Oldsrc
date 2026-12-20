# Clean-room rules

The combat, weapon, monster and scripted-sequence code of oldsrc was written without looking at
any other game's code. This page records the rules that were followed, what the work was based
on, and what is checked before a change is accepted.

## Rules

1. No source code of any commercial game or of its published SDK was read, searched, quoted or
   reproduced. That covers the game-side code of GoldSrc games, their client and shared
   movement code, and engines released under copyleft licences.
2. Nothing was fetched from the internet for this work.
3. The design is original. The code does not recreate another code base's class hierarchy,
   naming scheme, member naming, task or schedule tables, condition or state bit sets,
   capability or damage flag sets, or the virtual-method design of its entity classes.
4. The behaviour of the game was described from what a player sees and hears, and was
   implemented from that description.
5. No game assets are in the repository (no `.wad`, `.spr`, `.bsp`, `.mdl`, sounds or textures
   from a commercial game). Tests use the synthetic files written by `tools/make_test_assets.py`,
   `tools/make_test_bsp.py` and `tools/make_test_mdl.py`; their output is git-ignored.
6. Names of files that a map or a mod may ask for (for example the sound paths in the
   weapon code) are only strings read at run time; the files themselves are not
   included.

## Sources used

- This repository: the engine, `shared/api.h`, the existing entity code and the pages in `docs/`.
- Public file format knowledge: the layout of WAD3, SPR, BSP v30 and MDL v10 files, which the
  parsers in this repository already implement.
- The FGD files in the repository (`tools/oldsrc_test.fgd`). They define the entity class names,
  key names and spawn flag meanings that maps made with level editors use, such as
  `monster_scientist`, `scripted_sequence` and its keys. Those names are part of the map file
  format and are kept so that existing maps load; they are the only place where names from
  another game appear. Flag values and key meanings come from the FGD descriptions.
- General knowledge of how such games behave when played: how far a monster hears a gunshot,
  that a scientist runs from a fight and a guard shoots, that a crowbar swings and a pistol
  reloads.
- General programming knowledge: state machines, scoring a handful of options, grid path
  search, line-of-sight traces.

## How the design differs

| Area | Design here |
| --- | --- |
| Entities | One plain `Entity` struct and a registry of spawn functions (existing code); monsters keep their own data in `MonsterInstance`, outside the entity. No class tree. |
| Monster decisions | `Brain_Think` in `Game/AiBrain.cpp`: a mood (`Mood`) and a scored choice of intent (`Intent`) from the inputs of one tick. No task lists, no schedules. |
| Senses and memory | `AiPerception`, `EnemyMemory`, `SoundBus`: sight cone plus trace, noise radius per sound kind, a remembered last position. |
| Relationships | `RelationTable` read from `config/relationships.cfg`. |
| Damage | `DamageInfo` with a `DamageKind` and a `HitGroup`; hit boxes are traced against the posed model (`StudioHitbox`). |
| Weapons | A small state machine (`WeaponPhase`) driven by a settings table; the numbers come from `config/weapons.cfg`. |
| Scripted sequences | `ScriptMachine`: a state machine that talks to the world only through `ScriptActorPort`, so it is tested without an engine. |
| Configuration | Plain `key value` blocks in `config/*.cfg`, reloadable. |

## Checks

Each change on this branch was compared against the base with a text search for identifiers and
layouts typical of the code bases listed in rule 1: capitalised `C` class prefixes, `m_` member
names, `TASK_`, `SCHED_`, `bits_COND_`, `MONSTERSTATE_`, `FCAP_`, `DMG_` constants, schedule and
task table types, and macro-based class registration. The only matches are:

- map key names such as `m_iszEntity`, `m_fMoveTo` and `m_cNumMonsters`, which are written by
  level editors and listed in the FGD, so the loader has to accept them;
- `SOLID_*`, `MOVETYPE_*` and `FL_*` constants that were already in the repository before this
  work.

The same search covers the commit messages and the files (no assistant or tool names, no
co-author lines).

## Adding code

Before adding behaviour, write down what a player observes, then implement that in the style of
this repository. Do not paste or paraphrase code from another project. If a name has to match an
external format (a map key, a model event, a file extension), say where it is documented.
