#include <metal_stdlib>
using namespace metal;

struct FrameUniforms {
    float4x4 viewProj;
    float4x4 invViewProj;
    float4 camPosTime;
    float4 sunDirInt;
    float4 sunColorAmb;
    float4 bgFog;
    float4 cloudParams;
    float4 lightCount;
    float4 lightPosRange[8];
    float4 lightColInt[8];
};

struct ObjUniforms {
    float4x4 model;
    float4 baseColorRough;
    float4 metalFlags;
    float4 emissive;
};

struct PbrVertexIn {
    float3 pos [[attribute(0)]];
    float3 nrm [[attribute(1)]];
    float2 uv  [[attribute(2)]];
};

struct PbrVertexOut {
    float4 pos [[position]];
    float3 wPos;
    float3 wNrm;
    float2 uv;
};

struct SkyVertexOut {
    float4 pos [[position]];
    float2 uv;
};

static inline float3 acesFilm(float3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

static inline float hash21(float2 p) {
    p = fract(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

static inline float noise2(float2 p) {
    float2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21(i), hash21(i + float2(1.0, 0.0)), f.x),
               mix(hash21(i + float2(0.0, 1.0)), hash21(i + float2(1.0, 1.0)), f.x), f.y);
}

static inline float fbm(float2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) { v += a * noise2(p); p *= 2.03; a *= 0.5; }
    return v;
}

vertex SkyVertexOut pi_sky_vert(uint vid [[vertex_id]]) {
    SkyVertexOut o;
    float2 p = float2((vid == 2) ? 3.0 : -1.0, (vid == 1) ? 3.0 : -1.0);
    o.pos = float4(p, 0.9999, 1.0);
    o.uv = p;
    return o;
}

fragment float4 pi_sky_frag(SkyVertexOut in [[stage_in]], constant FrameUniforms& u [[buffer(0)]]) {
    float4 farClip = u.invViewProj * float4(in.uv, 1.0, 1.0);
    float3 dir = normalize(farClip.xyz / max(farClip.w, 1e-5) - u.camPosTime.xyz);
    float3 sunDir = normalize(u.sunDirInt.xyz);
    float elev = clamp(sunDir.y, -0.3, 1.0);
    float dayT = smoothstep(-0.15, 0.25, elev);
    float h = clamp(dir.y * 1.15, 0.0, 1.0);
    float3 zenith = mix(float3(0.015, 0.025, 0.06), float3(0.14, 0.34, 0.72), dayT);
    float3 horizon = mix(float3(0.04, 0.05, 0.09), mix(float3(0.95, 0.52, 0.28), float3(0.62, 0.78, 0.96), smoothstep(0.05, 0.45, elev)), dayT);
    float3 sky = mix(horizon, zenith, pow(h, 0.55));
    if (dir.y < 0.0) sky = mix(horizon * 0.65, float3(0.08, 0.10, 0.13), clamp(-dir.y * 3.0, 0.0, 1.0));
    float mu = max(dot(dir, sunDir), 0.0);
    sky += u.sunColorAmb.rgb * pow(mu, 18.0) * 0.28 * dayT;
    sky += u.sunColorAmb.rgb * smoothstep(0.9990, 0.9997, mu) * 5.0 * dayT;
    if (dir.y > 0.02 && u.cloudParams.x > 0.01) {
        float2 uv = dir.xz / (dir.y + 0.16) * 1.35 + float2(u.camPosTime.w * u.cloudParams.z * 0.0025, u.camPosTime.w * 0.004);
        float c = smoothstep(1.0 - u.cloudParams.x * 0.9, 1.0 - u.cloudParams.x * 0.2 + 0.25, fbm(uv));
        float3 cCol = mix(float3(0.28, 0.32, 0.40), float3(1.0, 0.98, 0.95), 0.45 + 0.55 * dayT) + u.sunColorAmb.rgb * pow(mu, 6.0) * 0.35;
        sky = mix(sky, cCol, c * clamp(u.cloudParams.y, 0.0, 1.0) * smoothstep(0.02, 0.18, dir.y));
    }
    return float4(pow(acesFilm(sky * max(u.cloudParams.w, 0.1)), float3(1.0 / 2.2)), 1.0);
}

vertex PbrVertexOut pi_pbr_vert(
    PbrVertexIn in [[stage_in]],
    constant FrameUniforms& u [[buffer(0)]],
    constant ObjUniforms& o [[buffer(1)]]) {
    PbrVertexOut out;
    float4 wp = o.model * float4(in.pos, 1.0);
    out.wPos = wp.xyz;
    out.wNrm = normalize((o.model * float4(in.nrm, 0.0)).xyz);
    out.uv = in.uv;
    out.pos = u.viewProj * wp;
    return out;
}

