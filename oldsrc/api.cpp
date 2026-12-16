#include "api.h"
#include "AppContext.h"

namespace
{
	AppContext g_engineAppContext{};

	EngineAPI& GetEngineAPISingleton()
	{
		static EngineAPI instance{};
		return instance;
	}
}

extern "C" DLL_EXPORT
EngineAPI* GetEngineAPI()
{
	return &GetEngineAPISingleton();
}

extern "C" DLL_EXPORT
void InitializeEngineAPI()
{
	EngineAPI& eng = GetEngineAPISingleton();
	/*
	Global
	*/
	eng.ShutdownApp_a = ShutdownApp;
	eng.GetWindow_a = Engine_GetWindow_Impl;
	eng.appcontext_s = &g_engineAppContext;

	/*
	Logging
	*/
	eng.Print_a = Engine_Print;
	eng.PrintInt_a = print_int_impl;

	/*
	Texture
	*/
	eng.LoadWad3TextureByName_a = LoadWad3TextureByName;
	eng.CreateTexture2DFromIndexed8_a = CreateTexture2DFromIndexed8;
	eng.LoadSprGSFromFile_a = LoadSprGSFromFile;
	eng.CreateSprGSBlendState_a = CreateSprGSBlendState;
}