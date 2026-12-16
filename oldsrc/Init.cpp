#include "AppContext.h"
#include "Input.h"
#include "Console.h"
#include "Cvar.h"
#include "Log.h"

#include <algorithm>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_glfw.h>

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

namespace
{
	constexpr int kDefaultWindowWidth = 1280;
	constexpr int kDefaultWindowHeight = 720;

	// Set while the console key is down, so the characters it types are not passed to ImGui.
	// Matched by key, not by character: GLFW names keys by position, so on other layouts the
	// console key types ', Â², Â§ and so on, and a list of characters would always miss some.
	bool g_dropConsoleKeyChar = false;

	bool CreateRenderTarget(AppContext& app)
	{
		ID3D11Texture2D* backBuffer = nullptr;
		HRESULT hr = app.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer));
		if (SUCCEEDED(hr) && backBuffer)
		{
			hr = app.device->CreateRenderTargetView(backBuffer, nullptr, &app.renderTargetView);
			backBuffer->Release();
		}
		if (FAILED(hr) || !app.renderTargetView)
		{
			return false;
		}

		app.viewport.TopLeftX = 0.0f;
		app.viewport.TopLeftY = 0.0f;
		app.viewport.Width = static_cast<float>(app.width);
		app.viewport.Height = static_cast<float>(app.height);
		app.viewport.MinDepth = 0.0f;
		app.viewport.MaxDepth = 1.0f;
		return true;
	}

	// The monitor holding the centre of the window, so fullscreen goes where the window is
	GLFWmonitor* GetWindowMonitor(GLFWwindow* window)
	{
		int x = 0, y = 0, w = 0, h = 0;
		glfwGetWindowPos(window, &x, &y);
		glfwGetWindowSize(window, &w, &h);
		const int centreX = x + w / 2;
		const int centreY = y + h / 2;

		int count = 0;
		GLFWmonitor** monitors = glfwGetMonitors(&count);
		for (int i = 0; i < count; ++i)
		{
			int monitorX = 0, monitorY = 0;
			glfwGetMonitorPos(monitors[i], &monitorX, &monitorY);
			const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
			if (mode && centreX >= monitorX && centreX < monitorX + mode->width &&
				centreY >= monitorY && centreY < monitorY + mode->height)
			{
				return monitors[i];
			}
		}
		return glfwGetPrimaryMonitor();
	}
}

bool InitApp(AppContext& app)
{
	if (!glfwInit())
	{
		return false;
	}

	GLFWmonitor* monitor = glfwGetPrimaryMonitor();
	const GLFWvidmode* mode = glfwGetVideoMode(monitor);
	if (!mode)
	{
		glfwTerminate();
		return false;
	}

	// Start in a window that fits on the desktop with its title bar, centred; a window the
	// size of the monitor hangs off the screen and cannot be moved or resized sensibly.
	// Fullscreen is a separate, borderless mode (-fullscreen, vid_fullscreen, Alt+Enter).
	int workX = 0, workY = 0, workWidth = mode->width, workHeight = mode->height;
	glfwGetMonitorWorkarea(monitor, &workX, &workY, &workWidth, &workHeight);
	if (app.width <= 0 || app.height <= 0)
	{
		app.width = kDefaultWindowWidth;
		app.height = kDefaultWindowHeight;
	}
	app.width = std::clamp(app.width, 320, (std::max)(320, workWidth));
	app.height = std::clamp(app.height, 200, (std::max)(200, workHeight));
	const bool startFullscreen = app.fullscreen;
	app.fullscreen = false;

	glfwWindowHint(GLFW_RED_BITS, mode->redBits);
	glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
	glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
	glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
	glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE); // Shown once it is centred

	app.g_window = glfwCreateWindow(app.width, app.height, "OldSrc", nullptr, nullptr);
	if (!app.g_window)
	{
		glfwTerminate();
		return false;
	}
	glfwSetWindowPos(app.g_window, workX + (workWidth - app.width) / 2, workY + (workHeight - app.height) / 2);
	glfwShowWindow(app.g_window);

	// The client area can differ from the requested size (for example when it was clamped)
	glfwGetFramebufferSize(app.g_window, &app.width, &app.height);
	app.width = (std::max)(app.width, 1);
	app.height = (std::max)(app.height, 1);

	HWND hwnd = glfwGetWin32Window(app.g_window);

	DXGI_SWAP_CHAIN_DESC swapChainDesc = {};
	swapChainDesc.BufferCount = 2;
	swapChainDesc.BufferDesc.Width = static_cast<UINT>(app.width);
	swapChainDesc.BufferDesc.Height = static_cast<UINT>(app.height);
	swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	swapChainDesc.BufferDesc.RefreshRate.Numerator = mode->refreshRate > 0 ? static_cast<UINT>(mode->refreshRate) : 60u;
	swapChainDesc.BufferDesc.RefreshRate.Denominator = 1u;
	swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swapChainDesc.OutputWindow = hwnd;
	swapChainDesc.SampleDesc.Count = 1;
	swapChainDesc.SampleDesc.Quality = 0;
	swapChainDesc.Windowed = TRUE;
	swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

	D3D_FEATURE_LEVEL featureLevel;
	UINT createDeviceFlags = 0;
