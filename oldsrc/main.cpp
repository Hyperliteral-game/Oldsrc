#include "AppContext.h"
#include "Input.h"
#include "Console.h"
#include "Log.h"
#include "GameModule.h"
#include "Render2D.h"
#include <defines.h>
#include <windows.h>
#include <api.h>
#include <cstdio>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_glfw.h>

static void LogError(const char* msg)
{
	Log_Write(LogLevel::Error, msg);
	MessageBoxA(NULL, msg, "Error", MB_ICONERROR);
}

extern "C" DLL_EXPORT int WINAPI Entry(
	HINSTANCE hInstance,
	HINSTANCE hPrevInstance,
	LPSTR lpCmdLine,
	int nShowCmd)
{
	(void)hInstance;
	(void)hPrevInstance;
	(void)lpCmdLine;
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

	if (!Render2D_Init(app))
	{
		LogError("Failed to initialize the 2D renderer!");
		ShutdownApp(app);
		return 1;
	}

	GameModule game;
	if (!GameModule_Load(game, L"game.dll"))
	{
		LogError("Failed to load game.dll, see oldsrc.log for the reason");
		Render2D_Shutdown();
		ShutdownApp(app);
		return 1;
	}

	if (!game.init(engineApi))
	{
		LogError("Game_Init failed!");
		game.shutdown();
		GameModule_Unload(game);
		Render2D_Shutdown();
		ShutdownApp(app);
		return 1;
	}
	Log_Write(LogLevel::Info, "Game initialized");

	double lastTime = glfwGetTime();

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

		Render2D_BeginFrame();
		game.frame(deltaTime);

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

		ImGui::Render();
		if (app.context && ImGui::GetDrawData())
		{
			ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
		}

		if (app.swapChain)
		{
			app.swapChain->Present(1, 0);
		}
	}

	game.shutdown();
	GameModule_Unload(game);
	if (const u32 leaked = Render2D_FreeAll())
	{
		Log_Printf(LogLevel::Warning, "Game left %u textures/sprites allocated; freed them", leaked);
	}
	Render2D_Shutdown();
	ShutdownApp(app);
	Log_Write(LogLevel::Info, "Shutdown complete");
	Log_Shutdown();
	return 0;
}