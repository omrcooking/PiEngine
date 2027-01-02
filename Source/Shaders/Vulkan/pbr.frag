#version 450

layout(location = 0) in vec3 vWPos;
layout(location = 1) in vec3 vWNrm;
layout(location = 2) in vec2 vUv;
layout(location = 3) in vec4 vShadowPos;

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

layout(set = 0, binding = 1) uniform sampler2D uAlbedoTex;
layout(set = 0, binding = 2) uniform sampler2D uShadowMap;

layout(push_constant) uniform ObjPC {
    mat4 uModel;
    vec4 uBaseColorRough;
    vec4 uMetalFlags;
    vec4 uEmissive;
} pc;

const float PI = 3.14159265;

float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float ndh = max(dot(N, H), 0.0);
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-5);
}

float GeometrySchlickGGX(float ndv, float r) {
    float k = (r + 1.0) * (r + 1.0) / 8.0;
    return ndv / max(ndv * (1.0 - k) + k, 1e-5);
}

vec3 FresnelSchlick(float cosT, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosT, 0.0, 1.0), 5.0);
}

vec3 EvalLight(vec3 N, vec3 V, vec3 L, vec3 rad, vec3 albedo, float rough, float metal, vec3 F0) {
    float ndl = max(dot(N, L), 0.0);
    if (ndl <= 0.0) return vec3(0.0);
    vec3 H = normalize(V + L);
    float D = DistributionGGX(N, H, rough);
    float G = GeometrySchlickGGX(max(dot(N, V), 0.0), rough) * GeometrySchlickGGX(ndl, rough);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
    vec3 spec = (D * G * F) / max(4.0 * max(dot(N, V), 0.0) * ndl, 1e-4);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
    return (kD * albedo / PI + spec) * rad * ndl;
}

float SampleShadowPCF(vec4 sp, float ndl) {
    vec3 proj = sp.xyz / max(sp.w, 1e-5);
    vec2 uv = proj.xy * 0.5 + 0.5;
    float d = proj.z;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || d < 0.0 || d > 1.0) return 1.0;
    float bias = max(0.0022 * (1.0 - ndl), 0.0006);
    float texel = 1.0 / 2048.0;
    float occ = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            float mapD = texture(uShadowMap, uv + vec2(float(x), float(y)) * texel).r;
            occ += (d - bias > mapD) ? 1.0 : 0.0;
        }
    }
    return 1.0 - (occ / 9.0) * 0.72;
}

vec3 ACES(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 albedo = pow(max(pc.uBaseColorRough.rgb, vec3(0.0)), vec3(2.2));
    if (pc.uMetalFlags.y > 0.5) {
        vec3 texCol = texture(uAlbedoTex, vUv).rgb;
        albedo *= pow(max(texCol, vec3(0.0)), vec3(2.2));
    }

    float rough = clamp(pc.uBaseColorRough.a, 0.05, 1.0);
    float metal = clamp(pc.uMetalFlags.x, 0.0, 1.0);
    vec3 N = normalize(vWNrm);
    vec3 V = normalize(u.uCamPosTime.xyz - vWPos);
    vec3 L = normalize(u.uSunDirInt.xyz);
    vec3 F0 = mix(vec3(0.04), albedo, metal);

    float shadow = SampleShadowPCF(vShadowPos, max(dot(N, L), 0.0));
    vec3 color = EvalLight(N, V, L, u.uSunColorAmb.rgb * u.uSunDirInt.w, albedo, rough, metal, F0) * shadow;
    int cnt = int(u.uLightCount.x);
    for (int i = 0; i < cnt; ++i) {
        vec3 toL = u.uLightPosRange[i].xyz - vWPos;
        float dist = length(toL);
        float rng = max(u.uLightPosRange[i].w, 0.1);
        if (dist < rng) {
            float att = pow(clamp(1.0 - dist / rng, 0.0, 1.0), 2.0) / max(dist * dist * 0.25 + 1.0, 1.0);
            color += EvalLight(N, V, toL / max(dist, 1e-4), u.uLightColInt[i].rgb * u.uLightColInt[i].w * att, albedo, rough, metal, F0);
        }
    }

    vec3 skyTint = mix(vec3(0.45, 0.58, 0.78), clamp(pow(max(u.uBgFog.rgb, vec3(0.0)), vec3(2.2)) * 1.35 + vec3(0.12), 0.0, 1.5), 0.45);
    vec3 groundTint = mix(vec3(0.14, 0.15, 0.18), skyTint * 0.32, 0.5);
    vec3 hemi = mix(groundTint, skyTint, N.y * 0.5 + 0.5);
    color += albedo * hemi * u.uSunColorAmb.w * (1.0 - metal * 0.65);
    // Physical sky-gradient specular IBL approximation for metallic/glossy surfaces
    vec3 R = reflect(-V, N);
    vec3 skySpec = mix(groundTint * 1.15, skyTint * 1.10, clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
    float sunSpec = pow(clamp(dot(R, L), 0.0, 1.0), mix(64.0, 4.0, rough)) * u.uSunDirInt.w * 0.35;
    vec3 F_ibl = FresnelSchlick(max(dot(N, V), 0.0), F0);
    color += (skySpec * u.uSunColorAmb.w + u.uSunColorAmb.rgb * sunSpec) * F_ibl * (1.0 - rough * 0.85);
    color += pc.uEmissive.rgb * pc.uMetalFlags.w;

    float dCam = length(u.uCamPosTime.xyz - vWPos);
    float fog = 1.0 - exp(-u.uBgFog.w * dCam * 0.28);
    color = mix(color, pow(max(u.uBgFog.rgb, vec3(0.0)), vec3(2.2)), clamp(fog, 0.0, 1.0));

    if (pc.uMetalFlags.z > 0.5) {
        float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
        color += vec3(0.22, 0.52, 1.0) * rim * 0.6;
    }

    vec3 mapped = pow(ACES(color * max(u.uCloudParams.w, 0.1)), vec3(1.0 / 2.2));
    outColor = vec4(mapped, 1.0);
}
