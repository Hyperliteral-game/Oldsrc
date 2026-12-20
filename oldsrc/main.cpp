#include "AppContext.h"
#include "Input.h"
#include "Camera.h"
#include "ChangeLevel.h"
#include "Combat.h"
#include "Console.h"
#include "Cvar.h"
#include "DebugPanel.h"
#include "Effects.h"
#include "EntityWorld.h"
#include "FileSystem.h"
#include "Log.h"
#include "Map.h"
#include "MapRender.h"
#include "Player.h"
#include "StudioModel.h"
#include "GameInput.h"
#include "GameModule.h"
#include "HudText.h"
#include "Render2D.h"
#include "FrameTiming.h"
#include "Screenshot.h"
#include "Sound.h"
#include "WadManager.h"
#include <defines.h>
#include <windows.h>
#include <api.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_glfw.h>

static void LogError(const char* msg)
{
	Log_Write(LogLevel::Error, msg);
	MessageBoxA(NULL, msg, "Error", MB_ICONERROR);
}

namespace
{
	const Cvar* g_drawFps = nullptr;

	void RegisterEngineCvars(AppContext& app)
	{
		Cvar_Register("fps_max", "0", CVAR_ARCHIVE, "Frame rate cap (10 or more), 0 = no cap (waits for vsync)",
			[](Cvar& cvar) { FrameTiming_SetFpsMax(cvar.floatValue); });
		Cvar_Register("sensitivity", "3", CVAR_ARCHIVE, "Mouse look sensitivity");
		g_drawFps = Cvar_Register("r_drawfps", "0", CVAR_ARCHIVE, "Draw the frame rate in the top-right corner");

		// Not archived: the start mode comes from the command line (-fullscreen / -windowed)
		AppContext* appPtr = &app;
		Cvar* fullscreen = Cvar_Register("vid_fullscreen", "0", CVAR_NONE,
			"1 = borderless window covering the monitor, 0 = window (Alt+Enter toggles)",
			[appPtr](Cvar& cvar) { SetFullscreen(*appPtr, cvar.intValue != 0); });
		Cvar_Set(*fullscreen, app.fullscreen ? "1" : "0", false);
	}

	void RegisterEngineCommands(AppContext& app)
	{
		Console& console = *app.console;
		GLFWwindow* window = app.g_window;

		console.RegisterCommand("quit", [window](const std::vector<std::string>&)
			{
				// Ends the frame loop normally, so config.cfg is written and everything shut down
				glfwSetWindowShouldClose(window, GLFW_TRUE);
			}, "Exit the engine");

		console.RegisterCommand("screenshot", [](const std::vector<std::string>& args)
			{
				Screenshot_Request(args.size() > 1 ? args[1] : "");
			}, "Save the next frame to screenshots/<name>.bmp: screenshot [name]");

		AppContext* appPtr = &app;
		console.RegisterCommand("vid_size", [appPtr](const std::vector<std::string>& args)
			{
				if (args.size() < 3)
				{
					Log_Printf(LogLevel::Info, "Back buffer %dx%d (%s). Usage: vid_size <width> <height>",
						appPtr->width, appPtr->height, appPtr->fullscreen ? "fullscreen" : "windowed");
					return;
				}
				const int width = atoi(args[1].c_str());
				const int height = atoi(args[2].c_str());
				if (width < 320 || height < 200)
				{
					Log_Write(LogLevel::Warning, "vid_size: the smallest window is 320x200");
					return;
				}
				if (appPtr->fullscreen)
				{
					// Used when leaving fullscreen
					appPtr->windowedWidth = width;
					appPtr->windowedHeight = height;
					return;
				}
				// The swap chain follows on the next frame, when the main loop sees the new size
				glfwSetWindowSize(appPtr->g_window, width, height);
			}, "Set the window size: vid_size <width> <height>");
	}

	// -width/-w N, -height/-h N, -fullscreen/-full and -windowed/-window pick the startup window
	void ParseVideoOptions(const char* commandLine, AppContext& app)
	{
		const std::vector<std::string> tokens = Console::Tokenize(commandLine ? commandLine : "");
		for (size_t i = 0; i < tokens.size(); ++i)
		{
			const char* token = tokens[i].c_str();
			const bool hasValue = i + 1 < tokens.size();
			if ((_stricmp(token, "-width") == 0 || _stricmp(token, "-w") == 0) && hasValue)
				app.width = atoi(tokens[++i].c_str());
			else if ((_stricmp(token, "-height") == 0 || _stricmp(token, "-h") == 0) && hasValue)
				app.height = atoi(tokens[++i].c_str());
			else if (_stricmp(token, "-fullscreen") == 0 || _stricmp(token, "-full") == 0)
				app.fullscreen = true;
			else if (_stricmp(token, "-windowed") == 0 || _stricmp(token, "-window") == 0)
				app.fullscreen = false;
		}
	}

