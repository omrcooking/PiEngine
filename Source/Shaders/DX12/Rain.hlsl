cbuffer RainCB : register(b0)
{
    row_major float4x4 gViewProj;
    float4 gCamAndTime; // xyz=camPos, w=timeSec
    float4 gRainParams; // x=intensity (0..1)
};

struct VSIn
{
    float3 position : POSITION;
    float  endFlag  : TEXCOORD0;
};

struct PSIn
{
    float4 pos     : SV_POSITION;
    float  endFlag : TEXCOORD0;
};

PSIn VSMain(VSIn input)
{
    float3 box = float3(90.0, 40.0, 90.0);
    float t = gCamAndTime.w;
    float3 p = input.position;
    p.y -= t * 34.0;
    p.x += t * 4.0;
    float3 rel = p - gCamAndTime.xyz + box * 0.5;
    p = rel - box * floor(rel / box) - box * 0.5 + gCamAndTime.xyz;
    p += float3(0.12, -1.15, 0.0) * input.endFlag;
    PSIn o;
    o.pos = mul(float4(p, 1.0), gViewProj);
    o.endFlag = input.endFlag;
    return o;
}

float4 PSMain(PSIn input) : SV_TARGET
{
    float a = saturate(gRainParams.x) * (0.58 - 0.42 * input.endFlag);
    return float4(0.62, 0.72, 0.95, a);
}
