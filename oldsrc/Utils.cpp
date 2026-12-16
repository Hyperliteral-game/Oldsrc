#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define GLFW_INCLUDE_NONE
#include "utilities.h"
#include <print>
#include <GLFW/glfw3.h>
#include <cstdio>
#include "AppContext.h"
#include <utilities.h>
#include "api.h"

#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#define GLFW_NATIVE_INCLUDE_NONE
#include <windows.h>
#include <GLFW/glfw3native.h>
#endif

extern "C" DLL_EXPORT void* Engine_GetWindow_Impl()
{
    if (EngineAPI* engineApi = GetEngineAPI())
    {
        if (engineApi->appcontext_s)
        {
            return engineApi->appcontext_s->g_window;
        }
    }
    return nullptr;
}

GLFWwindow* g_Window = nullptr;
AppContext app;