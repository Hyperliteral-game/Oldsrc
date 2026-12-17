cbuffer DrawConstants : register(b1)
{
    row_major float4x4 gModel;
    float4 gTint; // rgb multiplies the colour, a is the draw's opacity (renderamt)
    float gAlphaTestRef; // > 0 for '{' textures: texels with less alpha are cut out
    float gFullbright; // 1 = ignore the lightmap (translucent brush entities, special faces)
    float2 gPadding;
};

cbuffer GammaConstants : register(b2)
{
    float gTextureExponent; // texgamma / gamma
    float gLightGamma;
    float gInverseGamma; // 1 / gamma
    float gBrightness; // 0..2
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

// GoldSrc's lineargammatable: linear light through the brightness curve, which raises the
// darkest part of the range (below g3) more the higher the brightness, then into screen gamma
float3 LinearLightToScreen(float3 light)
{
    float g3 = 0.125f - gBrightness * gBrightness * 0.075f;
    if (gBrightness > 1.0f)
    {
        light *= gBrightness;
        g3 = 0.05f;
    }
    const float3 lifted = light <= g3 ? light / g3 * 0.125f : 0.125f + (light - g3) / (1.0f - g3) * 0.875f;
    return pow(max(lifted, 0.0f), gInverseGamma);
}

float4 main(PSInput input) : SV_TARGET
{
    const float4 texel = gTexture.Sample(gTextureSampler, input.uv);
    if (gAlphaTestRef > 0.0f)
    {
        clip(texel.a - gAlphaTestRef);
    }

    // As GoldSrc's R_BuildLightMap, the raw lightmaps of a face are scaled by their style's
    // current brightness and summed before lightgamma, so a style at half brightness shows half
    // the light on screen (and matches the studio models' R_LightPoint, which sums raw values)
    float3 light = 0.0f;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        if (input.styleScales[i] > 0.0f)
        {
            light += gLightmap.Sample(gLightmapSampler, float3(input.lightmapUv, i)).rgb * input.styleScales[i];
        }
    }
    light = LinearLightToScreen(pow(max(light, 0.0f), gLightGamma));
    // Overbright as in GoldSrc: a lightmap value of 128 already shows the texture at full
    // brightness and brighter light saturates, so the lighting is doubled and clamped
    light = saturate(light * 2.0f);
    light = lerp(light, (1.0f).xxx, gFullbright);

    const float3 color = pow(max(texel.rgb, 0.0f), gTextureExponent) * light * gTint.rgb;
    return float4(color, texel.a * gTint.a);
}
