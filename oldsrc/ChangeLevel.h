#pragma once

class Console;

// Level changes, as GoldSrc's changelevel: trigger_changelevel (EntityClasses.cpp), the
// changelevel command and EngineAPI's ChangeLevel_a ask for one, and it happens later, at the
// end of the frame's game ticks (ChangeLevel_RunPending), because loading a map frees every
// entity, including the trigger whose touch asked for it.
//
// The player keeps its offset from the info_landmark named by the request: new origin = the new
// map's landmark + (player origin - the old map's landmark), with its view angles, velocity and
// crouch. When either map has no such landmark, it starts at the new map's info_player_start.
// Then the game hears of it (Game_LevelChanged) and changeTarget is fired on the new map by a
// fireanddie entity, changeDelay seconds after the first tick. Other entities do not come
// along (no trigger_transition) and visited maps are not kept (no save/restore). A new map
// that cannot be built after the old one was unloaded leaves no map, and the game hears of
// it with an empty map name. A map command (or a reload of the same map) before the change ran
// cancels it.

// changelevel <map> [landmark]
void ChangeLevel_RegisterCommands(Console& console);

// Queues a change from the current map. False (with the reason logged) when no map is loaded,
// map is empty or missing, or a change is already waiting.
bool ChangeLevel_Request(const char* map, const char* landmark, const char* changeTarget, float changeDelay);

// Main loop, after the game ticks: does the queued change, if any
void ChangeLevel_RunPending();
// A change is queued for the end of this frame
bool ChangeLevel_IsPending();

// EngineAPI::ChangeLevel_a
bool ChangeLevelApi_Request(const char* map, const char* landmark);