fragment float4 pi_pbr_frag(
    PbrVertexOut in [[stage_in]],
    constant FrameUniforms& u [[buffer(0)]],
    constant ObjUniforms& o [[buffer(1)]],
    texture2d<float> albedoTex [[texture(0)]],
    sampler samp [[sampler(0)]]) {
    constexpr float kPi = 3.14159265;
    float3 albedo = pow(max(o.baseColorRough.rgb, float3(0.0)), float3(2.2));
    if (o.metalFlags.y > 0.5) albedo *= pow(max(albedoTex.sample(samp, in.uv).rgb, float3(0.0)), float3(2.2));
    float rough = clamp(o.baseColorRough.a, 0.05, 1.0);
    float metal = clamp(o.metalFlags.x, 0.0, 1.0);
    float3 N = normalize(in.wNrm);
    float3 V = normalize(u.camPosTime.xyz - in.wPos);
    float3 L = normalize(u.sunDirInt.xyz);
    float3 F0 = mix(float3(0.04), albedo, metal);
    float ndl = max(dot(N, L), 0.0);
    float3 H = normalize(V + L);
    float a = rough * rough, a2 = a * a, ndh = max(dot(N, H), 0.0);
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / max(kPi * denom * denom, 1e-5);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float ndv = max(dot(N, V), 0.0);
    float G = (ndv / max(ndv * (1.0 - k) + k, 1e-5)) * (ndl / max(ndl * (1.0 - k) + k, 1e-5));
    float3 F = F0 + (1.0 - F0) * pow(clamp(1.0 - max(dot(H, V), 0.0), 0.0, 1.0), 5.0);
    float3 spec = (D * G * F) / max(4.0 * ndv * ndl, 1e-4);
    float3 color = ((1.0 - F) * (1.0 - metal) * albedo / kPi + spec) * (u.sunColorAmb.rgb * u.sunDirInt.w) * ndl;
    int lightCount = min(int(u.lightCount.x), 8);
    for (int i = 0; i < lightCount; ++i) {
        float3 toL = u.lightPosRange[i].xyz - in.wPos;
        float dist = length(toL);
        float range = max(u.lightPosRange[i].w, 0.5);
        if (dist < range) {
            float3 plL = toL / max(dist, 1e-4);
            float att = clamp(1.0 - dist / range, 0.0, 1.0);
            att *= att;
            float pNdl = max(dot(N, plL), 0.0);
            if (pNdl > 0.0) {
                float3 pH = normalize(V + plL);
                float pNdh = max(dot(N, pH), 0.0);
                float pDen = pNdh * pNdh * (a2 - 1.0) + 1.0;
                float pD = a2 / max(kPi * pDen * pDen, 1e-5);
                float pG = (ndv / max(ndv * (1.0 - k) + k, 1e-5)) * (pNdl / max(pNdl * (1.0 - k) + k, 1e-5));
                float3 pF = F0 + (1.0 - F0) * pow(clamp(1.0 - max(dot(pH, V), 0.0), 0.0, 1.0), 5.0);
                float3 pSpec = (pD * pG * pF) / max(4.0 * ndv * pNdl, 1e-4);
                color += ((1.0 - pF) * (1.0 - metal) * albedo / kPi + pSpec) * (u.lightColInt[i].rgb * u.lightColInt[i].w * att) * pNdl;
            }
        }
    }
    float3 hemi = mix(float3(0.14, 0.15, 0.18), float3(0.45, 0.58, 0.78), N.y * 0.5 + 0.5);
    color += albedo * hemi * u.sunColorAmb.w * (1.0 - metal * 0.65) + o.emissive.rgb * o.metalFlags.w;
    float dCam = length(u.camPosTime.xyz - in.wPos);
    color = mix(color, pow(max(u.bgFog.rgb, float3(0.0)), float3(2.2)), clamp(1.0 - exp(-u.bgFog.w * dCam * 0.28), 0.0, 1.0));
    if (o.metalFlags.z > 0.5) color += float3(0.22, 0.52, 1.0) * pow(1.0 - ndv, 3.0) * 0.6;
    return float4(pow(acesFilm(color * max(u.cloudParams.w, 0.1)), float3(1.0 / 2.2)), 1.0);
}

struct LineVertexIn {
    float3 pos [[attribute(0)]];
    float3 col [[attribute(1)]];
};

struct LineVertexOut {
    float4 pos [[position]];
    float3 col;
};

vertex LineVertexOut pi_line_vert(LineVertexIn in [[stage_in]], constant FrameUniforms& u [[buffer(0)]]) {
    LineVertexOut o;
    o.pos = u.viewProj * float4(in.pos, 1.0);
    o.col = in.col;
    return o;
}

fragment float4 pi_line_frag(LineVertexOut in [[stage_in]]) {
    return float4(in.col, 1.0);
}
