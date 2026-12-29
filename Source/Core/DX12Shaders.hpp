#pragma once

namespace Pi {

// Depth-only shadow pass vertex shader
constexpr const char* kShadowShaderSource = R"HLSL(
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
)HLSL";

// Main HDR PBR shader:
//   - Procedural Noise (3D FBM)
//   - Normal Mapping (cotangent frame via screen-space derivatives)
//   - Roughness Map
//   - Ambient Occlusion (map + ground-contact cavity AO)
//   - Soft Directional Shadows (2048x2048 3x3 PCF)
//   - Subsurface Scattering (wrap diffuse + back-lit translucency)
//   - Planar Reflection (screen-space mirrored target + noise perturbation)
//   - Emissive output (HDR, feeds bloom pass)
//   - Motion Vectors (MRT1 R16G16_FLOAT for NVIDIA DLSS)
constexpr const char* kMeshShaderSource = R"HLSL(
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

Texture2D gAlbedoMap       : register(t0);
Texture2D gNormalMap       : register(t1);
Texture2D gRoughnessMap    : register(t2);
Texture2D gAoMap           : register(t3);
Texture2D<float> gShadowMap: register(t4);
Texture2D gReflectionMap   : register(t5);

SamplerState gLinearWrap               : register(s0);
SamplerComparisonState gShadowSampler  : register(s1);
SamplerState gLinearClamp              : register(s2);

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD;
};

struct PSInput
{
    float4 position  : SV_POSITION;
    float3 worldPos  : TEXCOORD0;
    float3 normal    : TEXCOORD1;
    float2 uv        : TEXCOORD2;
    float4 shadowPos : TEXCOORD3;
    float4 currClip  : TEXCOORD4;
    float4 prevClip  : TEXCOORD5;
    float4 reflClip  : TEXCOORD6;
};

struct PSOutput
{
    float4 color  : SV_TARGET0;
    float2 motion : SV_TARGET1;
};

static const float PI = 3.14159265359;

// 3D value noise + FBM for Procedural Noise surface variation
float Hash31(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return frac((p.x + p.y) * p.z);
}

float Noise3(float3 x)
{
    float3 i = floor(x);
    float3 f = frac(x);
    f = f * f * (3.0 - 2.0 * f);

    return lerp(
        lerp(lerp(Hash31(i + float3(0,0,0)), Hash31(i + float3(1,0,0)), f.x),
             lerp(Hash31(i + float3(0,1,0)), Hash31(i + float3(1,1,0)), f.x), f.y),
        lerp(lerp(Hash31(i + float3(0,0,1)), Hash31(i + float3(1,0,1)), f.x),
             lerp(Hash31(i + float3(0,1,1)), Hash31(i + float3(1,1,1)), f.x), f.y),
        f.z);
}

float Fbm3(float3 p)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i)
    {
        v += a * Noise3(p);
        p *= 2.07;
        a *= 0.5;
    }
    return v;
}

float3 PerturbNormalCotangent(float3 N, float3 worldPos, float2 uv, float3 mapN)
{
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);

    float3 dp2perp = cross(dp2, N);
    float3 dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invMax = rsqrt(max(dot(T, T), dot(B, B)) + 1e-8);
    float3x3 TBN = float3x3(T * invMax, B * invMax, N);
    return normalize(mul(mapN, TBN));
}

float SampleSoftShadow(float4 shadowClip, float NdotL)
{
    if (gShadowParams.x < 0.5 || shadowClip.w <= 1e-4)
        return 1.0;

    float3 proj = shadowClip.xyz / shadowClip.w;
    float2 uv = float2(proj.x * 0.5 + 0.5, -proj.y * 0.5 + 0.5);
    if (uv.x < 0.001 || uv.x > 0.999 || uv.y < 0.001 || uv.y > 0.999 || proj.z < 0.0 || proj.z > 1.0)
        return 1.0;

    float bias = max(0.0026 * (1.0 - saturate(NdotL)), 0.00075);
    float texel = gShadowParams.z;
    float sum = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, uv + float2(x, y) * texel, proj.z - bias);
        }
    }
    float shadow = sum / 9.0;
    return lerp(1.0, shadow, gShadowParams.y);
}

float DistributionGGX(float NdotH, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-5);
}

float GeometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float GeometrySmith(float NdotV, float NdotL, float roughness)
{
    return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
}

float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0 - F0) * pow(max(saturate(1.0 - cosTheta), 1e-5), 5.0);
}

PSInput VSMain(VSInput input)
{
    PSInput output;
    float4 worldPos = mul(float4(input.position, 1.0), gWorld);
    float4 prevWorldPos = mul(float4(input.position, 1.0), gPrevWorld);
    if (gWaterParams.x > 0.5)
    {
        float wt = gCameraPos.w * gWaterParams.y;
        float sc = max(gWaterParams.z, 0.05);
        float swell = (sin(worldPos.x * sc * 0.55 + wt * 1.4) + cos(worldPos.z * sc * 0.48 - wt * 1.15)) * 0.06 * gWaterParams.w;
        worldPos.y += swell;
        prevWorldPos.y += swell;
    }

    output.worldPos = worldPos.xyz;
    output.position = mul(worldPos, gViewProj);
    output.normal = mul(input.normal, (float3x3)gNormalMatrix);
    output.uv = input.uv;
    output.shadowPos = mul(worldPos, gLightViewProj);
    output.currClip = output.position;
    output.prevClip = mul(prevWorldPos, gPrevViewProj);
    output.reflClip = mul(worldPos, gReflectionViewProj);
    return output;
}

