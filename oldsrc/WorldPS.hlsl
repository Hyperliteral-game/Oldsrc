cbuffer DrawConstants : register(b1)
{
    row_major float4x4 gModel;
    float4 gTint; // rgb multiplies the colour, a is the draw's opacity (renderamt)
    float gAlphaTestRef; // > 0 for '{' textures: texels with less alpha are cut out
    float gFullbright; // 1 = ignore the lightmap (translucent brush entities, special faces)
    float gSolidColor; // 1 = draw gTint as a flat colour (sky until there is a skybox)
    float gPadding;
};

Texture2D gTexture : register(t0);
// One slice per light style slot of a face: slice i holds every face's lightmap for its i-th style
Texture2DArray gLightmap : register(t1);
SamplerState gTextureSampler : register(s0);
SamplerState gLightmapSampler : register(s1);

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float2 lightmapUv : TEXCOORD1;
    nointerpolation float4 styleScales : TEXCOORD2;
};

float4 main(PSInput input) : SV_TARGET
{
    const float4 texel = gTexture.Sample(gTextureSampler, input.uv);
    if (gAlphaTestRef > 0.0f)
    {
        clip(texel.a - gAlphaTestRef);
    }

    // The styles of a face add up, each lightmap scaled by its style's current brightness
    float3 light = 0.0f;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        if (input.styleScales[i] > 0.0f)
        {
            light += gLightmap.Sample(gLightmapSampler, float3(input.lightmapUv, i)).rgb * input.styleScales[i];
        }
    }
    // Overbright as in GoldSrc: a lightmap value of 128 already shows the texture at full
    // brightness and brighter light saturates, so the lighting is doubled and clamped
    light = saturate(light * 2.0f);
    light = lerp(light, (1.0f).xxx, gFullbright);

    const float3 color = lerp(texel.rgb * light, (1.0f).xxx, gSolidColor) * gTint.rgb;
    return float4(color, texel.a * gTint.a);
}
