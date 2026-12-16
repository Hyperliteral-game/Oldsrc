#include "AppContext.h"
#include "api.h"
#include <defines.h>

EngineAPI* api = nullptr;

extern "C" __declspec(dllexport) void SetEngineAPI(EngineAPI* engineApi)
{
    api = engineApi;
}