PSOutput PSMain(PSInput input)
{
    float3 N = normalize(input.normal);
    if (gShadowParams.w > 0.5 && input.worldPos.y < gBackgroundColor.w - 0.02)
        discard;

    float3 V = normalize(gCameraPos.xyz - input.worldPos);
    float3 L = normalize(gSunDirAndIntensity.xyz);
    float3 H = normalize(V + L);

    // Procedural Noise (FBM3)
    float noiseVal = 0.5;
    float noiseStrength = gMaterialFlags2.z;
    if (noiseStrength > 0.001)
    {
        noiseVal = Fbm3(input.worldPos * max(0.1, gMaterialFlags2.w));
    }

    // Albedo + noise breakup
    float3 albedo = gBaseColorAndRoughness.rgb;
    if (gMaterialParams.z > 0.5)
    {
        float3 texSrgb = gAlbedoMap.Sample(gLinearWrap, input.uv).rgb;
        albedo *= pow(max(texSrgb, 0.0), 2.2);
    }
    if (noiseStrength > 0.001)
    {
        albedo *= lerp(1.0 - noiseStrength * 0.45, 1.0 + noiseStrength * 0.35, noiseVal);
    }

    // Normal Mapping (tangent-space via screen-space derivatives)
    bool isWater = (gWaterParams.x > 0.5);
    float waterCrest = 0.0;
    if (isWater)
    {
        float wt = gCameraPos.w * gWaterParams.y;
        float sc = max(gWaterParams.z, 0.05);
        float2 p = input.worldPos.xz * sc;
        float w0 = sin(dot(p, float2(1.0, 0.35)) * 2.1 + wt * 1.6);
        float w1 = sin(dot(p, float2(-0.55, 0.85)) * 3.4 - wt * 2.1);
        float w2 = sin(dot(p, float2(0.82, -0.58)) * 5.7 + wt * 2.7);
        float w3 = sin(dot(p, float2(-0.92, -0.38)) * 9.3 - wt * 3.2);
        float dX = cos(dot(p, float2(1.0, 0.35)) * 2.1 + wt * 1.6) * 2.1
                 - cos(dot(p, float2(-0.55, 0.85)) * 3.4 - wt * 2.1) * 1.87
                 + cos(dot(p, float2(0.82, -0.58)) * 5.7 + wt * 2.7) * 2.67
                 - cos(dot(p, float2(-0.92, -0.38)) * 9.3 - wt * 3.2) * 2.55;
        float dZ = cos(dot(p, float2(1.0, 0.35)) * 2.1 + wt * 1.6) * 0.735
                 + cos(dot(p, float2(-0.55, 0.85)) * 3.4 - wt * 2.1) * 2.89
                 - cos(dot(p, float2(0.82, -0.58)) * 5.7 + wt * 2.7) * 1.89
                 - cos(dot(p, float2(-0.92, -0.38)) * 9.3 - wt * 3.2) * 1.05;
        float amp = 0.055 * gWaterParams.w;
        N = normalize(float3(-dX * amp, 1.0, -dZ * amp));
        waterCrest = saturate((w0 * 0.35 + w1 * 0.3 + w2 * 0.2 + w3 * 0.15) * 0.5 + 0.5);
    }
    else if (gMaterialParams.w > 0.5)
    {
        float3 tangentN = gNormalMap.Sample(gLinearWrap, input.uv).xyz * 2.0 - 1.0;
        N = PerturbNormalCotangent(N, input.worldPos, input.uv, tangentN);
    }
    else if (noiseStrength > 0.02 && abs(N.y) > 0.7)
    {
        // Only apply subtle procedural bump on upward/downward surfaces to prevent vertical face shimmer.
        float eps = 0.08;
        float sc = max(0.1, gMaterialFlags2.w);
        float nx = Fbm3((input.worldPos + float3(eps, 0, 0)) * sc) - noiseVal;
        float nz = Fbm3((input.worldPos + float3(0, 0, eps)) * sc) - noiseVal;
        N = normalize(N - float3(nx, 0.0, nz) * noiseStrength * 0.9);
    }

    // Roughness + Roughness Map + noise breakup
    float roughness = clamp(gBaseColorAndRoughness.w, 0.04, 1.0);
    if (isWater)
    {
        roughness = min(roughness, 0.08);
        float wNdotV = saturate(dot(N, V));
        albedo = lerp(albedo * 0.38, albedo * 1.08, wNdotV);
        float foam = smoothstep(0.76, 0.96, waterCrest) * 0.38 * gWaterParams.w;
        albedo = lerp(albedo, float3(0.85, 0.92, 0.96), foam);
    }
    if (gMaterialFlags2.x > 0.5)
    {
        roughness = clamp(roughness * gRoughnessMap.Sample(gLinearWrap, input.uv).r, 0.04, 1.0);
    }
    if (noiseStrength > 0.001)
    {
        roughness = clamp(roughness + (noiseVal - 0.5) * noiseStrength * 0.4, 0.04, 1.0);
    }

    // Ambient Occlusion (map + configurable SSAO contact cavity term)
    float ao = 1.0;
    if (gMaterialFlags2.y > 0.5)
    {
        ao = saturate(gAoMap.Sample(gLinearWrap, input.uv).r);
    }
    float ssaoInt = saturate(gLightMeta.z);
    float ssaoRad = max(0.15, gLightMeta.w);
    float contactAo = lerp(1.0 - ssaoInt * 0.45, 1.0, saturate(input.worldPos.y / ssaoRad + 0.12));
    ao *= contactAo;

    float metallic = saturate(gMaterialParams.x);
    float selected = gMaterialParams.y;
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);

    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float3 radiance = gSunColorAndAmbient.rgb * gSunDirAndIntensity.w;
    float shadow = SampleSoftShadow(input.shadowPos, NdotL);

    float NDF = DistributionGGX(NdotH, roughness);
    float G = GeometrySmith(NdotV, NdotL, roughness);
    float3 F = FresnelSchlick(HdotV, F0);
    float3 specular = (NDF * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    float3 kD = (1.0 - F) * (1.0 - metallic);
    float3 direct = (kD * albedo / PI + specular) * radiance * NdotL * shadow;

    // Subsurface Scattering (wrap diffuse + back-lit translucency)
    float sssStrength = gSssColorAndStr.w;
    float3 sss = float3(0.0, 0.0, 0.0);
    if (sssStrength > 0.001 && gSunDirAndIntensity.w > 0.001)
    {
        float wrap = saturate((dot(N, L) + 0.45) / 1.45);
        float3 backDir = normalize(L + N * 0.45);
        float backScatter = pow(max(saturate(dot(V, -backDir)), 1e-5), 3.5);
        sss = gSssColorAndStr.rgb * radiance * (backScatter * 1.15 + wrap * 0.18) * sssStrength;
    }

    // Dynamic Point & Spot lights (up to 8 real scene Light entities)
    int localCount = (int)(gLightMeta.x + 0.5);
    for (int li = 0; li < localCount; ++li)
    {
        float3 toL = gLightPosRange[li].xyz - input.worldPos;
        float dist = length(toL);
        float range = max(gLightPosRange[li].w, 0.1);
        if (dist >= range) continue;
        float3 lDir = toL / max(dist, 1e-4);
        float att = saturate(1.0 - dist / range);
        att = att * att / max(1.0 + dist * dist * 0.08, 1.0);
        float cone = gLightDirCone[li].w;
        if (cone < 1.5) // Spot light
        {
            float spotCos = dot(-lDir, normalize(gLightDirCone[li].xyz));
            att *= smoothstep(cone, lerp(cone, 1.0, 0.35), spotCos);
        }
        float ndl = max(dot(N, lDir), 0.0);
        if (ndl > 0.0 && att > 0.0001)
        {
            float3 lh = normalize(V + lDir);
            float lNDF = DistributionGGX(max(dot(N, lh), 0.0), roughness);
            float lG = GeometrySmith(NdotV, ndl, roughness);
            float3 lF = FresnelSchlick(max(dot(lh, V), 0.0), F0);
            float3 lSpec = (lNDF * lG * lF) / max(4.0 * NdotV * ndl, 1e-4);
            float3 lKD = (1.0 - lF) * (1.0 - metallic);
            float3 lRad = gLightColorInt[li].rgb * gLightColorInt[li].w * att;
            direct += (lKD * albedo / PI + lSpec) * lRad * ndl;
        }
    }

    // Analytic sky-driven hemispheric IBL + AO
    float dayFactor = saturate(gSunDirAndIntensity.y * 2.5 + 0.35);
    float3 skyZenith = lerp(gBackgroundColor.rgb * 0.85, float3(0.16, 0.34, 0.68), 0.62 * dayFactor);
    float3 skyHorizon = lerp(gBackgroundColor.rgb, gSunColorAndAmbient.rgb * 0.42 + float3(0.30, 0.38, 0.50), 0.50);
    float3 groundCol = float3(0.11, 0.11, 0.105) + gSunColorAndAmbient.rgb * 0.05 * dayFactor;
    float3 diffIrr = (N.y >= 0.0)
        ? lerp(skyHorizon, skyZenith, saturate(N.y))
        : lerp(skyHorizon, groundCol, saturate(-N.y));
    float3 skyFloor = lerp(float3(0.05, 0.07, 0.11), skyHorizon * 0.45, dayFactor);
    diffIrr = max(diffIrr, skyFloor);
    float3 ambient = diffIrr * albedo * (gSunColorAndAmbient.w * 1.18) * ao * (1.0 - metallic * 0.55);

    float3 R = reflect(-V, N);
    float roughBlur = saturate(roughness * roughness);
    float3 skyReflUp = lerp(skyHorizon, skyZenith, saturate(R.y * (1.0 - roughBlur * 0.72)));
    float3 skyReflDown = lerp(skyHorizon, groundCol, saturate(-R.y * (1.0 - roughBlur * 0.55)));
    float3 skyRefl = (R.y >= 0.0) ? skyReflUp : skyReflDown;
    float3 F_ibl = F0 + (max(float3(1.0 - roughness, 1.0 - roughness, 1.0 - roughness), F0) - F0) * pow(saturate(1.0 - NdotV), 5.0);
    float sunGlintExp = lerp(96.0, 4.0, roughBlur);
    float3 sunGlint = pow(max(dot(R, L), 0.0), sunGlintExp) * gSunColorAndAmbient.rgb * gSunDirAndIntensity.w * 0.22 * (1.0 - roughness * 0.8) * shadow;
    float3 envRefl = (skyRefl * gSunColorAndAmbient.w * (1.0 - roughness * 0.45) + sunGlint) * F_ibl * ao;

    // Planar Reflection (full-res mirrored render target, smooth 5-tap roughness-aware filter,
    // edge-faded into analytic sky fallback so frustum borders never show black trapezoids)
    float3 planarRefl = float3(0.0, 0.0, 0.0);
    float reflBlend = 0.0;
    if (gShadowParams.w < 0.5 && gRenderParams.y > 0.5 && gReflectParams.x > 0.5 && gReflectParams.y > 0.001)
    {
        float3 skyFallback = lerp(
            lerp(gBackgroundColor.rgb, float3(0.46, 0.56, 0.72), 0.55),
            float3(0.18, 0.34, 0.62),
            saturate(R.y * 0.65 + 0.25));
        float3 reflSample = skyFallback;

        if (input.reflClip.w > 1e-4)
        {
            float2 rNdc = input.reflClip.xy / input.reflClip.w;
            float2 rUv = float2(rNdc.x * 0.5 + 0.5, -rNdc.y * 0.5 + 0.5);
            if (isWater)
            {
                rUv = saturate(rUv + N.xz * (0.065 * gWaterParams.w));
            }
            if (rUv.x >= 0.001 && rUv.x <= 0.999 && rUv.y >= 0.001 && rUv.y <= 0.999)
            {
                uint texW = 1, texH = 1;
                gReflectionMap.GetDimensions(texW, texH);
                float2 texel = float2(1.0 / max((float)texW, 1.0), 1.0 / max((float)texH, 1.0));
                float spread = lerp(0.6, 2.0, roughness);
                float3 c0 = gReflectionMap.SampleLevel(gLinearClamp, rUv, 0).rgb;
                float3 c1 = gReflectionMap.SampleLevel(gLinearClamp, rUv + float2( texel.x, 0.0) * spread, 0).rgb;
                float3 c2 = gReflectionMap.SampleLevel(gLinearClamp, rUv + float2(-texel.x, 0.0) * spread, 0).rgb;
                float3 c3 = gReflectionMap.SampleLevel(gLinearClamp, rUv + float2(0.0,  texel.y) * spread, 0).rgb;
                float3 c4 = gReflectionMap.SampleLevel(gLinearClamp, rUv + float2(0.0, -texel.y) * spread, 0).rgb;
                c0 = (any(isnan(c0)) || any(isinf(c0))) ? skyFallback : max(c0, 0.0);
                c1 = (any(isnan(c1)) || any(isinf(c1))) ? c0 : max(c1, 0.0);
                c2 = (any(isnan(c2)) || any(isinf(c2))) ? c0 : max(c2, 0.0);
                c3 = (any(isnan(c3)) || any(isinf(c3))) ? c0 : max(c3, 0.0);
                c4 = (any(isnan(c4)) || any(isinf(c4))) ? c0 : max(c4, 0.0);
                float3 filtered = (c0 * 2.0 + c1 + c2 + c3 + c4) / 6.0;
                float edgeFade = smoothstep(0.0, 0.07, rUv.x) * smoothstep(1.0, 0.93, rUv.x)
                               * smoothstep(0.0, 0.07, rUv.y) * smoothstep(1.0, 0.93, rUv.y);
                reflSample = lerp(skyFallback, filtered, edgeFade);
            }
        }
        planarRefl = reflSample;
        float fresnel = pow(max(saturate(1.0 - NdotV), 1e-5), 2.5);
        reflBlend = saturate(gReflectParams.y * lerp(0.35, 1.0, fresnel) * (1.0 - roughness * 0.55));
    }

    // Emissive HDR term (feeds Emissive Bloom)
    float3 emissive = gEmissiveAndInt.rgb * max(0.0, gEmissiveAndInt.w);

    float3 color = direct + sss + ambient + envRefl + emissive;
    color = lerp(color, planarRefl, reflBlend);

    // Atmospheric height-based valley mist & Mie sun in-scattering fog (disabled when gLightMeta.y == 0)
    float fogDensity = gLightMeta.y;
    if (fogDensity > 1e-5 && gShadowParams.w < 0.5)
    {
        float3 toFrag = input.worldPos - gCameraPos.xyz;
        float dist = length(toFrag);
        float3 viewDir = toFrag / max(dist, 1e-4);
        float heightAtten = lerp(0.45, 1.0, exp(-max(input.worldPos.y - 4.0, 0.0) * 0.018));
        float fogFactor = 1.0 - exp(-pow(max(dist * fogDensity * heightAtten, 0.0), 1.35));
        float mie = pow(max(dot(viewDir, L), 0.0), 6.0) * 0.42 * dayFactor;
        float3 fogCol = lerp(gBackgroundColor.rgb, gSunColorAndAmbient.rgb * 0.80 + gBackgroundColor.rgb * 0.25, mie);
        color = lerp(color, fogCol, saturate(fogFactor));
    }

    // UE5-style Viewport View Modes (via gReflectParams.w)
    float viewMode = gReflectParams.w;
    if (viewMode > 0.5 && viewMode < 1.5)
    {
        color = albedo + emissive;
    }
    else if (viewMode > 1.5 && viewMode < 2.5)
    {
        color = float3(0.24, 0.56, 1.0);
    }
    else if (viewMode > 2.5)
    {
        color = pow(saturate(normalize(N) * 0.5 + 0.5), 2.2);
    }

    // Keep true PBR material colors on selected entities (selection is shown via the crisp 3D bounds box).
    // Guard final HDR output against any NaN/Inf so neither reflections nor bloom can flicker black.
    color = (any(isnan(color)) || any(isinf(color))) ? float3(0.0, 0.0, 0.0) : clamp(color, 0.0, 64.0);

    // Compute screen-space motion vector (prev - curr) in unjittered UV space for NVIDIA DLSS.
    float2 currNdc = input.currClip.xy / max(input.currClip.w, 1e-5) - gRenderParams.zw;
    float2 prevNdc = input.prevClip.xy / max(input.prevClip.w, 1e-5);
    float2 motionUv = (prevNdc - currNdc) * float2(0.5, -0.5);

    PSOutput outp;
    outp.color = float4(color, 1.0);
    outp.motion = motionUv;
    return outp;
}
)HLSL";

