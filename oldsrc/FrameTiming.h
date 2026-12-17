#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// Game logic runs at this fixed rate (Game_Update), independent of the render rate, so
// movement and physics behave the same at 30 or 300 fps. Game_Render gets the leftover
// fraction of a tick as alpha to interpolate between the last two updates if it wants.
constexpr double kGameTickRate = 60.0;
constexpr double kGameTickSeconds = 1.0 / kGameTickRate;

// Upper bound on updates per rendered frame. If the game cannot keep up (each update takes
// longer than a tick) the backlog is dropped instead of growing forever (spiral of death);
// the game then runs slower than real time rather than freezing. 10 keeps full speed down
// to 6 rendered frames per second.
constexpr int kMaxGameTicksPerFrame = 10;

// fps_max frame cap:
//   0 (default) - no cap, Present waits for vsync as before.
//   > 0         - vsync off, the frame loop sleeps so it renders at most fps_max frames/s.
// Hook for the console: register "fps_max" as a cvar whose change callback calls
// FrameTiming_SetFpsMax; nothing else needs to change.
void FrameTiming_SetFpsMax(float fpsMax);
float FrameTiming_GetFpsMax();

// Sync interval to pass to IDXGISwapChain::Present for the current fps_max.
UINT FrameTiming_GetSyncInterval();

// Call once per frame after Present. Sleeps until the next frame is due when fps_max is set.
void FrameTiming_LimitFrameRate();

void FrameTiming_Shutdown();
