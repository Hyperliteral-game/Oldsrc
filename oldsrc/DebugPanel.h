#pragma once

#include <api.h>

class Console;

// What the game gets from the engine for config files, console commands and live tuning (the
// ReadTextFile_a ... SetDebugPanelOps_a part of the EngineAPI), and the debug panel itself: an ImGui
// window that lists entities, shows what monsters sense, and moves the numbers the game
// registered with sliders. Also the hit box drawing, which needs the entities and the models.
//
// The panel is switched with the "debugpanel" command. It can be clicked while the console is open
// (the cursor is free then); with the console closed it keeps showing the values.

void DebugPanel_RegisterCommands(Console& console);
// Inside the ImGui frame
void DebugPanel_Draw();
// Before the world is drawn: queues the lines of r_drawhitboxes
void DebugPanel_DrawWorldOverlays();
// The game is being unloaded: its commands, tunables and monster callbacks are dropped
void DebugPanel_GameUnloading();

// EngineAPI implementations
u32 DebugApi_ReadTextFile(const char* path, char* outText, u32 outSize);
bool DebugApi_GetFileTime(const char* path, u64* outTime);
u32 DebugApi_GetMapName(char* outName, u32 outSize);
bool DebugApi_RegisterCommand(const char* name, GameCommandFunc_a function, const char* description);
bool DebugApi_RegisterTunable(const char* group, const char* name, i32 type, void* value, f64 minValue, f64 maxValue);
void DebugApi_ClearTunables();
void DebugApi_SetPanelOps(const DebugPanelOps* ops);
