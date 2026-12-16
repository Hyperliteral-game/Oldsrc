#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "AppContext.h"
#include "utilities.h"
#include "api.h"

extern "C" DLL_EXPORT void* Engine_GetWindow_Impl()
{
    return GetAppContext().g_window;
}
