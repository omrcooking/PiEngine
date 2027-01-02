#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform FrameUBO {
    mat4 uViewProj;
    mat4 uInvViewProj;
    vec4 uCamPosTime;
    vec4 uSunDirInt;
    vec4 uSunColorAmb;
    vec4 uBgFog;
    vec4 uCloudParams;
    vec4 uLightCount;
    vec4 uLightPosRange[8];
    vec4 uLightColInt[8];
    mat4 uLightViewProj;
} u;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(
        mix(hash21(i), hash21(i + vec2(1.0, 0.0)), f.x),
        mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), f.x),
        f.y);
}

float fbm(vec2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * noise2(p);
        p *= 2.03;
        a *= 0.5;
    }
    return v;
}

vec3 ACES(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec4 farClip = u.uInvViewProj * vec4(vUv, 1.0, 1.0);
    vec3 dir = normalize(farClip.xyz / max(farClip.w, 1e-5) - u.uCamPosTime.xyz);
    vec3 sunDir = normalize(u.uSunDirInt.xyz);
    float elev = clamp(sunDir.y, -0.3, 1.0);
    float dayT = smoothstep(-0.15, 0.25, elev);
    float h = clamp(dir.y * 1.15, 0.0, 1.0);

    vec3 zenith = mix(vec3(0.015, 0.025, 0.06), vec3(0.14, 0.34, 0.72), dayT);
    vec3 horizon = mix(
        vec3(0.04, 0.05, 0.09),
        mix(vec3(0.95, 0.52, 0.28), vec3(0.62, 0.78, 0.96), smoothstep(0.05, 0.45, elev)),
        dayT);
    vec3 sky = mix(horizon, zenith, pow(h, 0.55));
    if (dir.y < 0.0) {
        sky = mix(horizon * 0.65, vec3(0.08, 0.10, 0.13), clamp(-dir.y * 3.0, 0.0, 1.0));
    }

    float mu = max(dot(dir, sunDir), 0.0);
    sky += u.uSunColorAmb.rgb * pow(mu, 18.0) * 0.28 * dayT;
    sky += u.uSunColorAmb.rgb * smoothstep(0.9990, 0.9997, mu) * 5.0 * dayT;

    if (dir.y > 0.02 && u.uCloudParams.x > 0.01) {
        vec2 uv = dir.xz / (dir.y + 0.16) * 1.35 + vec2(u.uCamPosTime.w * u.uCloudParams.z * 0.0025, u.uCamPosTime.w * 0.004);
        float n = fbm(uv);
        float c = smoothstep(1.0 - u.uCloudParams.x * 0.9, 1.0 - u.uCloudParams.x * 0.2 + 0.25, n);
        vec3 cCol = mix(vec3(0.28, 0.32, 0.40), vec3(1.0, 0.98, 0.95), 0.45 + 0.55 * dayT) + u.uSunColorAmb.rgb * pow(mu, 6.0) * 0.35;
        sky = mix(sky, cCol, c * clamp(u.uCloudParams.y, 0.0, 1.0) * smoothstep(0.02, 0.18, dir.y));
    }

    // Subtle night starfield when sun drops below horizon (DX12 Sky.hlsl parity)
    float nightT = 1.0 - smoothstep(-0.08, 0.12, elev);
    if (nightT > 0.01 && dir.y > 0.05) {
        vec2 starUv = floor(dir.xz / max(dir.y + 0.2, 0.2) * 180.0);
        float sr = hash21(starUv);
        if (sr > 0.9965) {
            float twinkle = 0.65 + 0.35 * sin(u.uCamPosTime.w * 2.5 + sr * 400.0);
            sky += vec3(0.85, 0.90, 1.0) * (sr - 0.9965) * 320.0 * twinkle * nightT * smoothstep(0.05, 0.25, dir.y);
        }
    }

    // Gentle blend of user background/fog color near the horizon
    float fogHz = clamp(u.uBgFog.w * 1.8, 0.0, 0.65) * (1.0 - smoothstep(0.0, 0.35, max(dir.y, 0.0)));
    sky = mix(sky, pow(max(u.uBgFog.rgb, vec3(0.0)), vec3(2.2)), fogHz);

    vec3 mapped = pow(ACES(sky * max(u.uCloudParams.w, 0.1)), vec3(1.0 / 2.2));
    outColor = vec4(mapped, 1.0);
}