// Physical Atmospheric Sky (Rayleigh + Mie) & Raymarched 3D Volumetric Procedural Clouds
constexpr const char* kSkyShaderSource = R"HLSL(
cbuffer SkyCB : register(b0)
{
    row_major float4x4 gInvViewProj;
    float4 gSunDirAndIntensity; // xyz=dir toward sun, w=sunIntensity
    float4 gHorizonAndFog;      // rgb=horizon/background linear, w=fogDensity
    float4 gSunColor;           // rgb=sun linear color, w=rainIntensity
    float4 gCloudParams0;       // x=coverage, y=density, z=altitude, w=timeSec
    float4 gCloudParams1;       // x=windSpeed, y=cloudsEnabled, z=skyEnabled, w=quality(1=main,0=refl)
    float4 gCameraPos;          // xyz=camPos, w=0
};

struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 1.0, 1.0);
    return o;
}

float SkyHash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float SkyHash31(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float3 SkyHash33(float3 p)
{
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.xxy + p.yxx) * p.zyx);
}

float SkyNoise2(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(
        lerp(SkyHash21(i), SkyHash21(i + float2(1, 0)), f.x),
        lerp(SkyHash21(i + float2(0, 1)), SkyHash21(i + float2(1, 1)), f.x),
        f.y);
}

