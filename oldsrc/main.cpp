#include "AppContext.h"
#include "Input.h"
#include "Console.h"
#include "Cvar.h"
#include "Log.h"
#include "GameModule.h"
#include "Render2D.h"
#include "FrameTiming.h"
#include "Screenshot.h"
#include <defines.h>
#include <windows.h>
#include <api.h>
#include <cctype>
#include <cmath>
#include <cstdio>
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

	void RegisterEngineCvars()
	{
		Cvar_Register("fps_max", "0", CVAR_ARCHIVE, "Frame rate cap, 0 = no cap (waits for vsync)",
			[](Cvar& cvar) { FrameTiming_SetFpsMax(cvar.floatValue); });
		Cvar_Register("sensitivity", "3", CVAR_ARCHIVE, "Mouse look sensitivity");
		g_drawFps = Cvar_Register("r_drawfps", "0", CVAR_ARCHIVE, "Draw the frame rate in the top-right corner");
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

		for (const std::string& token : Console::Tokenize(commandLine ? commandLine : ""))
		{
			const bool isCommand = token.size() > 1 && token[0] == '+';
			// "-name" ends a command, "-1" is a negative number argument
			const bool isOption = token.size() > 1 && token[0] == '-' && !(std::isdigit(static_cast<unsigned char>(token[1])) || token[1] == '.');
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
				// Re-quote arguments that the command buffer would otherwise split
				const bool needsQuotes = token.empty() || token.find_first_of(" \t;") != std::string::npos;
				command += needsQuotes ? " \"" + token + "\"" : " " + token;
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

	AppContext& app = GetAppContext();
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
	RegisterEngineCvars();
	if (app.console)
	{
		RegisterEngineCommands(app);
	}

	if (!Render2D_Init(app))
	{
		LogError("Failed to initialize the 2D renderer!");
		ShutdownApp(app);
		return 1;
	}

	if (!GameHost_Start(engineApi))
	{
		LogError("Failed to start game.dll, see oldsrc.log for the reason");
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

		ImGuiIO& io = ImGui::GetIO();
		if (app.input)
		{
			app.input->SetInputBlocked(io.WantCaptureKeyboard || io.WantCaptureMouse);
		}

		if (app.console)
		{
			app.console->Update(deltaTime);
		}

		GameHost_Poll(now);

		// Fixed timestep: run as many whole game ticks as real time allows, carry the rest over
		tickAccumulator += deltaTime;
		int ticks = 0;
		while (tickAccumulator >= kGameTickSeconds && ticks < kMaxGameTicksPerFrame)
		{
			GameHost_Update(static_cast<float>(kGameTickSeconds));
			tickAccumulator -= kGameTickSeconds;
			++ticks;
		}
		if (tickAccumulator >= kGameTickSeconds)
		{
			// Too far behind: drop the backlog (keeping the phase) instead of spiralling
			tickAccumulator = fmod(tickAccumulator, kGameTickSeconds);
		}

		Render2D_BeginFrame();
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

	GameHost_Stop();
	Render2D_Shutdown();
	FrameTiming_Shutdown();
	ShutdownApp(app);
	Log_Write(LogLevel::Info, "Shutdown complete");
	Log_Shutdown();
	return 0;
}