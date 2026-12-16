#include "FrameTiming.h"

#include <algorithm>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace
{
	float g_fpsMax = 0.0f;
	LONGLONG g_nextFrameTicks = 0;
	LONGLONG g_ticksPerSecond = 0;
	HANDLE g_timer = nullptr;

	LONGLONG NowTicks()
	{
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		return now.QuadPart;
	}

	// Sleep() has a ~15.6 ms granularity by default, far too coarse for a frame cap. A high
	// resolution waitable timer (Windows 10 1803+) sleeps accurately without changing the
	// system-wide timer resolution; older systems fall back to a normal timer.
	HANDLE GetTimer()
	{
		if (!g_timer)
		{
			g_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
			if (!g_timer)
			{
				g_timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
			}
		}
		return g_timer;
	}
}

void FrameTiming_SetFpsMax(float fpsMax)
{
	// Events are only polled once per frame, so a tiny cap (fps_max 0.01 = 100 s per frame) would
	// leave the window unresponsive, and it is archived, so it would come back on every start.
	// GoldSrc clamps fps_max for the same reason.
	constexpr float kMinFpsMax = 10.0f;
	g_fpsMax = (fpsMax > 0.0f) ? (std::max)(fpsMax, kMinFpsMax) : 0.0f;
	g_nextFrameTicks = 0; // Restart the schedule at the new rate
}

float FrameTiming_GetFpsMax()
{
	return g_fpsMax;
}

UINT FrameTiming_GetSyncInterval()
{
	return (g_fpsMax > 0.0f) ? 0u : 1u;
}

void FrameTiming_LimitFrameRate()
{
	if (g_fpsMax <= 0.0f)
	{
		g_nextFrameTicks = 0;
		return;
	}

	if (g_ticksPerSecond == 0)
	{
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		g_ticksPerSecond = frequency.QuadPart;
	}

	const LONGLONG frameTicks = static_cast<LONGLONG>(static_cast<double>(g_ticksPerSecond) / g_fpsMax);
	LONGLONG now = NowTicks();

	// Schedule against the previous deadline rather than "now" so the average rate matches
	// fps_max; after a long frame start over instead of rushing to catch up.
	if (g_nextFrameTicks == 0 || now - g_nextFrameTicks > frameTicks)
	{
		g_nextFrameTicks = now + frameTicks;
		return;
	}

	// Sleep until about 1 ms before the deadline, then spin the rest for precision
	const LONGLONG spinTicks = g_ticksPerSecond / 1000;
	const LONGLONG sleepTicks = g_nextFrameTicks - now - spinTicks;
	if (sleepTicks > 0)
	{
		if (HANDLE timer = GetTimer())
		{
			LARGE_INTEGER due;
			due.QuadPart = -(sleepTicks * 10000000LL / g_ticksPerSecond); // Relative, 100 ns units
			if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
			{
				WaitForSingleObject(timer, INFINITE);
			}
		}
	}

	while ((now = NowTicks()) < g_nextFrameTicks)
	{
		YieldProcessor();
	}

	g_nextFrameTicks += frameTicks;
}

void FrameTiming_Shutdown()
{
	if (g_timer)
	{
		CloseHandle(g_timer);
		g_timer = nullptr;
	}
}
