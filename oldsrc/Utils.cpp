#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "AppContext.h"
#include "utilities.h"
#include "api.h"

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
