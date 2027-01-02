// Composite DXR 1.1 ray-traced shadow & AO (multiplicative) and reflections (alpha blend).
Texture2D<float2> gRtShadowAo : register(t0);
Texture2D<float4> gRtRefl     : register(t1);
SamplerState gLinearClamp : register(s0);

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    uint w, h;
    gRtShadowAo.GetDimensions(w, h);
    float2 texel = float2(1.0 / max((float)w, 1.0), 1.0 / max((float)h, 1.0));

    float2 c = gRtShadowAo.SampleLevel(gLinearClamp, input.uv, 0);
    float2 l = gRtShadowAo.SampleLevel(gLinearClamp, input.uv + float2(-texel.x, 0.0), 0);
    float2 r = gRtShadowAo.SampleLevel(gLinearClamp, input.uv + float2( texel.x, 0.0), 0);
    float2 u = gRtShadowAo.SampleLevel(gLinearClamp, input.uv + float2(0.0, -texel.y), 0);
    float2 d = gRtShadowAo.SampleLevel(gLinearClamp, input.uv + float2(0.0,  texel.y), 0);

    float shadow = c.x * 0.52 + (l.x + r.x + u.x + d.x) * 0.12;
    float ao     = c.y * 0.40 + (l.y + r.y + u.y + d.y) * 0.15;

    float factor = saturate(min(shadow, ao) * 0.85 + (shadow * ao) * 0.15);
    return float4(factor, factor, factor, 1.0);
}

float4 PSReflMain(PSInput input) : SV_TARGET
{
    uint w, h;
    gRtRefl.GetDimensions(w, h);
    float2 texel = float2(1.0 / max((float)w, 1.0), 1.0 / max((float)h, 1.0));

    float4 c = gRtRefl.SampleLevel(gLinearClamp, input.uv, 0);
    float4 l = gRtRefl.SampleLevel(gLinearClamp, input.uv + float2(-texel.x, 0.0), 0);
    float4 r = gRtRefl.SampleLevel(gLinearClamp, input.uv + float2( texel.x, 0.0), 0);
    float4 u = gRtRefl.SampleLevel(gLinearClamp, input.uv + float2(0.0, -texel.y), 0);
    float4 d = gRtRefl.SampleLevel(gLinearClamp, input.uv + float2(0.0,  texel.y), 0);

    return c * 0.44 + (l + r + u + d) * 0.14;
}