#ifdef _DEBUG
	createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

	HRESULT hr = D3D11CreateDeviceAndSwapChain(
		nullptr,
		D3D_DRIVER_TYPE_HARDWARE,
		nullptr,
		createDeviceFlags,
		nullptr,
		0,
		D3D11_SDK_VERSION,
		&swapChainDesc,
		&app.swapChain,
		&app.device,
		&featureLevel,
		&app.context
	);

	if (FAILED(hr))
	{
		ShutdownApp(app);
		return false;
	}

	// DXGI would switch to exclusive fullscreen on Alt+Enter behind GLFW's back; the key
	// callback below toggles the borderless mode instead
	IDXGIFactory* factory = nullptr;
	if (SUCCEEDED(app.swapChain->GetParent(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory))) && factory)
	{
		factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
		factory->Release();
	}

	if (!CreateRenderTarget(app))
	{
		ShutdownApp(app);
		return false;
	}

	app.input = new Input();
	app.input->Init(app.g_window);

	app.console = new Console();
	app.console->Init(app.input);
	Log_AttachConsole(app.console);

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGui::StyleColorsDark();

	ImGui_ImplGlfw_InitForOther(app.g_window, true);
	if (!ImGui_ImplDX11_Init(app.device, app.context))
	{
		ShutdownApp(app);
		return false;
	}

	glfwSetWindowUserPointer(app.g_window, &app);

	glfwSetKeyCallback(app.g_window, [](GLFWwindow* win, int key, int scancode, int action, int mods)
		{
			ImGui_ImplGlfw_KeyCallback(win, key, scancode, action, mods);
			// Windows queues a key's characters right after its key-down, before its key-up. On
			// layouts where the console key is a dead key, a second press sends two characters,
			// so everything up to the key-up is dropped. Any other key pressed meanwhile ends
			// it before its own character arrives.
			if (key == GLFW_KEY_GRAVE_ACCENT)
			{
				g_dropConsoleKeyChar = action != GLFW_RELEASE;
			}
			else if (action == GLFW_PRESS || action == GLFW_REPEAT)
			{
				g_dropConsoleKeyChar = false;
			}
			auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(win));
			if (ctx && key == GLFW_KEY_ENTER && action == GLFW_PRESS && (mods & GLFW_MOD_ALT))
			{
				// Through the cvar so vid_fullscreen always shows the current mode
				Cvar_Set("vid_fullscreen", ctx->fullscreen ? "0" : "1", false);
				return;
			}
			if (ctx && ctx->input)
			{
				ctx->input->OnKey(key, scancode, action, mods);
			}
		});

	glfwSetMouseButtonCallback(app.g_window, [](GLFWwindow* win, int button, int action, int mods)
		{
			ImGui_ImplGlfw_MouseButtonCallback(win, button, action, mods);
			auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(win));
			if (ctx && ctx->input)
			{
				ctx->input->OnMouseButton(button, action, mods);
			}
		});

	glfwSetCursorPosCallback(app.g_window, [](GLFWwindow* win, double xpos, double ypos)
		{
			ImGui_ImplGlfw_CursorPosCallback(win, xpos, ypos);
			auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(win));
			if (ctx && ctx->input)
			{
				ctx->input->OnCursorPos(xpos, ypos);
			}
		});

	glfwSetScrollCallback(app.g_window, [](GLFWwindow* win, double xoffset, double yoffset)
		{
			ImGui_ImplGlfw_ScrollCallback(win, xoffset, yoffset);
			auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(win));
			if (ctx && ctx->input)
			{
				ctx->input->OnScroll(xoffset, yoffset);
			}
		});

	glfwSetCharCallback(app.g_window, [](GLFWwindow* win, unsigned int codepoint)
		{
			if (g_dropConsoleKeyChar)
			{
				return;
			}
			ImGui_ImplGlfw_CharCallback(win, codepoint);
		});

	if (startFullscreen)
	{
		SetFullscreen(app, true);
	}

	return true;
}

