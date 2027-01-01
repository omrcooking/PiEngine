cbuffer FrameCB : register(b0)
{
    row_major float4x4 gViewProj;
    row_major float4x4 gPrevViewProj;
    row_major float4x4 gLightViewProj;
    row_major float4x4 gReflectionViewProj;
    float4 gCameraPos;
    float4 gSunDirAndIntensity;
    float4 gSunColorAndAmbient;
    float4 gBackgroundColor;
    float4 gShadowParams;  // x=enabled, y=strength, z=invSize, w=isReflectionPass
    float4 gPostParams;    // x=bloomEnabled, y=bloomThreshold, z=bloomIntensity, w=acesEnabled
    float4 gRenderParams;  // x=exposure, y=planarReflEnabled, z=jitterX, w=jitterY
    float4 gLightMeta;     // x=localLightCount (0..8), y=fogDensity
    float4 gLightPosRange[8];   // xyz=position, w=range
    float4 gLightColorInt[8];   // xyz=linear color, w=intensity
    float4 gLightDirCone[8];    // xyz=direction, w=cos(spotHalfAngle) or 2.0 for point
};

cbuffer ObjectCB : register(b1)
{
    row_major float4x4 gWorld;
    row_major float4x4 gNormalMatrix;
    row_major float4x4 gPrevWorld;
    float4 gBaseColorAndRoughness;
    float4 gMaterialParams;  // x=metallic, y=selected, z=useAlbedo, w=useNormal
    float4 gMaterialFlags2;  // x=useRoughness, y=useAO, z=noiseStrength, w=noiseScale
    float4 gEmissiveAndInt;  // xyz=emissiveColor(linear), w=emissiveIntensity
    float4 gSssColorAndStr;  // xyz=sssColor(linear), w=sssStrength
    float4 gReflectParams;   // x=planarReflective, y=reflectivity, z=isDlss, w=viewMode (0=Lit,1=Unlit,2=Wireframe,3=Normals)
    float4 gWaterParams;     // x=isWater, y=waveSpeed, z=waveScale, w=waveStrength
};

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD;
};

float4 VSMain(VSInput input) : SV_POSITION
{
    float4 worldPos = mul(float4(input.position, 1.0), gWorld);
    return mul(worldPos, gLightViewProj);
}
