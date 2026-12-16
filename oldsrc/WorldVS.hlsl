cbuffer FrameConstants : register(b0)
{
    row_major float4x4 gViewProjection;
    // Brightness of light styles 0..255, four per register (see Map_GetLightStyleValues)
    float4 gStyleValues[64];
};

cbuffer DrawConstants : register(b1)
{
    row_major float4x4 gModel; // Brush entity placement, identity for the world
    float4 gTint;
    float gAlphaTestRef;
    float gFullbright;
    float gSolidColor;
    float gPadding;
};

struct VSInput
{
    float3 Position : POSITION;
    float2 uv : TEXCOORD0;
    float2 lightmapUv : TEXCOORD1;
    uint4 styles : BLENDINDICES; // The face's up to 4 light styles, 255 = unused
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float2 lightmapUv : TEXCOORD1;
    // Constant over a face, so looked up once per vertex instead of once per pixel
    nointerpolation float4 styleScales : TEXCOORD2;
};

float StyleValue(uint style)
{
    return gStyleValues[style >> 2][style & 3];
}

PSInput main(VSInput input)
{
    PSInput output;
    const float4 worldPosition = mul(float4(input.Position, 1.0f), gModel);
    output.Position = mul(worldPosition, gViewProjection);
    output.uv = input.uv;
    output.lightmapUv = input.lightmapUv;
    output.styleScales = float4(StyleValue(input.styles.x), StyleValue(input.styles.y),
        StyleValue(input.styles.z), StyleValue(input.styles.w));
    return output;
}
