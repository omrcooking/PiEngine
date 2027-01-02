// DXR 1.1 Inline Ray Tracing (RayQuery) — Real hardware shadows, hemisphere AO & hit-colored reflections
// Compiled with dxc.exe -T cs_6_5 -E CSMain

cbuffer RtConstants : register(b0)
{
    float4x4 gInvViewProj;
    float4 gSunDirAndStrength;    // xyz = direction TOWARD sun (normalized), w = shadow strength (0..1)
    float4 gCameraPosAndAoRadius; // xyz = camera world pos, w = AO max ray distance
    float4 gScreenAndInvScreen;   // xy = render width/height, zw = 1/width, 1/height
    float4 gMisc;                 // x = aoStrength (0..1), y = frameIndex, z = normalBias, w = hasDirLight
    float4 gReflParams;           // x = reflections enabled (0/1), y = maxReflDist, z = strength, w = maxInstanceCount
    float4 gTemporalParams;       // x = temporalWeight (0..0.95), y = hasHistory (0/1), z/w = reserved
};

RaytracingAccelerationStructure gSceneTLAS : register(t0);
Texture2D<float> gSceneDepth : register(t1);
StructuredBuffer<float4> gInstanceColors : register(t2); // rgb = linear base color, a = reflectivity (0..1)
Texture2D<float2> gPrevShadowAo : register(t3);
Texture2D<float4> gPrevRefl     : register(t4);

RWTexture2D<float2> gOutRtShadowAo : register(u0); // r = sun shadow factor, g = ambient occlusion factor
RWTexture2D<float4> gOutRtRefl     : register(u1); // rgb = hit-colored reflection, a = blend weight

static const float kPi = 3.14159265359;

float3 ReconstructWorldPos(int2 px, float depth)
{
    float2 uv = (float2(px) + 0.5) * gScreenAndInvScreen.zw;
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float4 clip = float4(ndc, depth, 1.0);
    float4 world = mul(clip, gInvViewProj);
    return world.xyz / max(world.w, 1e-6);
}

float LoadDepthClamped(int2 px)
{
    int2 maxPx = int2(gScreenAndInvScreen.xy) - 1;
    return gSceneDepth.Load(int3(clamp(px, int2(0, 0), maxPx), 0));
}

float3 ReconstructNormal(int2 px, float centerDepth, float3 centerPos)
{
    float dL = LoadDepthClamped(px + int2(-1, 0));
    float dR = LoadDepthClamped(px + int2( 1, 0));
    float dD = LoadDepthClamped(px + int2( 0, 1));
    float dU = LoadDepthClamped(px + int2( 0,-1));

    float3 dpdx;
    if (abs(dL - centerDepth) < abs(dR - centerDepth))
        dpdx = centerPos - ReconstructWorldPos(px + int2(-1, 0), dL);
    else
        dpdx = ReconstructWorldPos(px + int2( 1, 0), dR) - centerPos;

    float3 dpdy;
    if (abs(dU - centerDepth) < abs(dD - centerDepth))
        dpdy = centerPos - ReconstructWorldPos(px + int2( 0,-1), dU);
    else
        dpdy = ReconstructWorldPos(px + int2( 0, 1), dD) - centerPos;

    float3 n = cross(dpdy, dpdx);
    float len = length(n);
    if (len < 1e-6)
        return float3(0.0, 1.0, 0.0);
    n /= len;

    float3 toCam = gCameraPosAndAoRadius.xyz - centerPos;
    if (dot(n, toCam) < 0.0)
        n = -n;
    return n;
}

float Hash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