float SkyNoise3(float3 p)
{
    float3 i = floor(p);
    float3 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = SkyHash31(i + float3(0, 0, 0));
    float n100 = SkyHash31(i + float3(1, 0, 0));
    float n010 = SkyHash31(i + float3(0, 1, 0));
    float n110 = SkyHash31(i + float3(1, 1, 0));
    float n001 = SkyHash31(i + float3(0, 0, 1));
    float n101 = SkyHash31(i + float3(1, 0, 1));
    float n011 = SkyHash31(i + float3(0, 1, 1));
    float n111 = SkyHash31(i + float3(1, 1, 1));
    return lerp(
        lerp(lerp(n000, n100, f.x), lerp(n010, n110, f.x), f.y),
        lerp(lerp(n001, n101, f.x), lerp(n011, n111, f.x), f.y),
        f.z);
}

float SkyFbm3Shape(float3 p)
{
    float v = 0.0;
    float a = 0.52;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        v += a * SkyNoise3(p);
        p = p * 2.03 + float3(13.7, -9.2, 5.4);
        a *= 0.5;
    }
    return v;
}

float SkyFbm3Detail(float3 p)
{
    float v = 0.0;
    float a = 0.6;
    [unroll]
    for (int i = 0; i < 2; ++i)
    {
        v += a * SkyNoise3(p);
        p = p * 2.17 + float3(-7.3, 11.1, 3.9);
        a *= 0.45;
    }
    return v;
}

// Fast 3D cellular billow noise for realistic cumulus puffs
float CloudBillow3(float3 p)
{
    float3 i = floor(p);
    float3 f = frac(p);
    float md = 1.0;
    [unroll]
    for (int z = 0; z <= 1; ++z)
    {
        [unroll]
        for (int y = 0; y <= 1; ++y)
        {
            [unroll]
            for (int x = 0; x <= 1; ++x)
            {
                float3 o = float3(x, y, z);
                float3 pt = o + SkyHash33(i + o) * 0.78 - f;
                md = min(md, dot(pt, pt));
            }
        }
    }
    return saturate(1.0 - sqrt(md));
}

float InterleavedGradientNoise(float2 pos)
{
    return frac(52.9829189 * frac(dot(pos, float2(0.06711056, 0.00583715))));
}

float HenyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(denom, 1.5));
}

float Remap(float v, float l0, float h0, float l1, float h1)
{
    return l1 + (v - l0) * (h1 - l1) / max(h0 - l0, 1e-5);
}

bool RaySphereDist(float3 ro, float3 rd, float r, out float tHit)
{
    float b = dot(ro, rd);
    float c = dot(ro, ro) - r * r;
    float disc = b * b - c;
    if (disc < 0.0)
    {
        tHit = 0.0;
        return false;
    }
    float s = sqrt(disc);
    float t0 = -b - s;
    float t1 = -b + s;
    tHit = (t0 > 0.0) ? t0 : t1;
    return tHit > 0.0;
}

