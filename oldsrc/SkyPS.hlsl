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
    return float4(gSky.Sample(gSkySampler, float3(input.uv, input.side)).rgb, 1.0f);
}
