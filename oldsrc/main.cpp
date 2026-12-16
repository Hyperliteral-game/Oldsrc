#include "AppContext.h"
#include "Input.h"
#include "Console.h"
#include <defines.h>
#include <windows.h>
#include <api.h>
#include <cstdio>
#include <stdarg.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_glfw.h>

static FILE* g_log = nullptr;

static void Log(const char* fmt, ...)
{
	if (!g_log)
	{
		fopen_s(&g_log, "oldsrc.log", "w");
	}
	if (g_log)
	{
		va_list args;
		va_start(args, fmt);
		vfprintf(g_log, fmt, args);
		va_end(args);
		fflush(g_log);
	}
}

static void LogError(const wchar_t* msg)
{
	Log("[ERROR] %ls\n", msg);
	OutputDebugStringW(msg);
	OutputDebugStringW(L"\n");
	MessageBoxW(NULL, msg, L"Error", MB_ICONERROR);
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
		LogError(L"GetEngineAPI() returned null!");
		return 1;
	}

	if (!engineApi->appcontext_s)
	{
		LogError(L"Engine appcontext is null!");
		return 1;
	}

	AppContext& app = *engineApi->appcontext_s;
	if (!InitApp(app))
	{
		LogError(L"Failed to initialize app!");
		return 1;
	}
	if (!app.g_window)
	{
		LogError(L"Failed to create window!");
		ShutdownApp(app);
		return 1;
	}

	wprintf(L"[INFO] App initialized: %dx%d\n", app.width, app.height);
	Log("[INFO] App initialized: %dx%d\n", app.width, app.height);

	HMODULE hAppDll = LoadLibraryW(L"game.dll");
	if (!hAppDll)
	{
		LogError(L"Failed to load game.dll");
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
		LogError(L"game.dll missing SetEngineAPI export!");
		FreeLibrary(hAppDll);
		ShutdownApp(app);
		return 1;
	}
	pSetEngineAPI(engineApi);
	Log("[INFO] EngineAPI set on game.dll\n");

	if (!pInitTriangle)
	{
		LogError(L"game.dll missing InitTriangle export!");
		FreeLibrary(hAppDll);
		ShutdownApp(app);
		return 1;
	}
	if (!pInitTriangle(app))
	{
		LogError(L"Failed to initialize game/triangle!");
		if (pShutdownTriangle) pShutdownTriangle();
		FreeLibrary(hAppDll);
		ShutdownApp(app);
		return 1;
	}
	Log("[INFO] Game/triangle initialized\n");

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
	return 0;
}