float SampleCloudDensity(float3 wp, float heightFrac, float coverage, float timeSec, float windSpeed, bool highDetail)
{
    // Cumulus vertical profile: crisp flat condensation base, rounded billowy tops
    float hGrad = smoothstep(0.0, 0.12, heightFrac) * smoothstep(1.0, 0.48, heightFrac);
    if (hGrad <= 0.001) return 0.0;

    float3 wind = float3(1.0, 0.04, 0.36) * (windSpeed * timeSec);
    // Low-frequency 2D macro coverage mask creates distinct fluffy cumulus banks with clear blue sky gaps
    float macro = SkyNoise2((wp.xz + wind.xz * 0.6) * 0.00024);
    float3 q = (wp + wind) * 0.00092;
    float shape = SkyFbm3Shape(q);

    float covThreshold = clamp(1.0 - coverage * 0.72, 0.34, 0.86);
    if (shape * smoothstep(0.20, 0.80, macro) < covThreshold * 0.45) return 0.0;

    float billow = CloudBillow3(q * 2.25 + float3(0.0, 1.4, 0.0));
    float baseCloud = saturate((shape * 0.55 + billow * 0.45) * smoothstep(0.22, 0.78, macro));
    float d = Remap(baseCloud * (0.48 + 0.72 * hGrad), covThreshold, covThreshold + 0.34, 0.0, 1.0);
    d = saturate(d);
    if (d <= 0.003) return 0.0;

    if (highDetail)
    {
        float3 dq = (wp + wind * 1.35) * 0.0029;
        float detail = SkyFbm3Detail(dq);
        // Carve crisp sunlit cumulus edges & cauliflower lobes
        float erodeAmt = lerp(0.55, 0.16, saturate(d * 1.5));
        d = saturate(Remap(d, detail * erodeAmt, 1.0, 0.0, 1.0));
    }
    // Slight anvil boost near upper-mid slab
    return d * lerp(0.85, 1.25, smoothstep(0.15, 0.65, heightFrac));
}

