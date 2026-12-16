#include "api.h"
#include "AppContext.h"
#include "Cvar.h"
#include "exports_log.h"
#include "Render2D.h"
#include "Sound.h"

namespace
{
	AppContext g_engineAppContext{};

	EngineAPI& GetEngineAPISingleton()
	{
		static EngineAPI instance{};
		return instance;
	}
}

AppContext& GetAppContext()
{
	return g_engineAppContext;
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
	eng.GetWindow_a = Engine_GetWindow_Impl;
	eng.GetScreenSize_a = Render2D_GetScreenSize;

	/*
	Logging
	*/
	eng.Print_a = Engine_Print;
	eng.PrintInt_a = print_int_impl;

	/*
	Texture
	*/
	eng.LoadWad3TextureByName_a = Render2D_LoadWad3TextureByName;
	eng.CreateTextureIndexed8_a = Render2D_CreateTextureIndexed8;
	eng.GetTextureSize_a = Render2D_GetTextureSize;
	eng.DrawTexture_a = Render2D_DrawTexture;
	eng.FreeTexture_a = Render2D_FreeTexture;

	/*
	Sprite
	*/
	eng.LoadSprite_a = Render2D_LoadSprite;
	eng.GetSpriteInfo_a = Render2D_GetSpriteInfo;
	eng.GetSpriteFrameInterval_a = Render2D_GetSpriteFrameInterval;
	eng.DrawSprite_a = Render2D_DrawSprite;
	eng.FreeSprite_a = Render2D_FreeSprite;

	/*
	Cvars
	*/
	eng.RegisterCvar_a = Cvar_RegisterForGame;
	eng.SetCvar_a = Cvar_SetForGame;
	eng.GetCvarFloat_a = Cvar_GetFloatForGame;
	eng.GetCvarInt_a = Cvar_GetIntForGame;
	eng.GetCvarBool_a = Cvar_GetBoolForGame;
	eng.GetCvarString_a = Cvar_GetStringForGame;

	/*
	Sound
	*/
	eng.PrecacheSound_a = Sound_PrecacheForGame;
	eng.EmitSound_a = Sound_EmitForGame;
	eng.StopSound_a = Sound_StopForGame;
	eng.SetListener_a = Sound_SetListener;
}