cbuffer GrassCB : register(b0)
{
    row_major float4x4 gViewProj;
    float4 gCamAndTime;     // xyz=camPos, w=timeSec
    float4 gSunDirAndInt;   // xyz=sunDir, w=sunIntensity
    float4 gSunColorAndFog; // rgb=sunColor, w=fogDensity
    float4 gFogColor;       // rgb=fogColor, w=stampCount
    float4 gMaskParams;     // x=halfExtent, y=hasMask
    float4 gHeightParams;   // x=halfExtent, y=minY, z=maxY, w=hasHeightmap
    float4 gStamps[16];     // xy=worldXZ, z=radius, w=strength(0..1)
    float4 gStampDirs[16];  // xy=pushDirXZ
};

Texture2D gGrassMask : register(t0);
Texture2D gGrassHeightmap : register(t1);
SamplerState gLinearClamp : register(s0);

struct VSIn
{
    float3 rootPos : POSITION;   // base offset in [0..56]x[0..56] tile
    float3 blade   : TEXCOORD0;  // x=sideOffset, y=height, z=tipFactor(0..1)
    float3 color   : COLOR;
};

struct PSIn
{
    float4 pos   : SV_POSITION;
    float3 color : COLOR;
    float  fogT  : TEXCOORD0;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    float span = max(input.rootPos.y, 56.0);
    float halfSpan = span * 0.5;
    float2 rel = input.rootPos.xz - gCamAndTime.xz + halfSpan;
    float2 worldXZ = rel - span * floor(rel / span) - halfSpan + gCamAndTime.xz;
    float2 dCam = abs(worldXZ - gCamAndTime.xz);
    float edgeDist = max(dCam.x, dCam.y);
    float edgeFade = saturate((halfSpan - edgeDist) / (halfSpan * 0.18));
    if (edgeFade < 0.01)
    {
        o.pos = float4(2.0, 2.0, 2.0, 1.0);
        o.color = float3(0.0, 0.0, 0.0);
        o.fogT = 1.0;
        return o;
    }

    if (gMaskParams.y > 0.5 && gMaskParams.x > 1.0)
    {
        float2 maskUv = worldXZ / (2.0 * gMaskParams.x) + 0.5;
        if (maskUv.x < 0.0 || maskUv.x > 1.0 || maskUv.y < 0.0 || maskUv.y > 1.0 ||
            gGrassMask.SampleLevel(gLinearClamp, maskUv, 0).r < 0.5)
        {
            o.pos = float4(2.0, 2.0, 2.0, 1.0);
            o.color = float3(0.0, 0.0, 0.0);
            o.fogT = 1.0;
            return o;
        }
    }

    float h = input.blade.y * edgeFade;
    float tip = input.blade.z;
    float t = gCamAndTime.w;
    float sway = sin(t * 1.7 + worldXZ.x * 0.6 + worldXZ.y * 0.45) * 0.11 +
                 sin(t * 3.1 + worldXZ.y * 1.3) * 0.04;

    float fl = 0.0;
    float2 pushDir = float2(0.0, 0.0);
    int nStamps = (int)(gFogColor.w + 0.5);
    [loop]
    for (int i = 0; i < nStamps && i < 16; ++i)
    {
        float2 d = worldXZ - gStamps[i].xy;
        float dist = length(d);
        float r = max(gStamps[i].z, 0.25);
        if (dist < r)
        {
            float amt = saturate((1.0 - dist / r) * 2.0) * gStamps[i].w;
            if (amt > fl)
            {
                fl = amt;
                pushDir = gStampDirs[i].xy;
            }
        }
    }

    float baseY = 0.0;
    if (gHeightParams.w > 0.5 && gHeightParams.x > 1.0)
    {
        float2 hUv = worldXZ / (2.0 * gHeightParams.x) + 0.5;
        if (hUv.x < 0.0 || hUv.x > 1.0 || hUv.y < 0.0 || hUv.y > 1.0)
        {
            o.pos = float4(2.0, 2.0, 2.0, 1.0);
            o.color = float3(0.0, 0.0, 0.0);
            o.fogT = 1.0;
            return o;
        }
        float h01 = gGrassHeightmap.SampleLevel(gLinearClamp, hUv, 0).r;
        const float stepUv = 2.0 / 256.0;
        float hL = gGrassHeightmap.SampleLevel(gLinearClamp, saturate(hUv - float2(stepUv, 0.0)), 0).r;
        float hR = gGrassHeightmap.SampleLevel(gLinearClamp, saturate(hUv + float2(stepUv, 0.0)), 0).r;
        float hD = gGrassHeightmap.SampleLevel(gLinearClamp, saturate(hUv - float2(0.0, stepUv)), 0).r;
        float hU = gGrassHeightmap.SampleLevel(gLinearClamp, saturate(hUv + float2(0.0, stepUv)), 0).r;
        float worldStep = max(4.0 * gHeightParams.x * stepUv, 0.01);
        float slope = length(float2(hR - hL, hU - hD)) * max(gHeightParams.z - gHeightParams.y, 1.0) / worldStep;
        float biomeMask = (1.0 - smoothstep(0.50, 0.85, slope)) * (1.0 - smoothstep(0.68, 0.78, h01));
        if (biomeMask < 0.02)
        {
            o.pos = float4(2.0, 2.0, 2.0, 1.0);
            o.color = float3(0.0, 0.0, 0.0);
            o.fogT = 1.0;
            return o;
        }
        h *= 1.35 * biomeMask;
        baseY = lerp(gHeightParams.y, gHeightParams.z, h01) - 0.03;
    }

    if (gMaskParams.w > 0.5)
    {
        float shoreMask = smoothstep(gMaskParams.z + 0.08, gMaskParams.z + 0.48, baseY);
        if (shoreMask < 0.02)
        {
            o.pos = float4(2.0, 2.0, 2.0, 1.0);
            o.color = float3(0.0, 0.0, 0.0);
            o.fogT = 1.0;
            return o;
        }
        h *= shoreMask;
    }

    float3 wp;
    wp.x = worldXZ.x + input.blade.x + (sway * (1.0 - fl) + pushDir.x * fl * 0.95) * h * tip;
    wp.y = baseY + h * (1.0 - fl * 0.84);
    wp.z = worldXZ.y + (sway * 0.6 * (1.0 - fl) + pushDir.y * fl * 0.95) * h * tip;

    o.pos = mul(float4(wp, 1.0), gViewProj);
    float ndl = saturate(gSunDirAndInt.y * 0.7 + 0.35);
    float nightAmb = clamp(0.08 + gSunDirAndInt.w * 0.085, 0.08, 0.32);
    float3 lit = input.color * (nightAmb + gSunColorAndFog.rgb * gSunDirAndInt.w * 0.44 * ndl);
    o.color = lit;
    float camDist = length(wp - gCamAndTime.xyz);
    o.fogT = saturate(1.0 - exp(-camDist * gSunColorAndFog.w * 1.15));
    return o;
}

float4 PSMain(PSIn input) : SV_TARGET
{
    float3 c = lerp(input.color, gFogColor.rgb, input.fogT);
    return float4(c, 1.0);
}
