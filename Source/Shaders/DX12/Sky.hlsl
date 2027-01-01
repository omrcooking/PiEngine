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