void BuildOrthonormalBasis(float3 n, out float3 t, out float3 b)
{
    float3 up = abs(n.y) < 0.99 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    uint w = (uint)gScreenAndInvScreen.x;
    uint h = (uint)gScreenAndInvScreen.y;
    if (dtid.x >= w || dtid.y >= h)
        return;

    int2 px = int2(dtid.xy);
    float depth = gSceneDepth.Load(int3(px, 0));
    if (depth >= 0.99999)
    {
        gOutRtShadowAo[dtid.xy] = float2(1.0, 1.0);
        gOutRtRefl[dtid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float3 worldPos = ReconstructWorldPos(px, depth);
    float3 N = ReconstructNormal(px, depth, worldPos);
    float bias = gMisc.z;
    float3 origin = worldPos + N * bias;

    // 1) Hardware DXR 1.1 Sun Shadow Ray
    float shadow = 1.0;
    if (gMisc.w > 0.5 && gSunDirAndStrength.w > 0.001)
    {
        float3 sunDir = normalize(gSunDirAndStrength.xyz);
        if (dot(N, sunDir) > 0.01)
        {
            RayDesc ray;
            ray.Origin = origin;
            ray.Direction = sunDir;
            ray.TMin = 0.02;
            ray.TMax = 500.0;

            RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> q;
            q.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, ray);
            q.Proceed();

            if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
            {
                shadow = 1.0 - saturate(gSunDirAndStrength.w);
            }
        }
    }

    // 2) Hardware DXR 1.1 4-Ray Cosine-Weighted Hemisphere Ambient Occlusion
    float ao = 1.0;
    float aoStrength = saturate(gMisc.x);
    float aoRadius = max(gCameraPosAndAoRadius.w, 0.25);
    if (aoStrength > 0.001)
    {
        float3 T, B;
        BuildOrthonormalBasis(N, T, B);
        float baseAngle = Hash12(float2(px) + gMisc.y * 17.31) * 2.0 * kPi;
        float occ = 0.0;
        const int kAoRays = 4;
        [unroll]
        for (int i = 0; i < kAoRays; ++i)
        {
            float fi = (float(i) + 0.5) / float(kAoRays);
            float phi = baseAngle + float(i) * (2.0 * kPi / float(kAoRays)) + Hash12(float2(px) * 1.37 + float(i) * 11.7) * 0.6;
            float r = sqrt(fi);
            float z = sqrt(max(0.0, 1.0 - fi));
            float3 localDir = float3(cos(phi) * r, sin(phi) * r, z);
            float3 rayDir = normalize(localDir.x * T + localDir.y * B + localDir.z * N);

            RayDesc ray;
            ray.Origin = origin;
            ray.Direction = rayDir;
            ray.TMin = 0.02;
            ray.TMax = aoRadius;

            RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> q;
            q.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, ray);
            q.Proceed();

            if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
            {
                float dist = q.CommittedRayT();
                float falloff = saturate(1.0 - dist / aoRadius);
                occ += falloff;
            }
        }
        ao = 1.0 - saturate((occ / float(kAoRays)) * aoStrength);
    }

    float2 curShadowAo = float2(shadow, ao);
    if (gTemporalParams.y > 0.5 && gTemporalParams.x > 0.001)
    {
        float2 prevSA = gPrevShadowAo.Load(int3(px, 0));
        curShadowAo = lerp(curShadowAo, prevSA, saturate(gTemporalParams.x));
    }
    gOutRtShadowAo[dtid.xy] = curShadowAo;

    // 3) Hardware DXR 1.1 Specular Reflection Ray (Hit-colored via TLAS InstanceID)
    float4 reflOut = float4(0.0, 0.0, 0.0, 0.0);
    if (gReflParams.x > 0.5 && gReflParams.z > 0.001)
    {
        float3 V = normalize(worldPos - gCameraPosAndAoRadius.xyz);
        float ndotv = saturate(dot(N, -V));
        float fresnel = 0.04 + 0.96 * pow(1.0 - ndotv, 5.0);
        float3 R = reflect(V, N);

        RayDesc ray;
        ray.Origin = origin;
        ray.Direction = R;
        ray.TMin = 0.06;
        ray.TMax = max(gReflParams.y, 1.0);

        RayQuery<RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> q;
        q.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, ray);
        q.Proceed();

        if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        {
            uint instId = q.CommittedInstanceID();
            uint maxInst = (uint)gReflParams.w;
            if (instId < maxInst)
            {
                float4 hitData = gInstanceColors[instId];
                float distFade = saturate(1.0 - q.CommittedRayT() / ray.TMax);
                float weight = saturate(fresnel * gReflParams.z * distFade * (0.35 + 0.65 * hitData.a));
                // Modulate hit color gently by sun hemisphere so occluded corners feel grounded
                float3 reflColor = hitData.rgb * lerp(0.55, 1.15, shadow);
                reflOut = float4(reflColor, weight);
            }
        }
    }
    if (gTemporalParams.y > 0.5 && gTemporalParams.x > 0.001)
    {
        float4 prevR = gPrevRefl.Load(int3(px, 0));
        reflOut = lerp(reflOut, prevR, saturate(gTemporalParams.x));
    }
    gOutRtRefl[dtid.xy] = reflOut;
}
