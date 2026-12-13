#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <GLFW/glfw3.h>

struct AppContext
{
	GLFWwindow* window = nullptr;
	int width = 0;
	int height = 0;

	ID3D11Device* device = nullptr;
	ID3D11DeviceContext* context = nullptr;
	IDXGISwapChain* swapChain = nullptr;
	ID3D11RenderTargetView* renderTargetView = nullptr;
	D3D11_VIEWPORT viewport = {};
};

bool InitApp(AppContext& app);
void ShutdownApp(AppContext& app);

bool InitTriangle(AppContext& app);
void RenderTriangle(AppContext& app);
void ShutdownTriangle(void);