float4 PSMain(VSOut input) : SV_TARGET
{
    if (gCloudParams1.z < 0.5)
    {
        return float4(gHorizonAndFog.rgb, 1.0);
    }

    float2 ndc = float2(input.uv.x * 2.0 - 1.0, -(input.uv.y * 2.0 - 1.0));
    float4 wp = mul(float4(ndc, 1.0, 1.0), gInvViewProj);
    float3 dir = normalize(wp.xyz / max(abs(wp.w), 1e-5) - gCameraPos.xyz);
    float3 sunDir = normalize(gSunDirAndIntensity.xyz);
    float sunEl = sunDir.y;
    float mu = max(dot(dir, sunDir), 0.0);
    float h = saturate(dir.y);
    float night = saturate(gCameraPos.w);

    // Physical Rayleigh + Mie atmosphere response across midday / golden hour / sunset / night
    float dayT = smoothstep(-0.04, 0.34, sunEl) * (1.0 - night);
    float sunsetT = smoothstep(-0.08, 0.12, sunEl) * (1.0 - smoothstep(0.14, 0.48, sunEl)) * (1.0 - night * 0.85);

    float3 dayZenith   = float3(0.045, 0.20, 0.64);
    float3 dayMid      = float3(0.15,  0.44, 0.88);
    float3 dayHorizon  = float3(0.58,  0.78, 0.96);

    float3 setZenith   = float3(0.06, 0.11, 0.34);
    float3 setMid      = float3(0.28, 0.28, 0.58);
    float3 setHorizon  = float3(1.08, 0.42, 0.16);

    float3 nightZenith = float3(0.006, 0.012, 0.036);
    float3 nightHoriz  = float3(0.025, 0.042, 0.088);

    float3 zenithCol  = lerp(nightZenith, lerp(dayZenith, setZenith, sunsetT), dayT);
    float3 midCol     = lerp(nightHoriz * 0.7, lerp(dayMid, setMid, sunsetT), dayT);
    float3 horizonCol = lerp(nightHoriz, lerp(dayHorizon, setHorizon, sunsetT), dayT);

    float3 sky = lerp(horizonCol, midCol, smoothstep(0.0, 0.24, h));
    sky = lerp(sky, zenithCol, smoothstep(0.20, 0.86, h));

    // Rayleigh optical-mass scattering band near the horizon
    float rayleighBand = pow(1.0 - h, 4.2);
    sky += lerp(float3(0.10, 0.20, 0.42), float3(0.65, 0.28, 0.10), sunsetT) * rayleighBand * dayT * 0.45;

    // Mie solar forward scattering halo & crisp cool lunar halo at night
    float3 mieTint = lerp(gSunColor.rgb, float3(1.0, 0.62, 0.30), sunsetT * 0.65);
    sky += mieTint * (pow(mu, 6.0) * 0.42 + pow(mu, 48.0) * 1.15) * (0.25 + 0.75 * dayT) * (1.0 - night * 0.92);
    sky += float3(0.55, 0.68, 0.95) * (pow(mu, 18.0) * 0.16 + pow(mu, 160.0) * 0.55) * night;
    float sunDisc = smoothstep(0.9987, 0.99945, mu) * smoothstep(-0.02, 0.03, dir.y);

    float rainAmt = saturate(gSunColor.w);
    float cloudTrans = 1.0;

    // Real 3D Volumetric Raymarched Clouds on concentric curved-Earth atmospheric shell
    if (gCloudParams1.y > 0.5 && dir.y > 0.012)
    {
        const bool isHigh = (gCloudParams1.w > 0.5);
        const float rEarth = 6371000.0;
        const float alt = max(400.0, gCloudParams0.z);
        const float thickness = 980.0;
        const float rBot = rEarth + alt;
        const float rTop = rBot + thickness;
        const float camY = max(0.0, gCameraPos.y);
        const float3 earthRo = float3(0.0, rEarth + camY, 0.0);

        float t0 = 0.0, t1 = 0.0;
        if (RaySphereDist(earthRo, dir, rBot, t0) && RaySphereDist(earthRo, dir, rTop, t1) && t1 > t0)
        {
            const float maxDist = 26000.0;
            t0 = min(t0, maxDist);
            t1 = min(t1, maxDist);
            if (t1 > t0)
            {
                const int steps = isHigh ? 32 : 10;
                const float stepLen = (t1 - t0) / float(steps);
                const float jitter = InterleavedGradientNoise(input.pos.xy);
                const float timeSec = gCloudParams0.w;
                const float windSpeed = gCloudParams1.x;
                const float effCov = clamp(lerp(gCloudParams0.x, 0.90, rainAmt), 0.10, 0.95);
                const float sigmaT = max(0.10, gCloudParams0.y) * lerp(0.0085, 0.0135, rainAmt);

                // Dual-lobe Henyey-Greenstein phase for bright silver lining + soft back-scatter
                float phase = lerp(HenyeyGreenstein(mu, 0.72), HenyeyGreenstein(mu, -0.25), 0.32);
                phase = clamp(phase * 3.4 + 0.42, 0.32, 3.8);

                float3 baseLightTint = lerp(mieTint, float3(0.52, 0.66, 0.95), night);
                float3 sunLightCol = lerp(baseLightTint * max(0.95, gSunDirAndIntensity.w * 0.72) * lerp(1.0, 0.20, night), float3(0.24, 0.28, 0.36), rainAmt * 0.78);
                float3 accumLight = float3(0.0, 0.0, 0.0);
                float T = 1.0;

                float t = t0 + stepLen * jitter;
                for (int i = 0; i < steps; ++i)
                {
                    if (T < 0.02) break;
                    float3 p = gCameraPos.xyz + dir * t;
                    float hFrac = saturate((length(earthRo + dir * t) - rBot) / thickness);
                    float dens = SampleCloudDensity(p, hFrac, effCov, timeSec, windSpeed, isHigh);
                    if (dens > 0.003)
                    {
                        // 4-step sun shadow march along sun direction for Beer-Lambert + powder self-shadowing
                        float tauSun = 0.0;
                        float lStep = 155.0;
                        [unroll]
                        for (int s = 1; s <= 4; ++s)
                        {
                            float3 lp = p + sunDir * (lStep * float(s));
                            float lh = saturate((length(earthRo + dir * t + sunDir * (lStep * float(s))) - rBot) / thickness);
                            tauSun += SampleCloudDensity(lp, lh, effCov, timeSec, windSpeed, false) * lStep;
                        }
                        float beer = exp(-tauSun * sigmaT * 0.78);
                        float powder = 1.0 - 0.65 * exp(-tauSun * sigmaT * 1.65);
                        float multiScatter = exp(-tauSun * sigmaT * 0.22) * 0.28;
                        float direct = max(beer * powder * 2.15, multiScatter);

                        // Crisp sunlit cumulus contrast: clean soft sky-blue undersides, bright cream-white tops (silver-blue at night)
                        float3 shadowTint = lerp(float3(0.32, 0.44, 0.66), float3(0.30, 0.24, 0.38), sunsetT);
                        float3 topTint = lerp(float3(1.18, 1.20, 1.24), float3(1.22, 0.82, 0.56), sunsetT);
                        shadowTint = lerp(shadowTint, float3(0.05, 0.08, 0.16), night);
                        topTint = lerp(topTint, float3(0.24, 0.32, 0.52), night);
                        float3 amb = lerp(shadowTint, topTint, hFrac * 0.85 + 0.15) * (0.30 + 0.70 * dayT) * lerp(1.0, 0.28, night);
                        amb = lerp(amb, float3(0.16, 0.19, 0.24), rainAmt * 0.76);
                        float3 stepRad = sunLightCol * direct * phase + amb * 0.62;

                        float ext = dens * sigmaT;
                        float stepT = exp(-ext * stepLen);
                        accumLight += T * stepRad * (1.0 - stepT);
                        T *= stepT;
                    }
                    t += stepLen;
                }

                // Clean aerial perspective fade so distant clouds dissolve into blue horizon haze without banding
                float aerial = exp(-t0 * 0.000038) * smoothstep(0.025, 0.16, h);
                float cloudAlpha = (1.0 - T) * aerial;
                sky = sky * (1.0 - cloudAlpha) + accumLight * aerial;
                cloudTrans = 1.0 - cloudAlpha * 0.94;
            }
        }
    }

    // 3D unit-sphere anti-stretched 2-layer twinkling starfield + subtle Milky Way band (occluded by clouds)
    float nightSkyVis = max(night, saturate(1.0 - dayT * 2.8) * 0.65);
    if (nightSkyVis > 0.01 && dir.y > 0.02)
    {
        float timeS = gCloudParams0.w;
        float horizonMask = smoothstep(0.02, 0.22, h);
        float starVis = nightSkyVis * horizonMask * cloudTrans * (1.0 - rainAmt * 0.9);
        float3 starAccum = float3(0.0, 0.0, 0.0);

        // Layer 1: dense fine pinpoint stars
        float3 p1 = dir * 230.0;
        float3 c1 = floor(p1);
        float3 f1 = frac(p1) - 0.5;
        float3 h1 = SkyHash33(c1);
        if (SkyHash33(c1 + 7.1).x > 0.972)
        {
            float3 d1 = f1 - (h1 * 0.65 - 0.325);
            float pin1 = exp(-dot(d1, d1) * 90.0);
            float tw1 = 0.78 + 0.22 * sin(timeS * (2.2 + h1.y * 3.5) + h1.x * 62.8);
            starAccum += lerp(float3(0.76, 0.85, 1.0), float3(1.0, 0.96, 0.88), h1.z) * pin1 * tw1 * 1.15;
        }

        // Layer 2: brighter hero stars with cool/white/amber tint
        float3 p2 = dir * 115.0;
        float3 c2 = floor(p2);
        float3 f2 = frac(p2) - 0.5;
        float3 h2 = SkyHash33(c2 + 19.3);
        if (SkyHash33(c2 + 31.7).x > 0.986)
        {
            float3 d2 = f2 - (h2 * 0.60 - 0.30);
            float pin2 = exp(-dot(d2, d2) * 58.0);
            float tw2 = 0.78 + 0.22 * sin(timeS * (2.2 + h2.x * 3.5) + h2.y * 62.8);
            float3 tint2 = (h2.z < 0.33) ? float3(0.72, 0.84, 1.0) : ((h2.z < 0.72) ? float3(1.0, 0.98, 0.96) : float3(1.0, 0.86, 0.66));
            starAccum += tint2 * pin2 * tw2 * 2.25;
        }

        // Subtle diagonal Milky Way dust ribbon
        float mwBand = abs(dot(dir, normalize(float3(0.55, 0.48, -0.68))));
        if (mwBand < 0.28)
        {
            float mwMask = smoothstep(0.28, 0.02, mwBand);
            float mwNoise = SkyFbm3Shape(dir * 6.5);
            starAccum += float3(0.11, 0.14, 0.26) * mwMask * smoothstep(0.28, 0.78, mwNoise) * 0.55;
        }

        sky += starAccum * starVis;
    }

    // Attenuate sun disc (day/sunset) or textured lunar disc (night) behind volumetric clouds
    sky += mieTint * 7.5 * sunDisc * (1.0 - night) * cloudTrans * (1.0 - rainAmt * 0.92);
    float moonDisc = smoothstep(0.9980, 0.9989, mu) * smoothstep(-0.02, 0.04, dir.y);
    float mare = 0.72 + 0.28 * SkyNoise3(dir * 120.0);
    sky += float3(0.85, 0.90, 1.0) * (2.6 * mare) * moonDisc * night * cloudTrans * (1.0 - rainAmt * 0.85);

    // Storm overcast tint when rain is active
    if (rainAmt > 0.005)
    {
        float3 storm = float3(0.12, 0.14, 0.18) * (0.8 + 0.45 * (1.0 - h));
        sky = lerp(sky, storm, rainAmt * 0.65);
    }

    // Smooth below-horizon blend so reflections & open ground match seamlessly
    if (dir.y < 0.0)
    {
        sky = lerp(horizonCol, lerp(float3(0.07, 0.08, 0.11), gHorizonAndFog.rgb, 0.5), smoothstep(0.0, -0.28, dir.y));
    }

    return float4(clamp(sky, 0.0, 24.0), 1.0);
}
)HLSL";

