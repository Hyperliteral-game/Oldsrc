cbuffer StudioFrame : register(b0)
{
    row_major float4x4 gViewProjection;
    float4 gEye; // xyz: camera position
    float4 gViewRight; // xyz: camera right vector, for chrome
};

// One instance: the light it stands in and its bones, already placed in the world
cbuffer StudioInstance : register(b1)
{
    float4 gLightColor; // rgb: colour of the light, brightest channel 1
    float4 gLightVector; // xyz: direction the light travels
    float gAmbientLight; // 0..255, as GoldSrc's ambientlight
    float gShadeLight; // 0..255, as GoldSrc's shadelight
    float gLambert; // wrap of the shading, GoldSrc's lambert 1.5
    float gRenderAlpha; // renderamt / 255 for blended render modes, else 1
    float4 gBones[128 * 3]; // three rows of a 3x4 matrix per bone
};

cbuffer StudioMesh : register(b3)
{
    float2 gTexelScale; // 1 / texture size: the model stores texture coordinates in texels
    float gChrome;
    float gFlatShade;
    float gFullbright;
    float gAlphaTestRef;
    float2 gMeshPadding;
};

struct VSInput
{
    float3 position : POSITION; // in its bone's space
    float3 normal : NORMAL; // in its own bone's space
    float2 texel : TEXCOORD0;
    uint4 bones : BLENDINDICES; // x: vertex bone, y: normal bone
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float illum : TEXCOORD1; // 0..1 = GoldSrc's illum 0..255
};

float3 BoneTransform(uint bone, float3 p)
{
    const float4 v = float4(p, 1.0f);
    return float3(dot(gBones[bone * 3 + 0], v), dot(gBones[bone * 3 + 1], v), dot(gBones[bone * 3 + 2], v));
}

float3 BoneRotate(uint bone, float3 v)
{
    return float3(dot(gBones[bone * 3 + 0].xyz, v), dot(gBones[bone * 3 + 1].xyz, v), dot(gBones[bone * 3 + 2].xyz, v));
}

PSInput main(VSInput input)
{
    PSInput output;
    const float3 worldPosition = BoneTransform(input.bones.x, input.position);
    const float3 normal = normalize(BoneRotate(input.bones.y, input.normal));
    output.Position = mul(float4(worldPosition, 1.0f), gViewProjection);

    // GoldSrc's per-vertex studio lighting (R_StudioLighting): ambient everywhere plus the shade
    // light, taken away again on the side turned from the light. The lambert wrap moves the
    // terminator past 90 degrees, so only faces looking well away from the light get darker.
    float illum = gAmbientLight;
    if (gFlatShade > 0.0f)
    {
        illum += gShadeLight * 0.8f;
    }
    else
    {
        float lightCos = min(dot(normal, gLightVector.xyz), 1.0f);
        illum += gShadeLight;
        lightCos = (lightCos + (gLambert - 1.0f)) / gLambert;
        if (lightCos > 0.0f)
        {
            illum -= gShadeLight * lightCos;
        }
        illum = max(illum, 0.0f);
    }
    output.illum = min(illum, 255.0f) / 255.0f;

    if (gChrome > 0.0f)
    {
        // R_StudioSetupChrome: two axes built per bone from the direction between the eye and
        // the bone, and the normal's position along them picks the texel (64 texels across the
        // full -1..1 range, the size studiomdl gives chrome textures)
        const uint bone = input.bones.y;
        const float3 boneOrigin = float3(gBones[bone * 3 + 0].w, gBones[bone * 3 + 1].w, gBones[bone * 3 + 2].w);
        const float3 direction = normalize(boneOrigin - gEye.xyz);
        const float3 chromeUp = normalize(cross(direction, gViewRight.xyz));
        const float3 chromeRight = normalize(cross(direction, chromeUp));
        output.uv = float2((dot(normal, chromeRight) + 1.0f) * 32.0f, (dot(normal, chromeUp) + 1.0f) * 32.0f) * gTexelScale;
    }
    else
    {
        output.uv = input.texel * gTexelScale;
    }
    return output;
}
