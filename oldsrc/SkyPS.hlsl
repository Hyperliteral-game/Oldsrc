cbuffer GammaConstants : register(b2)
{
    float gTextureExponent; // texgamma / gamma
    float gLightGamma;
    float gInverseGamma; // 1 / gamma
    float gBrightness; // 0..2
};

Texture2DArray gSky : register(t0);
SamplerState gSkySampler : register(s0);

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 uv : TEXCOORD0;
    nointerpolation uint side : TEXCOORD1;
};

float4 main(PSInput input) : SV_TARGET
{
    // Sky images are textures to GoldSrc and get the same texture gamma
    const float3 color = gSky.Sample(gSkySampler, float3(input.uv, input.side)).rgb;
    return float4(pow(max(color, 0.0f), gTextureExponent), 1.0f);
}
