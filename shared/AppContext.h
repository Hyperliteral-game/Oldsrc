#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <GLFW/glfw3.h>
#include "../shared/api.h"

#include "../oldsrc/Console.h"
#include "../oldsrc/Input.h"

struct AppContext
{
	GLFWwindow* g_window = nullptr;
	int width = 0;
	int height = 0;

	ID3D11Device* device = nullptr;
	ID3D11DeviceContext* context = nullptr;
	IDXGISwapChain* swapChain = nullptr;
	ID3D11RenderTargetView* renderTargetView = nullptr;
	D3D11_VIEWPORT viewport = {};

	Input* input = nullptr;
	Console* console = nullptr;
};

// The engine's single AppContext (engine side only; the game never sees it).
AppContext& GetAppContext();

bool InitApp(AppContext& app);
void ShutdownApp(AppContext& app);