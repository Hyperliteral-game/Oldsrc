#pragma once

#include "Entity.h"

// What a scripted sequence (EntityScripts.cpp) does to a monster that has no game class: one the
// engine animates from its class defaults (EntityMonsters.cpp). The monsters of game.dll are
// driven through ScriptActorOps instead.

// Whether the entity is a monster of the class defaults
bool DefaultsActor_Is(Entity& entity);
// Takes it over for the script; false when it is dead or another script holds it
bool DefaultsActor_Claim(Entity& entity, EntityHandle script);
// Gives it back to its idles, or leaves it where it is as a corpse
void DefaultsActor_Release(Entity& entity, EntityHandle script, bool leaveCorpse);
// Starts the sequence from its first frame; the seconds one pass takes, negative when the model has none
double DefaultsActor_Play(Entity& entity, const char* name);
// Starts walking or running to goal (only its x and y count; the floor decides the height)
bool DefaultsActor_MoveTo(Entity& entity, const float goal[3], bool run);
// One step of dt seconds; 0 still on the way, 1 arrived, 2 given up (blocked for a second)
int DefaultsActor_MoveStep(Entity& entity, double dt);
// Turns on the spot; true once it faces yaw
bool DefaultsActor_TurnTo(Entity& entity, float yaw, double dt);
void DefaultsActor_Place(Entity& entity, const float origin[3], float yaw);
