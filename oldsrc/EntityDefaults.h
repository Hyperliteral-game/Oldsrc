#pragma once

#include <api.h>

#include <vector>

struct Entity;
struct EntitySequenceInfo;

// Class defaults (EntityClassDefaults in api.h): the model, box, placement and animation that
// Half-Life's game code gives its monsters, items and weapons in Spawn(), so a map made for it
// shows them without an FGD. The built-in table is plain data in EntityDefaults.cpp; game.dll
// can replace an entry or add classes through EngineAPI. What the classes then do (drop to the
// floor, pick and loop an idle, scripted_sequence) is in EntityMonsters.cpp.

// The entry for classname (case-insensitive): game.dll's, else the built-in one. False when there is none.
// With the model the entity has, a built-in box that depends on it is the one for that model
// (monster_generic's).
bool EntityDefaults_Find(const char* classname, EntityClassDefaults& outDefaults, const char* model = nullptr);
// game.dll's entry for classname, replacing the built-in one; nullptr removes it. False for an empty name.
bool EntityDefaults_SetGame(const char* classname, const EntityClassDefaults* defaults);
// Before game.dll unloads: its entries go, the built-in ones apply again
void EntityDefaults_ClearGame();

// ---- Behaviour (EntityMonsters.cpp) ----

// GoldSrc's activity numbers, as studiomdl writes them into a sequence
constexpr int ACT_IDLE = 1;

// Spawns an entity of a class with defaults and no engine or game class: a monster or an item
// as EntityClassDefaults::flags says (called by Entity_SpawnFromKeys)
void Entity_SpawnWithDefaults(Entity& self, const EntityClassDefaults& defaults);
// The entity was spawned by Entity_SpawnWithDefaults (and not spawned again since by something else)
bool Entity_SpawnedWithDefaults(const Entity& entity);

// The per-entity random state classes with defaults use: fixed for an entity slot, so a map
// picks the same idles and heads every time it is loaded
u32 Entity_RandomSeed(const Entity& entity);
// A number in low..high from state, which it advances
int Entity_RandomInt(u32& state, int low, int high);
// GoldSrc's LookupActivity: among the sequences with this activity, one picked at random with
// their activity weights as odds; -1 when none has it
int Entity_LookupActivity(const std::vector<EntitySequenceInfo>& sequences, int activity, u32& randomState);
// GoldSrc's LookupActivityHeaviest: the sequence with this activity and the highest weight; -1 when none
int Entity_LookupActivityHeaviest(const std::vector<EntitySequenceInfo>& sequences, int activity);
// The sequence with this name (case-insensitive), -1 when there is none
int Entity_LookupSequence(const std::vector<EntitySequenceInfo>& sequences, const char* name);
// The idle a monster plays: by ACT_IDLE, else the first sequence whose name contains "idle",
// else sequence 0
int Entity_ChooseIdle(const std::vector<EntitySequenceInfo>& sequences, u32& randomState);
// Seconds sequence takes at framerate until it ends (GoldSrc's m_fSequenceFinished); 0 if it never does
double Entity_SequenceDuration(const EntitySequenceInfo& sequence, float framerate);
