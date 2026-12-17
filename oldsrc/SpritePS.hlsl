cbuffer MaterialConstants : register(b1)
{
    float4 gTint;
    // > 0 for AlphaTest sprites and '{' textures: texels with less alpha are discarded.
    // Done here rather than with alpha-to-coverage, which is not guaranteed to cut anything
    // out of a single-sample render target.
    float gAlphaTestRef;
    float3 gPadding;
};

Texture2D gTexture : register(t0);
SamplerState gSampler : register(s0);

struct PSInput
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR;
    float2 uv : TEXCOORD0;
};

float4 main(PSInput input) : SV_TARGET
{
    float4 texColor = gTexture.Sample(gSampler, input.uv);
    if (gAlphaTestRef > 0.0f)
    {
        clip(texColor.a - gAlphaTestRef);
    }
    return texColor * input.Color * gTint;
}