	// GoldSrc-style command line: "+cmd arg arg" queues "cmd arg arg" (up to the next + or -name
	// token), so "+exec test.cfg +wait 60 +screenshot a +quit" scripts a whole run.
	// -console starts with the console open. Returns that flag.
	bool QueueCommandLine(const char* commandLine, Console& console)
	{
		bool openConsole = false;
		std::string command;
		auto flush = [&]()
			{
				if (!command.empty())
					console.AddText(command);
				command.clear();
			};

		std::vector<bool> quoted;
		const std::vector<std::string> tokens = Console::Tokenize(commandLine ? commandLine : "", &quoted);
		for (size_t i = 0; i < tokens.size(); ++i)
		{
			const std::string& token = tokens[i];
			// A quoted token is always an argument, so +bind mouse1 "+attack" keeps its "+attack"
			const bool isCommand = !quoted[i] && token.size() > 1 && token[0] == '+';
			// "-name" ends a command, "-1" is a negative number argument
			const bool isOption = !quoted[i] && token.size() > 1 && token[0] == '-' && !(std::isdigit(static_cast<unsigned char>(token[1])) || token[1] == '.');
			if (isCommand)
			{
				flush();
				command = token.substr(1);
			}
			else if (isOption)
			{
				flush();
				if (_stricmp(token.c_str(), "-console") == 0)
					openConsole = true;
			}
			else if (!command.empty())
			{
				// Re-quote arguments that the command buffer would otherwise split or cut at "//"
				command += " " + Console::QuoteArgument(token);
			}
		}
		flush();
		return openConsole;
	}

	void DrawFpsOverlay(float deltaTime)
	{
		// Averaged over half a second: a per-frame value flickers too fast to read
		static float s_elapsed = 0.0f;
		static int s_frames = 0;
		static float s_shownFps = 0.0f;
		s_elapsed += deltaTime;
		++s_frames;
		if (s_elapsed >= 0.5f)
		{
			s_shownFps = static_cast<float>(s_frames) / s_elapsed;
			s_elapsed = 0.0f;
			s_frames = 0;
		}

		char text[64];
		if (s_shownFps > 0.0f)
			snprintf(text, sizeof(text), "%.0f fps (%.2f ms)", s_shownFps, 1000.0f / s_shownFps);
		else
			snprintf(text, sizeof(text), "-- fps");

		// Foreground draw list: stays on top of the console and never takes focus or input
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const ImVec2 size = ImGui::CalcTextSize(text);
		const ImVec2 padding(6.0f, 3.0f);
		const ImVec2 boxMax(viewport->WorkPos.x + viewport->WorkSize.x - 8.0f, viewport->WorkPos.y + 8.0f + size.y + padding.y * 2.0f);
		const ImVec2 boxMin(boxMax.x - size.x - padding.x * 2.0f, viewport->WorkPos.y + 8.0f);
		ImDrawList* drawList = ImGui::GetForegroundDrawList();
		drawList->AddRectFilled(boxMin, boxMax, IM_COL32(0, 0, 0, 160), 3.0f);
		drawList->AddText(ImVec2(boxMin.x + padding.x, boxMin.y + padding.y), IM_COL32(255, 255, 255, 255), text);
	}
}

