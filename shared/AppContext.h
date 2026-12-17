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
	int width = 0;  // Back buffer size. Before InitApp: the requested window size (0 = default)
	int height = 0;
	bool fullscreen = false; // Borderless window covering the monitor. Before InitApp: requested

	// Window position and size to return to when leaving fullscreen
	int windowedX = 0;
	int windowedY = 0;
	int windowedWidth = 0;
	int windowedHeight = 0;
	bool windowedMaximized = false;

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

// Recreates the back buffer and its render target view at a new framebuffer size and updates
// app.width/height and the viewport. Sizes of 0 (minimised window) are refused.
bool ResizeSwapChain(AppContext& app, int width, int height);

// Switches between a normal window and a borderless window covering the monitor the window is
// on. The swap chain is resized by the main loop when it sees the new framebuffer size.
void SetFullscreen(AppContext& app, bool fullscreen);