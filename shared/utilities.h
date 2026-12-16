#pragma once

#include <GLFW/glfw3.h>
#include "defines.h"

struct AppContext;

extern GLFWwindow* g_Window;
extern AppContext app;

extern "C" DLL_EXPORT void* Engine_GetWindow_Impl();