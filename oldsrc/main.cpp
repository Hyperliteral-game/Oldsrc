#include "AppContext.h"

extern "C" __declspec(dllexport) int WINAPI Entry(
	HINSTANCE hInstance,
	HINSTANCE hPrevInstance,
	LPSTR lpCmdLine,
	int nShowCmd)
{
	(void)hInstance;
	(void)hPrevInstance;
	(void)lpCmdLine;
	(void)nShowCmd;

	AppContext app;
	if (!InitApp(app))
	{
		return -1;
	}

	if (!InitTriangle(app))
	{
		ShutdownApp(app);
		return -1;
	}

	while (!glfwWindowShouldClose(app.window))
	{
		glfwPollEvents();
		RenderTriangle(app);
		app.swapChain->Present(1, 0);
	}

	ShutdownTriangle();
	ShutdownApp(app);
	return 0;
}