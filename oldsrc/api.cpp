#include "api.h"
#include "AppContext.h"
#include "Cvar.h"
#include "ChangeLevel.h"
#include "Combat.h"
#include "DebugPanel.h"
#include "Entity.h"
#include "EntityWorld.h"
#include "exports_log.h"
#include "GameInput.h"
#include "HudText.h"
#include "Render2D.h"
#include "Sound.h"
#include "StudioModel.h"
#include "WorldCollision.h"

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
	Studio models
	*/
	eng.LoadModel_a = Studio_LoadModelForGame;
	eng.GetModelInfo_a = Studio_GetModelInfoForGame;
	eng.GetModelSequenceInfo_a = Studio_GetSequenceInfoForGame;
	eng.FreeModel_a = Studio_FreeModelForGame;
	eng.SpawnModelInstance_a = Studio_SpawnInstanceForGame;
	eng.SetModelInstanceTransform_a = Studio_SetInstanceTransformForGame;
	eng.SetModelInstanceSequence_a = Studio_SetInstanceSequenceForGame;
	eng.SetModelInstanceAppearance_a = Studio_SetInstanceAppearanceForGame;
	eng.SetModelInstanceVisible_a = Studio_SetInstanceVisibleForGame;
	eng.GetModelInstanceFrame_a = Studio_GetInstanceFrameForGame;
	eng.FreeModelInstance_a = Studio_FreeInstanceForGame;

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
	eng.SetListener_a = Sound_SetListenerForGame;

	/*
	Entities
	*/
	eng.RegisterEntityClass_a = EntityApi_RegisterClass;
	eng.GetEntityCount_a = EntityApi_GetCount;
	eng.GetEntityByIndex_a = EntityApi_GetByIndex;
	eng.FindEntityByClassname_a = EntityApi_FindByClassname;
	eng.FindEntityByTargetname_a = EntityApi_FindByTargetname;
	eng.FindEntityInSphere_a = EntityApi_FindInSphere;
	eng.IsEntityValid_a = EntityApi_IsValid;
	eng.GetEntityKeyValue_a = EntityApi_GetKeyValue;
	eng.SetEntityKeyValue_a = EntityApi_SetKeyValue;
	eng.GetEntityKeyCount_a = EntityApi_GetKeyCount;
	eng.GetEntityKeyByIndex_a = EntityApi_GetKeyByIndex;
	eng.GetEntityOrigin_a = EntityApi_GetOrigin;
	eng.SetEntityOrigin_a = EntityApi_SetOrigin;
	eng.GetEntityAngles_a = EntityApi_GetAngles;
	eng.SetEntityAngles_a = EntityApi_SetAngles;
	eng.SetEntityModel_a = EntityApi_SetModel;
	eng.SpawnEntity_a = EntityApi_Spawn;
	eng.RemoveEntity_a = EntityApi_Remove;
	eng.SetEntityThink_a = EntityApi_SetThink;
	eng.SetEntityTouch_a = EntityApi_SetTouch;
	eng.SetEntityUse_a = EntityApi_SetUse;
	eng.UseEntity_a = EntityApi_Use;
	eng.UseEntityTargets_a = EntityApi_UseTargets;
	eng.FireTargets_a = EntityApi_FireTargets;
	eng.GetEntityTime_a = EntityApi_GetTime;

	/*
	Collision
	*/
	eng.PointContents_a = World_PointContentsForGame;
	eng.TraceLine_a = World_TraceLineForGame;
	eng.TraceHull_a = World_TraceHullForGame;
	eng.TraceBox_a = World_TraceBoxForGame;

	eng.ChangeLevel_a = ChangeLevelApi_Request;

	eng.SetEntityClassDefaults_a = EntityApi_SetClassDefaults;
	eng.GetEntityClassDefaults_a = EntityApi_GetClassDefaults;

	/*
	Combat
	*/
	eng.SetEntityDamageHandlers_a = Combat_SetEntityDamageHandlers;
	eng.DamageEntity_a = Combat_DamageEntity;
	eng.TraceBullet_a = Combat_TraceBullet;
	eng.GetView_a = Combat_GetView;
	eng.GetInputButtons_a = GameInput_GetButtons;
	eng.TakeWeaponSelect_a = GameInput_TakeWeaponSelect;
	eng.PollModelEvents_a = Studio_PollEventsForGame;
	eng.SetModelInstanceViewModel_a = Studio_SetInstanceViewModelForGame;
	eng.AddDecal_a = Combat_AddDecal;
	eng.AddMuzzleFlash_a = Combat_AddMuzzleFlash;
	eng.DrawText_a = HudText_Add;
	eng.DrawDebugLine_a = Combat_DrawDebugLine;

	/*
	Scripted sequences
	*/
	eng.SetScriptActorOps_a = Entity_SetScriptActorOps;

	/*
	Files, commands and the debug panel
	*/
	eng.ReadTextFile_a = DebugApi_ReadTextFile;
	eng.GetFileTime_a = DebugApi_GetFileTime;
	eng.GetMapName_a = DebugApi_GetMapName;
	eng.RegisterCommand_a = DebugApi_RegisterCommand;
	eng.RegisterTunable_a = DebugApi_RegisterTunable;
	eng.ClearTunables_a = DebugApi_ClearTunables;
	eng.SetDebugPanelOps_a = DebugApi_SetPanelOps;
}