bool ResizeSwapChain(AppContext& app, int width, int height)
{
	if (!app.swapChain || !app.device || !app.context || width <= 0 || height <= 0)
	{
		return false;
	}

	// ResizeBuffers fails while anything still references the old back buffers
	app.context->OMSetRenderTargets(0, nullptr, nullptr);
	if (app.renderTargetView)
	{
		app.renderTargetView->Release();
		app.renderTargetView = nullptr;
	}

	const HRESULT hr = app.swapChain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0);
	if (FAILED(hr))
	{
		Log_Printf(LogLevel::Error, "ResizeBuffers(%dx%d) failed: 0x%08X", width, height, static_cast<unsigned>(hr));
		// Keep drawing into the old buffers (stretched by DXGI) rather than into nothing
		CreateRenderTarget(app);
		return false;
	}

	app.width = width;
	app.height = height;
	if (!CreateRenderTarget(app))
	{
		Log_Write(LogLevel::Error, "Could not recreate the render target after resizing");
		return false;
	}

	Log_Printf(LogLevel::Info, "Resized to %dx%d", width, height);
	return true;
}

void SetFullscreen(AppContext& app, bool fullscreen)
{
	if (!app.g_window || fullscreen == app.fullscreen)
	{
		return;
	}

	if (fullscreen)
	{
		GLFWmonitor* monitor = GetWindowMonitor(app.g_window);
		const GLFWvidmode* mode = glfwGetVideoMode(monitor);
		if (!mode)
		{
			return;
		}

		// A maximised window keeps its maximised state under the new size; remember the normal one
		app.windowedMaximized = glfwGetWindowAttrib(app.g_window, GLFW_MAXIMIZED) == GLFW_TRUE;
		if (app.windowedMaximized)
		{
			glfwRestoreWindow(app.g_window);
		}
		glfwGetWindowPos(app.g_window, &app.windowedX, &app.windowedY);
		glfwGetWindowSize(app.g_window, &app.windowedWidth, &app.windowedHeight);

		// A plain undecorated window over the whole monitor, not a GLFW monitor window: those are
		// made topmost on Windows and would cover whatever the user alt-tabs to
		int monitorX = 0, monitorY = 0;
		glfwGetMonitorPos(monitor, &monitorX, &monitorY);
		glfwSetWindowAttrib(app.g_window, GLFW_DECORATED, GLFW_FALSE);
		glfwSetWindowMonitor(app.g_window, nullptr, monitorX, monitorY, mode->width, mode->height, GLFW_DONT_CARE);
	}
	else
	{
		glfwSetWindowAttrib(app.g_window, GLFW_DECORATED, GLFW_TRUE);
		glfwSetWindowMonitor(app.g_window, nullptr, app.windowedX, app.windowedY,
			app.windowedWidth, app.windowedHeight, GLFW_DONT_CARE);
		if (app.windowedMaximized)
		{
			glfwMaximizeWindow(app.g_window);
		}
	}
	app.fullscreen = fullscreen;
	Log_Printf(LogLevel::Info, "%s", fullscreen ? "Fullscreen (borderless)" : "Windowed");
}

void ShutdownApp(AppContext& app)
{
	if (ImGui::GetCurrentContext() != nullptr)
	{
		if (ImGui::GetIO().BackendRendererUserData != nullptr)
		{
			ImGui_ImplDX11_Shutdown();
		}
		if (ImGui::GetIO().BackendPlatformUserData != nullptr)
		{
			ImGui_ImplGlfw_Shutdown();
		}
		ImGui::DestroyContext();
	}

	Log_DetachConsole();
	delete app.console;
	app.console = nullptr;

	delete app.input;
	app.input = nullptr;

	if (app.renderTargetView) { app.renderTargetView->Release(); app.renderTargetView = nullptr; }
	if (app.swapChain) { app.swapChain->Release(); app.swapChain = nullptr; }
	if (app.context) { app.context->Release(); app.context = nullptr; }
	if (app.device) { app.device->Release(); app.device = nullptr; }

	if (app.g_window)
	{
		glfwDestroyWindow(app.g_window);
		app.g_window = nullptr;
	}

	glfwTerminate();
}