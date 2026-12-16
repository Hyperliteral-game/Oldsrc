#pragma once

#include "defines.h"
#include "api.h"
#include <windows.h>

// Engine exports
extern "C" DLL_EXPORT void print_int_impl(i32 i);

extern "C" DLL_EXPORT int Engine_Print(const char* msg, enum SysErrCode code);