// Parci — Procedural HDR particle shader (SoftGlow, SmokePuff, SparkStreak, RingWave, StarFlare)
constexpr const char* kParticleShaderSource = R"HLSL(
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
)HLSL";

// Camera-wrapped falling rain streaks (matches 90x40x90 repeating box with slanted streaks)
constexpr const char* kRainShaderSource = R"HLSL(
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
)HLSL";

// Camera-wrapped swaying & tire-trampled grass blades (generic GPU-animated foliage field w/ density mask)
constexpr const char* kGrassShaderSource = R"HLSL(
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
)HLSL";

// Fullscreen triangle vertex shader shared by Bloom + ACES Filmic compose passes
constexpr const char* kFullscreenVsSource = R"HLSL(
struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}
)HLSL";

// Post-process pixel shader (mode 0 = bright extract, 1 = H blur, 2 = V blur, 3 = ACES+SpeedBlur+Chromatic, 4 = Mirror blit)
constexpr const char* kPostProcessPsSource = R"HLSL(
cbuffer PostCB : register(b0)
{
    float4 gParams0;       // x=mode, y=bloomThreshold, z=bloomIntensity, w=acesEnabled
    float4 gParams1;       // x=exposure, y=invWidth, z=invHeight, w=bloomEnabled
    float4 gParams2;       // x=radialBlur, y=chromaticAberration, z=vignette, w=mirrorFlip
    float4 gGradeParams;   // x=saturation, y=contrast, z=temperature(-1..1), w=vignetteIntensity
    float4 gSunShaftParams;// xy=sunScreenUv, z=strength, w=decay
    float4 gPostFxExtra;   // x=fxaaEnabled, y=lensFlareIntensity, z=autoExposureEnabled, w=paniniStrength
    float4 gScreenParams;  // x=invFullW, y=invFullH, z=ssrStrength, w=vignetteOverride
};

Texture2D gTex0 : register(t0); // scene HDR (mode 0,3,4) or blur input (mode 1,2)
Texture2D gTex1 : register(t1); // bloom texture (mode 3)
SamplerState gLinearClamp : register(s0);

struct PSIn
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float3 ACESFilm(float3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float2 PaniniUv(float2 uv, float strength)
{
    if (strength <= 0.001) return uv;
    float2 p = uv * 2.0 - 1.0;
    float s = saturate(strength);
    float edgeFade = 1.0 - min(1.0, p.x * p.x);
    // Bijective Panini-style cylindrical projection: expands center, preserves exact edges with zero border streaking
    p.x *= 1.0 - s * 0.24 * edgeFade;
    p.y *= 1.0 - s * 0.16 * edgeFade;
    return p * 0.5 + 0.5;
}

float Luma(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}

float3 SampleSceneFxaa(float2 uv, float2 invFull, bool useFxaa)
{
    float3 rgbM = gTex0.Sample(gLinearClamp, uv).rgb;
    if (!useFxaa) return rgbM;

    float3 rgbNW = gTex0.Sample(gLinearClamp, saturate(uv + float2(-invFull.x, -invFull.y))).rgb;
    float3 rgbNE = gTex0.Sample(gLinearClamp, saturate(uv + float2( invFull.x, -invFull.y))).rgb;
    float3 rgbSW = gTex0.Sample(gLinearClamp, saturate(uv + float2(-invFull.x,  invFull.y))).rgb;
    float3 rgbSE = gTex0.Sample(gLinearClamp, saturate(uv + float2( invFull.x,  invFull.y))).rgb;

    float lumaM  = Luma(rgbM);
    float lumaNW = Luma(rgbNW);
    float lumaNE = Luma(rgbNE);
    float lumaSW = Luma(rgbSW);
    float lumaSE = Luma(rgbSE);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    if ((lumaMax - lumaMin) < max(0.0312, lumaMax * 0.125)) return rgbM;

    float2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * 0.125), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, float2(-8.0, -8.0), float2(8.0, 8.0)) * invFull;

    float3 rgbA = 0.5 * (
        gTex0.Sample(gLinearClamp, saturate(uv + dir * (1.0 / 3.0 - 0.5))).rgb +
        gTex0.Sample(gLinearClamp, saturate(uv + dir * (2.0 / 3.0 - 0.5))).rgb);
    float3 rgbB = rgbA * 0.5 + 0.25 * (
        gTex0.Sample(gLinearClamp, saturate(uv + dir * -0.5)).rgb +
        gTex0.Sample(gLinearClamp, saturate(uv + dir *  0.5)).rgb);
    float lumaB = Luma(rgbB);
    return (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
}

float ComputeAutoExposureScale()
{
    static const float2 kSamples[9] = {
        float2(0.25, 0.25), float2(0.50, 0.25), float2(0.75, 0.25),
        float2(0.25, 0.50), float2(0.50, 0.50), float2(0.75, 0.50),
        float2(0.25, 0.75), float2(0.50, 0.75), float2(0.75, 0.75)
    };
    static const float kWeights[9] = {
        0.08, 0.12, 0.08,
        0.12, 0.20, 0.12,
        0.08, 0.12, 0.08
    };
    float avgLum = 0.0;
    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        float3 c = gTex0.SampleLevel(gLinearClamp, kSamples[i], 0).rgb;
        avgLum += max(0.02, Luma(c)) * kWeights[i];
    }
    return clamp(0.24 / max(avgLum, 0.04), 0.45, 2.25);
}

