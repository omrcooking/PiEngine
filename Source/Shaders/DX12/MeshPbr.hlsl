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
