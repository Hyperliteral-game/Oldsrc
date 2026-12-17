cbuffer SkyConstants : register(b0)
{
    // The camera's rotation and projection without its position, so the sky cube stays centred
    // on the eye and never gets closer however far the camera flies
    row_major float4x4 gViewProjection;
};

struct VSInput
{
    float3 direction : POSITION;
    float2 uv : TEXCOORD0;
    uint side : TEXCOORD1; // Slice of the sky texture array
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 uv : TEXCOORD0;
    nointerpolation uint side : TEXCOORD1;
};

PSInput main(VSInput input)
{
    PSInput output;
    output.Position = mul(float4(input.direction, 1.0f), gViewProjection);
    // The cube is drawn first with depth off and everything else covers it, so its depth does
    // not matter; half of w keeps it inside the clip volume however small the cube is
    output.Position.z = output.Position.w * 0.5f;
    output.uv = input.uv;
    output.side = input.side;
    return output;
}