float4 PSMain(PSIn input) : SV_TARGET
{
    int mode = (int)(gParams0.x + 0.5);

    if (mode == 0) // Bright-pass extraction for Emissive Bloom
    {
        float3 col = gTex0.Sample(gLinearClamp, input.uv).rgb;
        float lum = max(col.r, max(col.g, col.b));
        float soft = saturate((lum - gParams0.y + 0.25) / 0.5);
        float weight = max(lum - gParams0.y, 0.0) + soft * soft * 0.15;
        return float4(col * (weight / max(lum, 1e-4)), 1.0);
    }
    if (mode == 1 || mode == 2) // Separable 9-tap Gaussian blur
    {
        static const float w[5] = {0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216};
        float2 dir = (mode == 1) ? float2(gParams1.y, 0.0) : float2(0.0, gParams1.z);
        float3 res = gTex0.Sample(gLinearClamp, input.uv).rgb * w[0];
        [unroll]
        for (int i = 1; i < 5; ++i)
        {
            res += gTex0.Sample(gLinearClamp, input.uv + dir * (i * 1.5)).rgb * w[i];
            res += gTex0.Sample(gLinearClamp, input.uv - dir * (i * 1.5)).rgb * w[i];
        }
        return float4(res, 1.0);
    }
    if (mode == 4) // Horizontally-flipped rear-view mirror blit
    {
        float2 muv = float2(gParams2.w > 0.5 ? (1.0 - input.uv.x) : input.uv.x, input.uv.y);
        float3 hdr = gTex0.Sample(gLinearClamp, muv).rgb * max(0.05, gParams1.x);
        float3 col = (gParams0.w > 0.5) ? ACESFilm(hdr) : saturate(hdr);
        col = pow(max(col, 0.0), 1.0 / 2.2);
        return float4(col, 1.0);
    }

    // Mode 3: Panini + FXAA + Radial Speed Blur + Chromatic Aberration + Bloom + Lens Flare + God Rays + Auto Exposure + ACES + Color Grading + Vignette
    float2 sampleUv = PaniniUv(input.uv, gPostFxExtra.w);
    float2 q = sampleUv - 0.5;
    float qLen = length(q);
    bool useFxaa = (gPostFxExtra.x > 0.5);
    float radW = max(0.0, gParams2.x) * smoothstep(0.18, 0.72, qLen);
    float3 hdr = float3(0.0, 0.0, 0.0);
    if (radW > 0.001)
    {
        [unroll]
        for (int k = 0; k < 6; ++k)
        {
            hdr += gTex0.Sample(gLinearClamp, saturate(sampleUv - q * radW * (float(k) * 0.012))).rgb;
        }
        hdr *= (1.0 / 6.0);
    }
    else
    {
        hdr = SampleSceneFxaa(sampleUv, gScreenParams.xy, useFxaa);
    }

    float ca = saturate(gParams2.y);
    if (ca > 0.005)
    {
        float2 ab = q * ca * dot(q, q) * 0.085;
        hdr.r = lerp(hdr.r, gTex0.Sample(gLinearClamp, saturate(sampleUv - ab)).r, ca);
        hdr.b = lerp(hdr.b, gTex0.Sample(gLinearClamp, saturate(sampleUv + ab)).b, ca);
    }

    if (gParams1.w > 0.5)
    {
        hdr += gTex1.Sample(gLinearClamp, sampleUv).rgb * gParams0.z;

        // Screen-Space Lens Flare (4 chromatic ghosts + subtle radial halo from bloom bright-pass gTex1)
        float flareStr = max(0.0, gPostFxExtra.y);
        if (flareStr > 0.001)
        {
            float2 flipUv = 1.0 - sampleUv;
            float2 ghostVec = (0.5 - flipUv) * 0.42;
            static const float3 kGhostTints[4] = {
                float3(1.00, 0.85, 0.65),
                float3(0.65, 0.90, 1.00),
                float3(1.00, 0.68, 0.52),
                float3(0.72, 0.82, 1.00)
            };
            float3 flare = float3(0.0, 0.0, 0.0);
            [unroll]
            for (int g = 0; g < 4; ++g)
            {
                float2 guv = saturate(flipUv + ghostVec * float(g));
                float w = pow(max(0.0, 1.0 - length(guv - 0.5) * 1.45), 2.5);
                flare += gTex1.SampleLevel(gLinearClamp, guv, 0).rgb * kGhostTints[g] * w;
            }
            float2 haloVec = normalize(ghostVec + float2(1e-5, 0.0)) * 0.28;
            float2 huv = saturate(flipUv + haloVec);
            float haloW = pow(max(0.0, 1.0 - length(huv - 0.5) * 1.8), 3.0);
            flare += gTex1.SampleLevel(gLinearClamp, huv, 0).rgb * haloW * 0.45;
            hdr += flare * flareStr * 0.22;
        }
    }

    // Screen-Space Volumetric Sun Shafts (God Rays) using bright-pass buffer gTex1
    float shaftStr = gSunShaftParams.z;
    if (shaftStr > 0.001)
    {
        float2 deltaUv = (sampleUv - gSunShaftParams.xy) * (0.85 / 16.0);
        float jitter = frac(52.9829189 * frac(dot(input.pos.xy, float2(0.06711056, 0.00583715))));
        float2 suv = sampleUv - deltaUv * jitter;
        float illumDecay = 1.0;
        float decay = clamp(gSunShaftParams.w, 0.80, 0.99);
        float3 shafts = float3(0.0, 0.0, 0.0);
        [unroll]
        for (int s = 0; s < 16; ++s)
        {
            suv -= deltaUv;
            if (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0)
            {
                float3 sc = gTex1.SampleLevel(gLinearClamp, suv, 0).rgb;
                shafts += sc * illumDecay * 0.085;
            }
            illumDecay *= decay;
        }
        hdr += clamp(shafts, 0.0, 4.0) * shaftStr * float3(1.06, 0.98, 0.86);
    }

    float autoExpMul = (gPostFxExtra.z > 0.5) ? ComputeAutoExposureScale() : 1.0;
    hdr *= max(0.05, gParams1.x * autoExpMul);

    float3 outCol = (gParams0.w > 0.5) ? ACESFilm(hdr) : saturate(hdr);

    // Real-time Color Grading: white-balance temperature -> contrast -> saturation
    float temp = clamp(gGradeParams.z, -1.0, 1.0);
    outCol *= float3(1.0 + temp * 0.14, 1.0 + temp * 0.03, 1.0 - temp * 0.16);
    float contrast = max(0.25, gGradeParams.y);
    outCol = saturate((outCol - 0.5) * contrast + 0.5);
    float sat = max(0.0, gGradeParams.x);
    float lum = dot(outCol, float3(0.2126, 0.7152, 0.0722));
    outCol = saturate(lerp(float3(lum, lum, lum), outCol, sat));

    float vig = saturate(max(max(gParams2.z, gGradeParams.w), gScreenParams.w));
    outCol *= 1.0 - vig * dot(q, q) * 1.35;
    outCol += float3(0.02, 0.09, 0.30) * ca * smoothstep(0.30, 0.75, qLen);
    outCol = pow(max(outCol, 0.0), 1.0 / 2.2);
    return float4(outCol, 1.0);
}
)HLSL";

// Infinite anti-aliased multi-scale neutral ground grid (no RGB axis lines, no finite boundary)
constexpr const char* kInfiniteGridShaderSource = R"HLSL(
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
)HLSL";

// Paper 2D / Flipbook Sprite shader (textured alpha-blended world or camera-facing billboard quad)
constexpr const char* kSpriteShaderSource = R"HLSL(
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
)HLSL";

} // namespace Pi
