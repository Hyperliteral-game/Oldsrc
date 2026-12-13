#pragma once

#include <cstdint>
#include <vector>
#include <d3d11.h>

struct IndexedTexture8
{
    uint32_t width = 0;
    uint32_t height = 0;
    bool transparentMask = false; // True for '{'-prefixed GoldSrc textures (index 255 = alpha 0)
    std::vector<uint8_t> indices; // width * height bytes
    uint8_t palette[256 * 3] = {}; // 256 RGB triplets
};

bool CreateTexture2DFromRGBA8(
    ID3D11Device* device,
    uint32_t width,
    uint32_t height,
    const uint8_t* rgbaPixels,
    ID3D11Texture2D** outTexture,
    ID3D11ShaderResourceView** outSrv);

bool CreateTexture2DFromIndexed8(
    ID3D11Device* device,
    const IndexedTexture8& src,
    ID3D11Texture2D** outTexture,
    ID3D11ShaderResourceView** outSrv);

bool LoadWad3TextureByName(
    const char* wadPath,
    const char* textureName,
    IndexedTexture8& outTexture);

bool LoadFirstWad3Texture(
    const char* wadPath,
    IndexedTexture8& outTexture);