cbuffer SpriteCB : register(b0)
{
    row_major float4x4 gViewProj;
};

Texture2D gSpriteTex : register(t0);
SamplerState gLinearClamp : register(s0);

struct VSIn
{
    float3 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR;
};

struct PSIn
{
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR;
};

struct PSOut
{
    float4 color  : SV_TARGET0;
    float2 motion : SV_TARGET1;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    o.pos = mul(float4(input.pos, 1.0), gViewProj);
    o.uv = input.uv;
    o.color = input.color;
    return o;
}

PSOut PSMain(PSIn input)
{
    float4 tex = gSpriteTex.Sample(gLinearClamp, input.uv);
    float4 outCol = tex * input.color;
    if (outCol.a < 0.02) discard;
    PSOut o;
    o.color = outCol;
    o.motion = float2(0.0, 0.0);
    return o;
}
