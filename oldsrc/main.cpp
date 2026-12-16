#include "AppContext.h"
#include "Input.h"
#include "Console.h"
#include "Log.h"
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

	if (!engineApi->appcontext_s)
	{
		LogError("Engine appcontext is null!");
		return 1;
	}

	AppContext& app = *engineApi->appcontext_s;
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

	HMODULE hAppDll = LoadLibraryW(L"game.dll");
	if (!hAppDll)
	{
		LogError("Failed to load game.dll");
		ShutdownApp(app);
		return 1;
	}

	using InitTriangleFunc = bool(*)(AppContext&);
	using RenderTriangleFunc = void(*)(AppContext&);
	using ShutdownTriangleFunc = void(*)(void);
	using SetEngineAPIFunc = void(*)(EngineAPI*);

	auto pSetEngineAPI = reinterpret_cast<SetEngineAPIFunc>(GetProcAddress(hAppDll, "SetEngineAPI"));
	auto pInitTriangle = reinterpret_cast<InitTriangleFunc>(GetProcAddress(hAppDll, "InitTriangle"));
	auto pRenderTriangle = reinterpret_cast<RenderTriangleFunc>(GetProcAddress(hAppDll, "RenderTriangle"));
	auto pShutdownTriangle = reinterpret_cast<ShutdownTriangleFunc>(GetProcAddress(hAppDll, "ShutdownTriangle"));

	if (!pSetEngineAPI)
	{
		LogError("game.dll missing SetEngineAPI export!");
		FreeLibrary(hAppDll);
		ShutdownApp(app);
		return 1;
	}
	pSetEngineAPI(engineApi);
	Log_Write(LogLevel::Info, "EngineAPI set on game.dll");

	if (!pInitTriangle)
	{
		LogError("game.dll missing InitTriangle export!");
		FreeLibrary(hAppDll);
		ShutdownApp(app);
		return 1;
	}
	if (!pInitTriangle(app))
	{
		LogError("Failed to initialize game/triangle!");
		if (pShutdownTriangle) pShutdownTriangle();
		FreeLibrary(hAppDll);
		ShutdownApp(app);
		return 1;
	}
	Log_Write(LogLevel::Info, "Game/triangle initialized");

	double lastTime = glfwGetTime();

	while (!glfwWindowShouldClose(app.g_window))
	{
		const double now = glfwGetTime();
		const float deltaTime = static_cast<float>(now - lastTime);
		lastTime = now;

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

		if (pRenderTriangle)
		{
			pRenderTriangle(app);
		}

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

	if (pShutdownTriangle)
	{
		pShutdownTriangle();
	}

	FreeLibrary(hAppDll);
	ShutdownApp(app);
	Log_Write(LogLevel::Info, "Shutdown complete");
	Log_Shutdown();
	return 0;
}