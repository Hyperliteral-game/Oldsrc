// api.h
#pragma once

#include "defines.h"
#include <utilities.h>
#include "../oldsrc/WadGS.h"
#include "../oldsrc/SprGS.h"
#include "../oldsrc/exports_log.h"

struct AppContext;

typedef int(*PrintFunc_a)(const char*, enum SysErrCode);
typedef void(*PrintIntFunc_a)(i32);
typedef void* (*GetWindowFunc_a)();
typedef bool (*LoadWad3TextureByNameFunc_a)(const char*, const char*, IndexedTexture8&);
typedef void (*ShutdownAppFunc_a)(AppContext&);
typedef bool (*CreateSprGSBlendStateFunc_a)(ID3D11Device*, SprTexFormat, ID3D11BlendState**);
typedef bool (*LoadSprGSFromFileFunc_a)(const char*, SpriteGS&);
typedef bool (*CreateTexture2DFromIndexed8Func_a)(
    ID3D11Device*,
    const IndexedTexture8&,
    ID3D11Texture2D**,
    ID3D11ShaderResourceView**);

struct EngineAPI
{
    PrintFunc_a Print_a;
    PrintIntFunc_a PrintInt_a;
    GetWindowFunc_a GetWindow_a;
    LoadWad3TextureByNameFunc_a LoadWad3TextureByName_a;
    CreateTexture2DFromIndexed8Func_a CreateTexture2DFromIndexed8_a;
    ShutdownAppFunc_a ShutdownApp_a;
    AppContext* appcontext_s;
    LoadSprGSFromFileFunc_a LoadSprGSFromFile_a;
    CreateSprGSBlendStateFunc_a CreateSprGSBlendState_a;
};

extern EngineAPI* api;

extern "C" DLL_EXPORT void InitializeEngineAPI();
extern "C" DLL_EXPORT EngineAPI* GetEngineAPI();

inline EngineAPI* Engine()
{
    return GetEngineAPI();
}