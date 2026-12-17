cbuffer StudioInstance : register(b1)
{
    float4 gLightColor;
    float4 gLightVector;
    float gAmbientLight;
    float gShadeLight;
    float gLambert;
    float gRenderAlpha; // renderamt / 255 for blended render modes, else 1
    float4 gBones[128 * 3];
};

cbuffer GammaConstants : register(b2)
{
    float gTextureExponent; // texgamma / gamma
    float gLightGamma;
    float gInverseGamma; // 1 / gamma
    float gBrightness; // 0..2
};

cbuffer StudioMesh : register(b3)
{
    float2 gTexelScale;
    float gChrome;
    float gFlatShade;
    float gFullbright; // 1 = texture at full brightness, no lighting
    float gAlphaTestRef; // > 0 for masked textures: texels with less alpha are cut out
    float2 gMeshPadding;
};

Texture2D gTexture : register(t0);
SamplerState gTextureSampler : register(s0);

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float illum : TEXCOORD1;
};

// The same curve as WorldPS.hlsl (GoldSrc's lineargammatable), so a model and the wall next to
// it react alike to gamma and brightness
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

    // GoldSrc looks illum up in lightgammatable: lightmap gamma into linear light, then the
    // brightness curve and the screen gamma, as the world's lightmaps. Models are not
    // overbright: illum already goes up to 255 where a lightmap value of 128 would.
    float3 light = LinearLightToScreen(pow(max(input.illum, 0.0f), gLightGamma).xxx) * gLightColor.rgb;
    light = lerp(light, (1.0f).xxx, gFullbright);

    const float3 color = pow(max(texel.rgb, 0.0f), gTextureExponent) * light;
    return float4(color, texel.a * gRenderAlpha);
}
