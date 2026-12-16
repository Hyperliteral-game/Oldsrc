#include "AppContext.h"
#include "Input.h"
#include "Console.h"
#include "Log.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_glfw.h>

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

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

	app.width = mode->width;
	app.height = mode->height;

	glfwWindowHint(GLFW_RED_BITS, mode->redBits);
	glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
	glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
	glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

	app.g_window = glfwCreateWindow(app.width, app.height, "OldSrc", nullptr, nullptr);
	if (!app.g_window)
	{
		glfwTerminate();
		return false;
	}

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

	ID3D11Texture2D* backBuffer = nullptr;
	hr = app.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer));
	if (SUCCEEDED(hr) && backBuffer)
	{
		hr = app.device->CreateRenderTargetView(backBuffer, nullptr, &app.renderTargetView);
		backBuffer->Release();
	}

	if (FAILED(hr) || !app.renderTargetView)
	{
		ShutdownApp(app);
		return false;
	}

	app.viewport.TopLeftX = 0.0f;
	app.viewport.TopLeftY = 0.0f;
	app.viewport.Width = static_cast<float>(app.width);
	app.viewport.Height = static_cast<float>(app.height);
	app.viewport.MinDepth = 0.0f;
	app.viewport.MaxDepth = 1.0f;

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
			auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(win));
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
			auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(win));
			if (ctx && ctx->console && ctx->console->OnChar(codepoint))
			{
				return;
			}
			ImGui_ImplGlfw_CharCallback(win, codepoint);
		});

	return true;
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