#pragma once

#include <api.h>

// Text the game asks for with DrawText_a: queued while the game renders and drawn by the
// engine's ImGui pass of the same frame, over the world and under the console.
void HudText_Add(f32 x, f32 y, const char* text, Color4f color, f32 scale);
// Inside the ImGui frame: draws and empties the queue
void HudText_Draw();
void HudText_Clear();
