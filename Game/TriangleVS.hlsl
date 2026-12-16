cbuffer FrameConstants : register(b0)
{
    row_major float4x4 gTransform;
};

struct VSInput
{
    float2 Position : POSITION;
    float4 Color : COLOR;
    float2 uv : TEXCOORD0;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR;
    float2 uv : TEXCOORD0;
};

PSInput main(VSInput input)
{
    PSInput output;
    output.Position = mul(float4(input.Position, 0.0f, 1.0f), gTransform);
    output.Color = input.Color;
    output.uv = input.uv;
    return output;
}