extern "C" DLL_EXPORT int WINAPI Entry(
	HINSTANCE hInstance,
	HINSTANCE hPrevInstance,
	LPSTR lpCmdLine,
	int nShowCmd)
{
	(void)hInstance;
	(void)hPrevInstance;
	(void)nShowCmd;

	AllocConsole();
	FILE* dummy;
	freopen_s(&dummy, "CONOUT$", "w", stdout);
	freopen_s(&dummy, "CONOUT$", "w", stderr);

	InitializeEngineAPI();
	EngineAPI* engineApi = GetEngineAPI();
	if (!engineApi)
	{
		LogError("GetEngineAPI() returned null!");
		return 1;
	}

	// Before anything loads a file: -game picks the folders config.cfg and assets come from
	FS_Init(lpCmdLine);

	AppContext& app = GetAppContext();
	ParseVideoOptions(lpCmdLine, app);
	if (!InitApp(app))
	{
		LogError("Failed to initialize app!");
		return 1;
	}
	if (!app.g_window)
	{
		LogError("Failed to create window!");
		ShutdownApp(app);
		return 1;
	}

	Log_Printf(LogLevel::Info, "App initialized: %dx%d", app.width, app.height);
	RegisterEngineCvars(app);
	if (app.console)
	{
		RegisterEngineCommands(app);
		FS_RegisterCommands(*app.console);
		Wad_RegisterCommands(*app.console);
		Camera_RegisterCommands(*app.console);
		Player_RegisterCommands(*app.console);
		Map_RegisterCommands(*app.console);
		ChangeLevel_RegisterCommands(*app.console);
		Studio_RegisterCommands(*app.console);
		EntityWorld_RegisterCommands(*app.console);
		GameInput_RegisterCommands(*app.console);
		Combat_RegisterCommands(*app.console);
		DebugPanel_RegisterCommands(*app.console);
	}
	Combat_Init();
	// The FGD files of the game folders, before game.dll registers its classes and a map spawns
	EntityWorld_Init();

	Sound_Init(lpCmdLine);
	if (app.console)
	{
		Sound_RegisterCommands(*app.console);
	}

	if (!Render2D_Init(app))
	{
		LogError("Failed to initialize the 2D renderer!");
		// The output's mixer thread runs code in this dll, which the launcher unloads after Entry returns
		Sound_Shutdown();
		ShutdownApp(app);
		return 1;
	}

	if (!MapRender_Init(app))
	{
		LogError("Failed to initialize the 3D renderer!");
		Sound_Shutdown();
		Render2D_Shutdown();
		ShutdownApp(app);
		return 1;
	}

	if (!Studio_Init(app))
	{
		LogError("Failed to initialize the model renderer!");
		MapRender_Shutdown();
		Sound_Shutdown();
		Render2D_Shutdown();
		ShutdownApp(app);
		return 1;
	}

	if (!GameHost_Start(engineApi))
	{
		LogError("Failed to start game.dll, see oldsrc.log for the reason");
		Studio_Shutdown();
		MapRender_Shutdown();
		Sound_Shutdown();
		Render2D_Shutdown();
		ShutdownApp(app);
		return 1;
	}
	Log_Write(LogLevel::Info, "Game initialized");

	// After the game is loaded, so its archived cvars are registered when config.cfg sets them
	if (app.console)
	{
		app.console->RunStartupConfigs();

		// Queued after the configs so command line settings win; they run from the first frame
		if (QueueCommandLine(lpCmdLine, *app.console))
		{
			app.console->SetOpen(true);
		}
	}

	double lastTime = glfwGetTime();
	double tickAccumulator = 0.0;
	unsigned seenMapChanges = Map_GetChangeCount();
	bool wasMinimised = false;
	// A size the swap chain could not be resized to is not tried again every frame (each try
	// logs an error); the next different size, or a restore after a minimise, tries again
	int failedResizeWidth = 0;
	int failedResizeHeight = 0;

	while (!glfwWindowShouldClose(app.g_window))
	{
		const double now = glfwGetTime();
		float deltaTime = static_cast<float>(now - lastTime);
		lastTime = now;
		if (deltaTime > 0.25f)
		{
			// Clamp after a breakpoint or a long stall so game code never sees a huge step
			deltaTime = 0.25f;
		}

		if (app.input)
		{
			app.input->BeginFrame();
		}

		glfwPollEvents();

		// Follow the window size (dragged edges, maximise, vid_size, fullscreen). A minimised
		// window reports 0x0, which the swap chain cannot have, so drawing pauses instead.
		int framebufferWidth = 0;
		int framebufferHeight = 0;
		glfwGetFramebufferSize(app.g_window, &framebufferWidth, &framebufferHeight);
		const bool minimised = framebufferWidth <= 0 || framebufferHeight <= 0;
		if (minimised != wasMinimised)
		{
			Log_Write(LogLevel::Info, minimised ? "Minimised, rendering paused" : "Restored, rendering resumed");
			wasMinimised = minimised;
		}
		if (minimised)
		{
			failedResizeWidth = failedResizeHeight = 0;
		}
		// No render target also counts: ResizeBuffers worked but the new view could not be made
		const bool needsResize = framebufferWidth != app.width || framebufferHeight != app.height || !app.renderTargetView;
		const bool failedBefore = framebufferWidth == failedResizeWidth && framebufferHeight == failedResizeHeight;
		if (!minimised && needsResize && !failedBefore)
		{
			if (ResizeSwapChain(app, framebufferWidth, framebufferHeight))
			{
				failedResizeWidth = failedResizeHeight = 0;
			}
			else
			{
				failedResizeWidth = framebufferWidth;
				failedResizeHeight = framebufferHeight;
			}
		}

		ImGuiIO& io = ImGui::GetIO();
		if (app.input)
		{
			app.input->SetInputBlocked(io.WantCaptureKeyboard || io.WantCaptureMouse);
		}

		if (app.console)
		{
			app.console->Update(deltaTime);
		}
		// Models are drawn without a map too (mdl_spawn, the game's models), and need a camera
		// that can be moved to look at them. On a map the player walks and carries the camera,
		// unless noclip lets it fly.
		Camera_Update(app, deltaTime, Map_GetCurrent() != nullptr || Studio_HasVisibleInstances(), !Player_IsWalking());
		Player_Update(deltaTime);
		if (Map_GetCurrent())
		{
			// Hear the map from where it is seen. Before the game's tick, so a game that places
			// the listener itself (SetListener_a) still has the last word this frame.
			const CameraState& camera = Camera_Get();
			float forward[3], right[3], up[3];
			Camera_AngleVectors(camera.angles, forward, right, up);
			Sound_SetListener({ camera.origin[0], camera.origin[1], camera.origin[2] },
				{ forward[0], forward[1], forward[2] }, { right[0], right[1], right[2] }, { up[0], up[1], up[2] });
		}

		GameHost_Poll(now);

		// Fixed timestep: run as many whole game ticks as real time allows, carry the rest over
		tickAccumulator += deltaTime;
		int ticks = 0;
		while (tickAccumulator >= kGameTickSeconds && ticks < kMaxGameTicksPerFrame)
		{
			// The map's entities move and think on the same fixed ticks as the game
			EntityWorld_Tick(static_cast<float>(kGameTickSeconds));
			GameHost_Update(static_cast<float>(kGameTickSeconds));
			tickAccumulator -= kGameTickSeconds;
			++ticks;
		}
		if (tickAccumulator >= kGameTickSeconds)
		{
			// Too far behind: drop the backlog (keeping the phase) instead of spiralling
			tickAccumulator = fmod(tickAccumulator, kGameTickSeconds);
		}
		// A trigger_changelevel touched by the player or fired in the ticks loads its map here,
		// outside every entity callback, and places the player before the frame is drawn
		ChangeLevel_RunPending();
		if (Map_GetChangeCount() != seenMapChanges)
		{
			// A map was loaded this frame (map, changelevel): the time that took is not game time.
			// Counted, the next frame would run up to 0.25 s of movement and ticks before the new
			// map is first drawn, carrying a player that arrived by landmark with its velocity
			// far past where it arrived.
			seenMapChanges = Map_GetChangeCount();
			lastTime = glfwGetTime();
		}
		if (ticks > 0)
		{
			// Lifts and doors may have pushed the player during the ticks
			Player_UpdateEye();
		}

		// After the game ran, so sounds it started or moved this frame are spatialised already
		Sound_Update();

		if (minimised)
		{
			// Game logic and the console keep running; just don't spin the CPU with no vsync.
			// Messages still move into the console's capped log instead of piling up in the
			// logger's queue until the window comes back.
			if (app.console)
			{
				Log_FlushToConsole();
			}
			Sleep(10);
			continue;
		}

		Render2D_BeginFrame();
		// The map first, then the game's 2D layer and the console on top of it
		EntityWorld_SyncRender();
		Effects_SetTime(now);
		DebugPanel_DrawWorldOverlays();
		MapRender_Draw(Camera_Get(), now);
		GameHost_Render(static_cast<float>(tickAccumulator / kGameTickSeconds));

		if (app.context && app.renderTargetView)
		{
			app.context->OMSetRenderTargets(1, &app.renderTargetView, nullptr);
		}

		ImGui_ImplDX11_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();

		if (app.console)
		{
			// Pull in messages logged since the last frame (including from other threads)
			Log_FlushToConsole();
			app.console->Render();
		}
		if (g_drawFps && g_drawFps->intValue != 0)
		{
			DrawFpsOverlay(deltaTime);
		}
		MapRender_DrawStatsOverlay();
		Sound_DrawOverlay();
		HudText_Draw();
		DebugPanel_Draw();

		ImGui::Render();
		if (app.context && ImGui::GetDrawData())
		{
			ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
		}
		Screenshot_CaptureIfRequested(app);

		if (app.swapChain)
		{
			app.swapChain->Present(FrameTiming_GetSyncInterval(), 0);
		}
		FrameTiming_LimitFrameRate();
	}

	if (app.console)
	{
		app.console->WriteConfig();
	}

	Screenshot_Shutdown();
	GameHost_Stop();
	Map_Unload();
	EntityWorld_Shutdown();
	Studio_Shutdown();
	MapRender_Shutdown();
	Sound_Shutdown();
	Render2D_Shutdown();
	FrameTiming_Shutdown();
	Wad_Shutdown();
	FS_Shutdown();
	ShutdownApp(app);
	Log_Write(LogLevel::Info, "Shutdown complete");
	Log_Shutdown();
	return 0;
}