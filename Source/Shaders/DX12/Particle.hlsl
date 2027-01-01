cbuffer FrameCB : register(b0)
{
    row_major float4x4 gViewProj;
    float4 gSoftFloor; // x=floorY, y=enabled(0/1), z=fadeWidth, w=0
};

struct VSIn
{
    float3 position : POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR;
    float  shape    : TEXCOORD1;
};

struct PSIn
{
    float4 pos      : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR;
    float  shape    : TEXCOORD1;
    float3 worldPos : TEXCOORD2;
};

float ParciHash(float2 p)
{
    p = frac(p * float2(127.1, 311.7));
    p += dot(p, p + 19.19);
    return frac(p.x * p.y);
}

float ParciNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(
        lerp(ParciHash(i), ParciHash(i + float2(1, 0)), f.x),
        lerp(ParciHash(i + float2(0, 1)), ParciHash(i + float2(1, 1)), f.x),
        f.y);
}

PSIn VSMain(VSIn input)
{
    PSIn o;
    o.pos = mul(float4(input.position, 1.0), gViewProj);
    o.uv = input.uv;
    o.color = input.color;
    o.shape = input.shape;
    o.worldPos = input.position;
    return o;
}

float4 PSMain(PSIn input) : SV_TARGET
{
    float2 p = input.uv * 2.0 - 1.0;
    float d = length(p);
    int sh = (int)(input.shape + 0.5);
    float mask = 0.0;
    float3 outRgb = input.color.rgb;

    if (sh == 1) // SmokePuff: organic billowing cloud strictly bounded inside circular falloff
    {
        float n = ParciNoise(p * 2.4 + float2(3.1, 7.2)) * 0.60
                + ParciNoise(p * 5.2 - float2(1.4, 2.7)) * 0.40;
        float edgeFade = smoothstep(0.98, 0.48, d);
        float rad = d + (n - 0.5) * 0.34;
        mask = pow(saturate(1.0 - rad), 1.55) * (0.62 + 0.38 * n) * edgeFade;
        // Subtle top-lit volumetric puff shading so clouds read rounded instead of flat discs
        outRgb *= lerp(0.68, 1.18, saturate(0.52 - p.y * 0.62));
    }
    else if (sh == 2) // SparkStreak: razor-bright elongated core + glow halo
    {
        float core = exp(-p.x * p.x * 16.0 - p.y * p.y * 4.5);
        float halo = pow(saturate(1.0 - d), 2.4) * 0.55;
        mask = saturate(core + halo);
    }
    else if (sh == 3) // RingWave: crisp expanding HDR shockwave ring
    {
        float ring = exp(-pow((d - 0.80) * 14.0, 2.0));
        float inner = exp(-pow((d - 0.62) * 7.5, 2.0)) * 0.22;
        mask = saturate(ring + inner) * smoothstep(1.0, 0.90, d);
    }
    else if (sh == 4) // StarFlare: 4-point diffraction star + hot center
    {
        float crossA = exp(-abs(p.x) * 12.0 - abs(p.y) * 2.6);
        float crossB = exp(-abs(p.y) * 12.0 - abs(p.x) * 2.6);
        float core = pow(saturate(1.0 - d), 2.6);
        mask = saturate(core + (crossA + crossB) * 0.75);
    }
    else // SoftGlow: smooth radial glow with hot inner core
    {
        if (d >= 1.0) discard;
        mask = pow(max(1.0 - d, 0.0), 2.15) * smoothstep(1.0, 0.68, d);
    }

    // Soft intersection fade against horizontal floor plane (prevents hard billboard cuts)
    float floorFade = 1.0;
    if (gSoftFloor.y > 0.5 && sh != 3)
    {
        float w = max(gSoftFloor.z, 0.25);
        floorFade = smoothstep(gSoftFloor.x - 0.03, gSoftFloor.x + w, input.worldPos.y);
    }

    float a = mask * input.color.a * floorFade;
    if (a < 0.004) discard;
    return float4(outRgb, a);
}
