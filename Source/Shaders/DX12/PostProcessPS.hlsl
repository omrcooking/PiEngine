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
