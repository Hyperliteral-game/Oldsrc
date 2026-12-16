#include "exports_log.h"
#include <print>

extern "C" DLL_EXPORT
void print_int_impl(i32 i)
{
    std::print("[TEST] The integer is: {}\n", i);
}

static FILE* g_logFile = nullptr;

static void EnsureLogFile()
{
#ifdef _WIN32
    if (!g_logFile)
    {
        fopen_s(&g_logFile, "engine.log", "a");
    }
#else
    if (!g_logFile)
    {
        g_logFile = fopen("engine.log", "a");
    }
#endif
}

extern "C" DLL_EXPORT int Sys_FError(const char* msg, enum SysErrCode code)
{
#ifdef _WIN32
    MessageBoxA(NULL, msg, "FATAL ERROR", MB_ICONERROR | MB_OK);
#else
    fprintf(stderr, "FATAL ERROR: %s\n", msg);
#endif
    return code;
}

extern "C" DLL_EXPORT int Engine_Print(const char* msg, SysErrCode code)
{
    EnsureLogFile();

    if (g_logFile)
    {
        fprintf(g_logFile, "[%d] %s\n", code, msg);
        fflush(g_logFile); // important for crash debugging
    }

#ifdef _WIN32
    // optional: still useful during development
    OutputDebugStringA(msg);
    OutputDebugStringA("\n");
#else
    fprintf(stdout, "Engine: %s\n", msg);
#endif

    return code;
}
