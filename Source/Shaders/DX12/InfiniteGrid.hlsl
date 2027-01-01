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
    float4 gShadowParams;
    float4 gPostParams;
    float4 gRenderParams;
};

struct VSOut
{
    float4 pos      : SV_POSITION;
    float3 worldPos : TEXCOORD0;
};

struct PSOut
{
    float4 color  : SV_TARGET0;
    float2 motion : SV_TARGET1;
};

VSOut VSMain(uint id : SV_VertexID)
{
    // Two triangles forming a 3200m x 3200m ground plane centered on camera XZ
    const float2 corners[6] = {
        float2(-1.0, -1.0),
        float2(-1.0,  1.0),
        float2( 1.0,  1.0),
        float2(-1.0, -1.0),
        float2( 1.0,  1.0),
        float2( 1.0, -1.0)
    };
    const float extent = 1600.0;
    float2 c = corners[id];
    float3 wp = float3(gCameraPos.x + c.x * extent, 0.003, gCameraPos.z + c.y * extent);
    VSOut o;
    o.worldPos = wp;
    o.pos = mul(float4(wp, 1.0), gViewProj);
    return o;
}

float GridMask(float2 coord, float thickness)
{
    float2 fw = max(fwidth(coord), float2(1e-5, 1e-5));
    float2 grid = abs(frac(coord - 0.5) - 0.5) / fw;
    float lineDist = min(grid.x, grid.y);
    return 1.0 - min(lineDist / thickness, 1.0);
}

PSOut PSMain(VSOut input)
{
    float3 wp = input.worldPos;
    float2 camXZ = gCameraPos.xz;
    float dist = length(wp.xz - camXZ);
    float camH = max(abs(gCameraPos.y), 1.0);

    // Three nested neutral scales: 1m, 10m, 100m with height- & distance-adaptive fading
    float g1   = GridMask(wp.xz,        1.05);
    float g10  = GridMask(wp.xz * 0.1,  1.25);
    float g100 = GridMask(wp.xz * 0.01, 1.35);

    float fade1   = (1.0 - smoothstep(18.0, 80.0, camH)) * exp(-dist * 0.018);
    float fade10  = (1.0 - smoothstep(140.0, 520.0, camH)) * exp(-dist * 0.0038);
    float fade100 = exp(-dist * 0.0022);

    // Soft grazing-angle fade to prevent horizon shimmer
    float3 viewDir = normalize(gCameraPos.xyz - wp);
    float angleFade = smoothstep(0.008, 0.11, abs(viewDir.y));
    float dayVis = clamp(gSunDirAndIntensity.w * 0.35 + 0.22, 0.22, 1.0);

    float a1   = g1   * fade1   * 0.36;
    float a10  = g10  * fade10  * 0.56;
    float a100 = g100 * fade100 * 0.62;

    float3 c1   = float3(0.32, 0.36, 0.44) * dayVis;
    float3 c10  = float3(0.50, 0.55, 0.64) * dayVis;
    float3 c100 = float3(0.62, 0.68, 0.78) * dayVis;

    float alpha = max(a1, max(a10, a100)) * angleFade * lerp(0.35, 1.0, dayVis);
    if (alpha < 0.004) discard;

    float3 col = c1;
    if (a10 >= a1 && a10 >= a100) col = c10;
    else if (a100 >= a1 && a100 >= a10) col = c100;

    PSOut o;
    o.color = float4(col, saturate(alpha));
    o.motion = float2(0.0, 0.0);
    return o;
}
