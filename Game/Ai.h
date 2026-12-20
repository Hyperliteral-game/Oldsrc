#pragma once

#include "AiPerception.h"
#include "api.h"

// The monster AI as the rest of the game sees it. Perception, decisions, paths and movement are
// in the Ai*.h files, which do not know the engine; Monster.cpp ties them to entities, and Ai.cpp
// owns what all monsters share (noises, the relationship table, the walking graph, debug
// drawing). See docs/monsters.md.

bool Ai_Init();
void Ai_Shutdown();
// Fixed rate game logic
void Ai_Update(float dt);
// Once per frame: debug drawing, when its console variables ask for it
void Ai_Render();
// The map changed: monsters are gone, the walking graph is of the old map
void Ai_LevelChanged();

// A noise monsters may hear. radius 0 uses the kind's usual range. source is whoever made it.
void Ai_EmitSound(SoundKind kind, Vec3f origin, float radius, EntityHandle source);

// A scripted sequence takes over a monster (true) or gives it back (false). While scripted it
// ignores what it senses and does not move on its own. False when the entity is no monster.
bool Ai_SetScripted(EntityHandle monster, bool scripted);

// The monster classes of this game (RegisterEntityClass_a)
bool Ai_RegisterMonsterClasses();
