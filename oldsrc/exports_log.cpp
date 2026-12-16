#include "exports_log.h"
#include "Log.h"

namespace
{
    LogLevel ToLogLevel(SysErrCode code)
    {
        if (code == SYS_WARNING)
        {
            return LogLevel::Warning;
        }
        if (code >= SYS_ERROR)
        {
            return LogLevel::Error;
        }
        return LogLevel::Info;
    }
}

extern "C" DLL_EXPORT
void print_int_impl(i32 i)
{
    Log_Printf(LogLevel::Info, "[TEST] The integer is: %d", i);
}

extern "C" DLL_EXPORT int Sys_FError(const char* msg, enum SysErrCode code)
{
    Log_Write(LogLevel::Error, msg);
#ifdef _WIN32
    MessageBoxA(NULL, msg, "FATAL ERROR", MB_ICONERROR | MB_OK);
#endif
    return code;
}

extern "C" DLL_EXPORT int Engine_Print(const char* msg, SysErrCode code)
{
    Log_Write(ToLogLevel(code), msg);
    return code;
}
