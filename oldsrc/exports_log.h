#pragma once

#include "defines.h"
#include <windows.h>

// Severity passed to Engine_Print / EngineAPI::Print_a; the engine logger maps it
// to info, warning or error (colour in the in-game console, tag in oldsrc.log).
enum SysErrCode : int
{
	SYS_OK = 0,
	SYS_WARNING = 1,
	SYS_ERROR = 2,
	SYS_FATAL = 3,
};

// Engine exports
extern "C" DLL_EXPORT void print_int_impl(i32 i);

extern "C" DLL_EXPORT int Engine_Print(const char* msg, enum SysErrCode code);