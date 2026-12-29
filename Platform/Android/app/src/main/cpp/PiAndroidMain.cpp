// Pi Engine Android NativeActivity Runtime — PC-Parity OpenGL ES 3.0 Renderer
// Passes: (1) 2048x2048 PCF soft directional shadow map, (2) Procedural Rayleigh/Mie sky + sun + FBM clouds,
//         (3) Cook-Torrance GGX PBR with real .pimesh geometry, .pitex albedo textures, point lights,
//             exponential fog, exposure, and ACES Filmic tone mapping.

#include <android/asset_manager.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PiEngine", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PiEngine", __VA_ARGS__)

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr int kShadowSize = 2048;
constexpr int kMaxPointLights = 8;

struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
struct Mat4 { float m[16]{}; };

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 MulS(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Normalize(Vec3 v) {
    const float len = std::sqrt(Dot(v, v));
    if (len < 1e-6f) return {0.0f, 1.0f, 0.0f};
    return {v.x / len, v.y / len, v.z / len};
}

Mat4 Identity() {
    Mat4 r{};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

Mat4 Mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

Mat4 Perspective(float fovDeg, float aspect, float zNear, float zFar) {
    const float f = 1.0f / std::tan(std::clamp(fovDeg, 20.0f, 110.0f) * kDeg2Rad * 0.5f);
    Mat4 r{};
    r.m[0] = f / std::max(0.01f, aspect);
    r.m[5] = f;
    r.m[10] = (zFar + zNear) / (zNear - zFar);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * zFar * zNear) / (zNear - zFar);
    return r;
}

Mat4 Ortho(float l, float r, float b, float t, float n, float f) {
    Mat4 m = Identity();
    m.m[0] = 2.0f / (r - l);
    m.m[5] = 2.0f / (t - b);
    m.m[10] = -2.0f / (f - n);
    m.m[12] = -(r + l) / (r - l);
    m.m[13] = -(t + b) / (t - b);
    m.m[14] = -(f + n) / (f - n);
    return m;
}

Mat4 LookAt(Vec3 eye, Vec3 target, Vec3 up) {
    const Vec3 f = Normalize(Sub(target, eye));
    const Vec3 s = Normalize(Cross(f, up));
    const Vec3 u = Cross(s, f);
    Mat4 r = Identity();
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
    r.m[12] = -Dot(s, eye);
    r.m[13] = -Dot(u, eye);
    r.m[14] =  Dot(f, eye);
    return r;
}

bool InvertMat4(const Mat4& src, Mat4& out) {
    const float* m = src.m;
    float inv[16]{};
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (std::fabs(det) < 1e-8f) return false;
    det = 1.0f / det;
    for (int i = 0; i < 16; ++i) out.m[i] = inv[i] * det;
    return true;
}

Mat4 Translate(Vec3 t) { Mat4 r = Identity(); r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z; return r; }
Mat4 Scale(Vec3 s) { Mat4 r{}; r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z; r.m[15] = 1.0f; return r; }
Mat4 RotX(float deg) {
    const float c = std::cos(deg * kDeg2Rad), s = std::sin(deg * kDeg2Rad);
    Mat4 r = Identity(); r.m[5] = c; r.m[6] = s; r.m[9] = -s; r.m[10] = c; return r;
}
Mat4 RotY(float deg) {
    const float c = std::cos(deg * kDeg2Rad), s = std::sin(deg * kDeg2Rad);
    Mat4 r = Identity(); r.m[0] = c; r.m[2] = -s; r.m[8] = s; r.m[10] = c; return r;
}
Mat4 RotZ(float deg) {
    const float c = std::cos(deg * kDeg2Rad), s = std::sin(deg * kDeg2Rad);
    Mat4 r = Identity(); r.m[0] = c; r.m[1] = s; r.m[4] = -s; r.m[5] = c; return r;
}
Mat4 BuildModelMatrix(Vec3 pos, Vec3 rotDeg, Vec3 scale) {
    return Mul(Translate(pos), Mul(RotY(rotDeg.y), Mul(RotX(rotDeg.x), Mul(RotZ(rotDeg.z), Scale(scale)))));
}

struct SceneLighting {
    float sunAzimuthDeg = 42.0f;
    float sunElevationDeg = 52.0f;
    Vec3 sunColor{1.0f, 0.96f, 0.90f};
    float sunIntensity = 2.6f;
    float ambientIntensity = 0.28f;
    Vec3 backgroundColor{0.10f, 0.11f, 0.14f};
    float exposure = 1.0f;
    float fogDensity = 0.0f;
    bool shadowsEnabled = true;
    float shadowStrength = 0.85f;
    bool acesEnabled = true;
    bool skyEnabled = true;
    bool cloudsEnabled = true;
    float cloudCoverage = 0.52f;
    float cloudDensity = 0.72f;
};

struct PointLight {
    Vec3 pos{};
    Vec3 color{1.0f, 0.95f, 0.88f};
    float intensity = 2.0f;
    float range = 14.0f;
};

struct SceneEntity {
    Vec3 pos{};
    Vec3 rotDeg{};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    Vec3 color{0.78f, 0.80f, 0.84f};
    float roughness = 0.45f;
    float metallic = 0.10f;
    Vec3 emissive{0.0f, 0.0f, 0.0f};
    int meshIdx = -1;
    int texIdx = -1;
};

struct GpuMesh {
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    GLsizei indexCount = 0;
};

struct AndroidAppState {
    android_app* app = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    int32_t width = 0;
    int32_t height = 0;
    bool animating = false;
    bool pakChecked = false;
    bool sceneLoaded = false;
    bool usingFallbackScene = false;
    float timeSec = 0.0f;

    SceneLighting lighting{};
    std::vector<PointLight> pointLights;
    std::vector<SceneEntity> entities;

    Vec3 camTarget{0.0f, 0.8f, 0.0f};
    float camYaw = 0.65f;
    float camPitch = 0.38f;
    float camDistance = 8.5f;
    float camFovDeg = 60.0f;

    bool dragging = false;
    float lastTouchX = 0.0f;
    float lastTouchY = 0.0f;
    bool pinching = false;
    float lastPinchDist = 0.0f;

    // GPU resources
    GLuint shadowFbo = 0;
    GLuint shadowTex = 0;
    GLuint shadowProg = 0;
    GLint shLocMvp = -1;

    GLuint skyProg = 0;
    GLuint skyVao = 0;
    GLint skyLocInvVp = -1;
    GLint skyLocSunDir = -1;
    GLint skyLocSunColor = -1;
    GLint skyLocBgColor = -1;
    GLint skyLocParams = -1; // x=skyEnabled, y=cloudsEnabled, z=coverage, w=density
    GLint skyLocTimeExpAces = -1; // x=time, y=exposure, z=acesEnabled

    GLuint pbrProg = 0;
    GLint pbrLocMvp = -1;
    GLint pbrLocModel = -1;
    GLint pbrLocLightVp = -1;
    GLint pbrLocCamPos = -1;
    GLint pbrLocBaseColor = -1;
    GLint pbrLocMatParams = -1; // x=roughness, y=metallic, z=hasTex
    GLint pbrLocEmissive = -1;
    GLint pbrLocSunDir = -1;
    GLint pbrLocSunColor = -1;
    GLint pbrLocLightParams = -1; // x=sunIntensity, y=ambientIntensity, z=shadowsEnabled, w=shadowStrength
    GLint pbrLocPostParams = -1; // x=exposure, y=fogDensity, z=acesEnabled, w=numPointLights
    GLint pbrLocBgColor = -1;
    GLint pbrLocPtPos = -1;
    GLint pbrLocPtCol = -1;
    GLint pbrLocAlbedoTex = -1;
    GLint pbrLocShadowMap = -1;

    GLuint whiteTex = 0;
    GpuMesh fallbackCube{};
    std::unordered_map<int, GpuMesh> meshes;
    std::unordered_map<int, GLuint> textures;
};

// ---------------- Shaders (GLES 3.0) ----------------
constexpr const char* kShadowVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
uniform mat4 uLightMvp;
void main() {
    gl_Position = uLightMvp * vec4(aPos, 1.0);
}
)";

constexpr const char* kShadowFrag = R"(#version 300 es
precision mediump float;
void main() {}
)";

constexpr const char* kSkyVert = R"(#version 300 es
precision highp float;
out vec2 vNdc;
void main() {
    const vec2 pos[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vNdc = pos[gl_VertexID];
    gl_Position = vec4(vNdc, 0.9999, 1.0);
}
)";

constexpr const char* kSkyFrag = R"(#version 300 es
precision highp float;
in vec2 vNdc;
uniform mat4 uInvVp;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uBgColor;
uniform vec4 uSkyParams; // x=skyEnabled, y=cloudsEnabled, z=coverage, w=density
uniform vec3 uTimeExpAces; // x=time, y=exposure, z=acesEnabled
out vec4 fragColor;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * noise2(p);
        p = p * 2.03 + vec2(17.1, 31.7);
        a *= 0.5;
    }
    return v;
}

vec3 acesToneMap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec4 farP = uInvVp * vec4(vNdc, 1.0, 1.0);
    vec4 nearP = uInvVp * vec4(vNdc, -1.0, 1.0);
    vec3 rd = normalize(farP.xyz / farP.w - nearP.xyz / nearP.w);
    vec3 sunD = normalize(uSunDir);

    vec3 col;
    if (uSkyParams.x < 0.5) {
        col = uBgColor;
    } else {
        float h = clamp(rd.y, -0.2, 1.0);
        float sunElev = clamp(sunD.y * 1.4 + 0.25, 0.0, 1.0);
        vec3 zenith = mix(vec3(0.04, 0.07, 0.15), vec3(0.14, 0.36, 0.78), sunElev);
        vec3 horizon = mix(vec3(0.28, 0.18, 0.16), vec3(0.62, 0.78, 0.96), sunElev);
        float t = pow(clamp(h, 0.0, 1.0), 0.45);
        col = mix(horizon, zenith, t);

        if (rd.y < 0.0) {
            col = mix(horizon * 0.65, vec3(0.08, 0.09, 0.11), clamp(-rd.y * 3.5, 0.0, 1.0));
        }

        // Mie halo + solar disc
        float sdot = max(dot(rd, sunD), 0.0);
        col += uSunColor * pow(sdot, 8.0) * 0.32 * sunElev;
        col += uSunColor * pow(sdot, 64.0) * 1.4;
        col += uSunColor * smoothstep(0.9990, 0.9997, sdot) * 8.0;

        // Animated FBM clouds
        if (uSkyParams.y > 0.5 && rd.y > 0.03) {
            vec2 cuv = rd.xz / (rd.y + 0.16) * 1.45 + vec2(uTimeExpAces.x * 0.015, uTimeExpAces.x * 0.008);
            float n = fbm(cuv);
            float cov = clamp(uSkyParams.z, 0.0, 0.95);
            float c = smoothstep(1.0 - cov - 0.18, 1.0 - cov + 0.25, n);
            c *= smoothstep(0.03, 0.24, rd.y);
            float lit = 0.55 + 0.45 * clamp(dot(sunD, vec3(0.0, 1.0, 0.0)) + 0.3 * sdot, 0.0, 1.0);
            vec3 cloudCol = mix(vec3(0.45, 0.50, 0.60), vec3(1.0, 0.98, 0.94), lit);
            col = mix(col, cloudCol, clamp(c * uSkyParams.w, 0.0, 0.92));
        }
    }

    col *= max(uTimeExpAces.y, 0.05);
    if (uTimeExpAces.z > 0.5) {
        col = acesToneMap(col);
    } else {
        col = col / (col + vec3(1.0));
    }
    col = pow(max(col, vec3(0.0)), vec3(1.0 / 2.2));
    fragColor = vec4(col, 1.0);
}
)";

constexpr const char* kPbrVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;

uniform mat4 uMvp;
uniform mat4 uModel;
uniform mat4 uLightVp;

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec2 vUv;
out vec4 vShadowCoord;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vWorldNormal = normalize(mat3(uModel) * aNormal);
    vUv = aUv;
    vShadowCoord = uLightVp * wp;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

constexpr const char* kPbrFrag = R"(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec2 vUv;
in vec4 vShadowCoord;

uniform vec3 uCamPos;
uniform vec3 uBaseColor;
uniform vec3 uMatParams; // x=roughness, y=metallic, z=hasTex
uniform vec3 uEmissive;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec4 uLightParams; // x=sunIntensity, y=ambientIntensity, z=shadowsEnabled, w=shadowStrength
uniform vec4 uPostParams;  // x=exposure, y=fogDensity, z=acesEnabled, w=numPointLights
uniform vec3 uBgColor;
uniform vec4 uPtPos[8];    // xyz=pos, w=range
uniform vec4 uPtCol[8];    // rgb=color, a=intensity

uniform sampler2D uAlbedoTex;
uniform sampler2D uShadowMap;

out vec4 fragColor;

const float PI = 3.14159265359;

float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float d = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-5);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return GeometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           GeometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

float ComputeShadowPCF(vec4 sc, float ndl) {
    if (uLightParams.z < 0.5) return 1.0;
    vec3 proj = sc.xyz / max(sc.w, 1e-5);
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0) return 1.0;

    float bias = max(0.0022 * (1.0 - ndl), 0.0005);
    float texel = 1.0 / 2048.0;
    float shadow = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            float pcfDepth = texture(uShadowMap, proj.xy + vec2(float(x), float(y)) * texel).r;
            shadow += (proj.z - bias > pcfDepth) ? 1.0 : 0.0;
        }
    }
    shadow /= 9.0;
    return 1.0 - shadow * clamp(uLightParams.w, 0.0, 1.0);
}

vec3 acesToneMap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec3 texRgb = texture(uAlbedoTex, vUv).rgb;
    vec3 texLin = pow(max(texRgb, vec3(0.0)), vec3(2.2));
    vec3 baseLin = pow(max(uBaseColor, vec3(0.0)), vec3(2.2));
    vec3 albedo = mix(baseLin, baseLin * texLin, step(0.5, uMatParams.z));

    float roughness = clamp(uMatParams.x, 0.05, 1.0);
    float metallic = clamp(uMatParams.y, 0.0, 1.0);

    vec3 N = normalize(vWorldNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    if (dot(N, V) < 0.0) N = -N;

    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 Lo = vec3(0.0);

    // Directional Sun
    {
        vec3 L = normalize(uSunDir);
        vec3 H = normalize(V + L);
        float ndl = max(dot(N, L), 0.0);
        float shadow = ComputeShadowPCF(vShadowCoord, ndl);
        float D = DistributionGGX(N, H, roughness);
        float G = GeometrySmith(N, V, L, roughness);
        vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
        vec3 spec = (D * G * F) / max(4.0 * max(dot(N, V), 0.0) * ndl, 1e-4);
        vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
        Lo += (kD * albedo / PI + spec) * (uSunColor * uLightParams.x) * ndl * shadow;
    }

    // Dynamic Point Lights
    int numPts = int(uPostParams.w + 0.5);
    for (int i = 0; i < 8; ++i) {
        if (i >= numPts) break;
        vec3 toL = uPtPos[i].xyz - vWorldPos;
        float dist = length(toL);
        float range = max(uPtPos[i].w, 0.1);
        if (dist > range) continue;
        vec3 L = toL / max(dist, 1e-4);
        vec3 H = normalize(V + L);
        float ndl = max(dot(N, L), 0.0);
        float att = clamp(1.0 - dist / range, 0.0, 1.0);
        att = (att * att) / max(dist * dist * 0.25 + 1.0, 1.0);
        vec3 rad = uPtCol[i].rgb * uPtCol[i].a * att;
        float D = DistributionGGX(N, H, roughness);
        float G = GeometrySmith(N, V, L, roughness);
        vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
        vec3 spec = (D * G * F) / max(4.0 * max(dot(N, V), 0.0) * ndl, 1e-4);
        vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
        Lo += (kD * albedo / PI + spec) * rad * ndl;
    }

    // Hemisphere ambient + approximate sky specular reflection
    float hemi = 0.5 + 0.5 * N.y;
    vec3 skyAmb = mix(vec3(0.18, 0.19, 0.21), vec3(0.55, 0.68, 0.90), hemi);
    vec3 R = reflect(-V, N);
    vec3 envSpec = mix(vec3(0.12, 0.14, 0.18), vec3(0.55, 0.72, 0.98), clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
    vec3 Fenv = FresnelSchlick(max(dot(N, V), 0.0), F0);
    vec3 ambient = (skyAmb * albedo * (1.0 - metallic) + envSpec * Fenv * (1.0 - roughness * 0.75)) * max(uLightParams.y, 0.08) * 1.4;

    vec3 col = ambient + Lo + uEmissive;

    // Exponential distance fog
    if (uPostParams.y > 0.0001) {
        float dist = length(uCamPos - vWorldPos);
        float fogAmt = 1.0 - exp(-dist * uPostParams.y);
        col = mix(col, mix(uBgColor, vec3(0.52, 0.66, 0.86), 0.5), clamp(fogAmt, 0.0, 0.92));
    }

    col *= max(uPostParams.x, 0.05);
    if (uPostParams.z > 0.5) {
        col = acesToneMap(col);
    } else {
        col = col / (col + vec3(1.0));
    }
    col = pow(max(col, vec3(0.0)), vec3(1.0 / 2.2));
    fragColor = vec4(col, 1.0);
}
)";

// Fallback unit cube: pos(3), norm(3), uv(2)
constexpr float kCubeVerts[36 * 8] = {
    // +Z
    -0.5f,-0.5f, 0.5f,  0, 0, 1,  0,0,   0.5f,-0.5f, 0.5f,  0, 0, 1,  1,0,   0.5f, 0.5f, 0.5f,  0, 0, 1,  1,1,
    -0.5f,-0.5f, 0.5f,  0, 0, 1,  0,0,   0.5f, 0.5f, 0.5f,  0, 0, 1,  1,1,  -0.5f, 0.5f, 0.5f,  0, 0, 1,  0,1,
    // -Z
     0.5f,-0.5f,-0.5f,  0, 0,-1,  0,0,  -0.5f,-0.5f,-0.5f,  0, 0,-1,  1,0,  -0.5f, 0.5f,-0.5f,  0, 0,-1,  1,1,
     0.5f,-0.5f,-0.5f,  0, 0,-1,  0,0,  -0.5f, 0.5f,-0.5f,  0, 0,-1,  1,1,   0.5f, 0.5f,-0.5f,  0, 0,-1,  0,1,
    // +X
     0.5f,-0.5f, 0.5f,  1, 0, 0,  0,0,   0.5f,-0.5f,-0.5f,  1, 0, 0,  1,0,   0.5f, 0.5f,-0.5f,  1, 0, 0,  1,1,
     0.5f,-0.5f, 0.5f,  1, 0, 0,  0,0,   0.5f, 0.5f,-0.5f,  1, 0, 0,  1,1,   0.5f, 0.5f, 0.5f,  1, 0, 0,  0,1,
    // -X
    -0.5f,-0.5f,-0.5f, -1, 0, 0,  0,0,  -0.5f,-0.5f, 0.5f, -1, 0, 0,  1,0,  -0.5f, 0.5f, 0.5f, -1, 0, 0,  1,1,
    -0.5f,-0.5f,-0.5f, -1, 0, 0,  0,0,  -0.5f, 0.5f, 0.5f, -1, 0, 0,  1,1,  -0.5f, 0.5f,-0.5f, -1, 0, 0,  0,1,
    // +Y
    -0.5f, 0.5f, 0.5f,  0, 1, 0,  0,0,   0.5f, 0.5f, 0.5f,  0, 1, 0,  1,0,   0.5f, 0.5f,-0.5f,  0, 1, 0,  1,1,
    -0.5f, 0.5f, 0.5f,  0, 1, 0,  0,0,   0.5f, 0.5f,-0.5f,  0, 1, 0,  1,1,  -0.5f, 0.5f,-0.5f,  0, 1, 0,  0,1,
    // -Y
    -0.5f,-0.5f,-0.5f,  0,-1, 0,  0,0,   0.5f,-0.5f,-0.5f,  0,-1, 0,  1,0,   0.5f,-0.5f, 0.5f,  0,-1, 0,  1,1,
    -0.5f,-0.5f,-0.5f,  0,-1, 0,  0,0,   0.5f,-0.5f, 0.5f,  0,-1, 0,  1,1,  -0.5f,-0.5f, 0.5f,  0,-1, 0,  0,1,
};

GLuint CompileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOGE("Shader compile error: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint LinkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        LOGE("Program link error: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

void DestroyGpuMesh(GpuMesh& m) {
    if (m.ebo) { glDeleteBuffers(1, &m.ebo); m.ebo = 0; }
    if (m.vbo) { glDeleteBuffers(1, &m.vbo); m.vbo = 0; }
    if (m.vao) { glDeleteVertexArrays(1, &m.vao); m.vao = 0; }
    m.indexCount = 0;
}

GpuMesh LoadPiMesh(AAssetManager* am, int meshIdx) {
    GpuMesh out{};
    char path[64]{};
    std::snprintf(path, sizeof(path), "meshes/m%d.pimesh", meshIdx);
    AAsset* a = AAssetManager_open(am, path, AASSET_MODE_BUFFER);
    if (!a) return out;

    const off_t total = AAsset_getLength(a);
    if (total < 8) { AAsset_close(a); return out; }
    std::vector<uint8_t> buf(static_cast<size_t>(total));
    AAsset_read(a, buf.data(), buf.size());
    AAsset_close(a);

    uint32_t vc = 0, ic = 0;
    std::memcpy(&vc, buf.data(), 4);
    std::memcpy(&ic, buf.data() + 4, 4);
    const size_t vertsBytes = static_cast<size_t>(vc) * 8 * sizeof(float);
    const size_t idxBytes = static_cast<size_t>(ic) * sizeof(uint32_t);
    if (8 + vertsBytes + idxBytes > buf.size() || vc == 0 || ic == 0) return out;

    glGenVertexArrays(1, &out.vao);
    glBindVertexArray(out.vao);

    glGenBuffers(1, &out.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, out.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertsBytes), buf.data() + 8, GL_STATIC_DRAW);

    glGenBuffers(1, &out.ebo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, out.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idxBytes), buf.data() + 8 + vertsBytes, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), reinterpret_cast<void*>(6 * sizeof(float)));

    glBindVertexArray(0);
    out.indexCount = static_cast<GLsizei>(ic);
    return out;
}

GLuint LoadPiTex(AAssetManager* am, int texIdx) {
    char path[64]{};
    std::snprintf(path, sizeof(path), "textures/t%d.pitex", texIdx);
    AAsset* a = AAssetManager_open(am, path, AASSET_MODE_BUFFER);
    if (!a) return 0;

    const off_t total = AAsset_getLength(a);
    if (total < 8) { AAsset_close(a); return 0; }
    std::vector<uint8_t> buf(static_cast<size_t>(total));
    AAsset_read(a, buf.data(), buf.size());
    AAsset_close(a);

    uint32_t w = 0, h = 0;
    std::memcpy(&w, buf.data(), 4);
    std::memcpy(&h, buf.data() + 4, 4);
    const size_t pxBytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    if (w == 0 || h == 0 || 8 + pxBytes > buf.size()) return 0;

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, GL_RGBA, GL_UNSIGNED_BYTE, buf.data() + 8);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

bool InitGlResources(AndroidAppState& state) {
    state.shadowProg = LinkProgram(kShadowVert, kShadowFrag);
    state.skyProg = LinkProgram(kSkyVert, kSkyFrag);
    state.pbrProg = LinkProgram(kPbrVert, kPbrFrag);
    if (!state.shadowProg || !state.skyProg || !state.pbrProg) return false;

    state.shLocMvp = glGetUniformLocation(state.shadowProg, "uLightMvp");

    state.skyLocInvVp = glGetUniformLocation(state.skyProg, "uInvVp");
    state.skyLocSunDir = glGetUniformLocation(state.skyProg, "uSunDir");
    state.skyLocSunColor = glGetUniformLocation(state.skyProg, "uSunColor");
    state.skyLocBgColor = glGetUniformLocation(state.skyProg, "uBgColor");
    state.skyLocParams = glGetUniformLocation(state.skyProg, "uSkyParams");
    state.skyLocTimeExpAces = glGetUniformLocation(state.skyProg, "uTimeExpAces");
    glGenVertexArrays(1, &state.skyVao);

    state.pbrLocMvp = glGetUniformLocation(state.pbrProg, "uMvp");
    state.pbrLocModel = glGetUniformLocation(state.pbrProg, "uModel");
    state.pbrLocLightVp = glGetUniformLocation(state.pbrProg, "uLightVp");
    state.pbrLocCamPos = glGetUniformLocation(state.pbrProg, "uCamPos");
    state.pbrLocBaseColor = glGetUniformLocation(state.pbrProg, "uBaseColor");
    state.pbrLocMatParams = glGetUniformLocation(state.pbrProg, "uMatParams");
    state.pbrLocEmissive = glGetUniformLocation(state.pbrProg, "uEmissive");
    state.pbrLocSunDir = glGetUniformLocation(state.pbrProg, "uSunDir");
    state.pbrLocSunColor = glGetUniformLocation(state.pbrProg, "uSunColor");
    state.pbrLocLightParams = glGetUniformLocation(state.pbrProg, "uLightParams");
    state.pbrLocPostParams = glGetUniformLocation(state.pbrProg, "uPostParams");
    state.pbrLocBgColor = glGetUniformLocation(state.pbrProg, "uBgColor");
    state.pbrLocPtPos = glGetUniformLocation(state.pbrProg, "uPtPos");
    state.pbrLocPtCol = glGetUniformLocation(state.pbrProg, "uPtCol");
    state.pbrLocAlbedoTex = glGetUniformLocation(state.pbrProg, "uAlbedoTex");
    state.pbrLocShadowMap = glGetUniformLocation(state.pbrProg, "uShadowMap");

    // 1x1 white fallback texture
    const uint8_t white[4]{255, 255, 255, 255};
    glGenTextures(1, &state.whiteTex);
    glBindTexture(GL_TEXTURE_2D, state.whiteTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    // Shadow map FBO (2048x2048)
    glGenFramebuffers(1, &state.shadowFbo);
    glGenTextures(1, &state.shadowTex);
    glBindTexture(GL_TEXTURE_2D, state.shadowTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowSize, kShadowSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    if (glGetError() != GL_NO_ERROR) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, kShadowSize, kShadowSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, nullptr);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, state.shadowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, state.shadowTex, 0);
    glDrawBuffers(0, nullptr);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Fallback cube VAO
    glGenVertexArrays(1, &state.fallbackCube.vao);
    glBindVertexArray(state.fallbackCube.vao);
    glGenBuffers(1, &state.fallbackCube.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, state.fallbackCube.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kCubeVerts), kCubeVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), reinterpret_cast<void*>(6 * sizeof(float)));
    glBindVertexArray(0);

    // Upload baked .pimesh and .pitex referenced by scene entities
    if (state.app && state.app->activity && state.app->activity->assetManager) {
        AAssetManager* am = state.app->activity->assetManager;
        for (const auto& e : state.entities) {
            if (e.meshIdx >= 0 && state.meshes.find(e.meshIdx) == state.meshes.end()) {
                GpuMesh gm = LoadPiMesh(am, e.meshIdx);
                if (gm.vao && gm.indexCount > 0) state.meshes.emplace(e.meshIdx, gm);
            }
            if (e.texIdx >= 0 && state.textures.find(e.texIdx) == state.textures.end()) {
                GLuint tx = LoadPiTex(am, e.texIdx);
                if (tx) state.textures.emplace(e.texIdx, tx);
            }
        }
        LOGI("Uploaded %zu meshes and %zu textures to GLES3.", state.meshes.size(), state.textures.size());
    }

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    return true;
}

void TermGlResources(AndroidAppState& state) {
    for (auto& [_, m] : state.meshes) DestroyGpuMesh(m);
    state.meshes.clear();
    for (auto& [_, t] : state.textures) if (t) glDeleteTextures(1, &t);
    state.textures.clear();
    DestroyGpuMesh(state.fallbackCube);
    if (state.whiteTex) { glDeleteTextures(1, &state.whiteTex); state.whiteTex = 0; }
    if (state.shadowTex) { glDeleteTextures(1, &state.shadowTex); state.shadowTex = 0; }
    if (state.shadowFbo) { glDeleteFramebuffers(1, &state.shadowFbo); state.shadowFbo = 0; }
    if (state.skyVao) { glDeleteVertexArrays(1, &state.skyVao); state.skyVao = 0; }
    if (state.shadowProg) { glDeleteProgram(state.shadowProg); state.shadowProg = 0; }
    if (state.skyProg) { glDeleteProgram(state.skyProg); state.skyProg = 0; }
    if (state.pbrProg) { glDeleteProgram(state.pbrProg); state.pbrProg = 0; }
}

bool CheckGamePak(AndroidAppState& state) {
    if (state.pakChecked || !state.app || !state.app->activity) return state.pakChecked;
    AAssetManager* am = state.app->activity->assetManager;
    AAsset* asset = AAssetManager_open(am, "game.pak", AASSET_MODE_UNKNOWN);
    if (!asset) {
        LOGI("assets/game.pak not found inside APK.");
        return false;
    }
    const off_t total = AAsset_getLength(asset);
    AAsset_close(asset);
    state.pakChecked = true;
    LOGI("Verified assets/game.pak (%lld bytes) — skipping blocking startup copy.", static_cast<long long>(total));
    return true;
}

void LoadFallbackScene(AndroidAppState& state) {
    state.entities.clear();
    state.pointLights.clear();
    state.entities.push_back({{0.0f, -0.25f, 0.0f}, {0.0f, 0.0f, 0.0f}, {20.0f, 0.5f, 20.0f}, {0.26f, 0.29f, 0.34f}, 0.72f, 0.05f, {0,0,0}, -1, -1});
    state.entities.push_back({{0.0f, 1.0f, 0.0f}, {0.0f, 25.0f, 0.0f}, {1.6f, 1.6f, 1.6f}, {0.22f, 0.46f, 0.84f}, 0.28f, 0.65f, {0,0,0}, -1, -1});
    state.camTarget = {0.0f, 0.8f, 0.0f};
    state.camYaw = 0.65f;
    state.camPitch = 0.38f;
    state.camDistance = 8.5f;
    state.usingFallbackScene = true;
}

void LoadStartupScene(AndroidAppState& state) {
    if (state.sceneLoaded || !state.app || !state.app->activity) return;
    state.sceneLoaded = true;
    state.entities.clear();
    state.pointLights.clear();
    state.usingFallbackScene = false;

    AAssetManager* am = state.app->activity->assetManager;
    AAsset* asset = AAssetManager_open(am, "startup_scene.txt", AASSET_MODE_BUFFER);
    if (!asset) {
        LoadFallbackScene(state);
        return;
    }
    const off_t len = AAsset_getLength(asset);
    std::string text;
    if (len > 0) {
        text.resize(static_cast<size_t>(len));
        AAsset_read(asset, text.data(), static_cast<size_t>(len));
    }
    AAsset_close(asset);

    bool hasCamera = false;
    Vec3 camEye{}, camTarget{};
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty()) continue;
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "S") {
            int sh = 1, ac = 1, sk = 1, cl = 1;
            auto& L = state.lighting;
            ls >> L.sunAzimuthDeg >> L.sunElevationDeg
               >> L.sunColor.x >> L.sunColor.y >> L.sunColor.z
               >> L.sunIntensity >> L.ambientIntensity
               >> L.backgroundColor.x >> L.backgroundColor.y >> L.backgroundColor.z
               >> L.exposure >> L.fogDensity
               >> sh >> L.shadowStrength >> ac >> sk >> cl >> L.cloudCoverage >> L.cloudDensity;
            L.shadowsEnabled = (sh != 0);
            L.acesEnabled = (ac != 0);
            L.skyEnabled = (sk != 0);
            L.cloudsEnabled = (cl != 0);
        } else if (tag == "C" && !hasCamera) {
            if (ls >> camEye.x >> camEye.y >> camEye.z >> camTarget.x >> camTarget.y >> camTarget.z) {
                float fov = 60.0f;
                if (ls >> fov) state.camFovDeg = fov;
                hasCamera = true;
            }
        } else if (tag == "L" && state.pointLights.size() < kMaxPointLights) {
            PointLight pl{};
            if (ls >> pl.pos.x >> pl.pos.y >> pl.pos.z >> pl.color.x >> pl.color.y >> pl.color.z >> pl.intensity >> pl.range) {
                state.pointLights.push_back(pl);
            }
        } else if (tag == "E") {
            SceneEntity e{};
            if (ls >> e.pos.x >> e.pos.y >> e.pos.z
                   >> e.rotDeg.x >> e.rotDeg.y >> e.rotDeg.z
                   >> e.scale.x >> e.scale.y >> e.scale.z
                   >> e.color.x >> e.color.y >> e.color.z) {
                ls >> e.roughness >> e.metallic >> e.emissive.x >> e.emissive.y >> e.emissive.z >> e.meshIdx >> e.texIdx;
                state.entities.push_back(e);
            }
        }
    }

    if (state.entities.empty()) {
        LoadFallbackScene(state);
        return;
    }

    if (hasCamera) {
        state.camTarget = camTarget;
        const Vec3 off = Sub(camEye, camTarget);
        const float dist = std::sqrt(Dot(off, off));
        if (dist > 0.2f) {
            state.camDistance = dist;
            state.camYaw = std::atan2(off.x, off.z);
            state.camPitch = std::clamp(std::asin(std::clamp(off.y / dist, -0.99f, 0.99f)), -1.2f, 1.2f);
        }
    }
    LOGI("Loaded startup_scene.txt (%zu entities, %zu lights, cam=%d)", state.entities.size(), state.pointLights.size(), hasCamera ? 1 : 0);
}

bool InitEgl(AndroidAppState& state) {
    if (!state.app || !state.app->window) return false;
    state.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (state.display == EGL_NO_DISPLAY || !eglInitialize(state.display, nullptr, nullptr)) {
        LOGE("EGL init failed.");
        return false;
    }

    const EGLint a24[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE};
    const EGLint a16[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 16, EGL_NONE};
    const EGLint aEs2[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 16, EGL_NONE};

    EGLConfig config{};
    EGLint num = 0;
    if ((!eglChooseConfig(state.display, a24, &config, 1, &num) || num <= 0) &&
        (!eglChooseConfig(state.display, a16, &config, 1, &num) || num <= 0) &&
        (!eglChooseConfig(state.display, aEs2, &config, 1, &num) || num <= 0)) {
        LOGE("eglChooseConfig failed.");
        return false;
    }

    EGLint fmt = 0;
    if (eglGetConfigAttrib(state.display, config, EGL_NATIVE_VISUAL_ID, &fmt)) {
        ANativeWindow_setBuffersGeometry(state.app->window, 0, 0, fmt);
    }

    state.surface = eglCreateWindowSurface(state.display, config, state.app->window, nullptr);
    if (state.surface == EGL_NO_SURFACE) return false;

    const EGLint c3[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint c2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    state.context = eglCreateContext(state.display, config, EGL_NO_CONTEXT, c3);
    if (state.context == EGL_NO_CONTEXT) state.context = eglCreateContext(state.display, config, EGL_NO_CONTEXT, c2);
    if (state.context == EGL_NO_CONTEXT || eglMakeCurrent(state.display, state.surface, state.surface, state.context) == EGL_FALSE) {
        if (state.context != EGL_NO_CONTEXT) eglDestroyContext(state.display, state.context);
        eglDestroySurface(state.display, state.surface);
        state.context = EGL_NO_CONTEXT;
        state.surface = EGL_NO_SURFACE;
        return false;
    }

    eglQuerySurface(state.display, state.surface, EGL_WIDTH, &state.width);
    eglQuerySurface(state.display, state.surface, EGL_HEIGHT, &state.height);
    glViewport(0, 0, std::max(1, state.width), std::max(1, state.height));
    LOGI("EGL/GLES3 ready (%dx%d): %s", state.width, state.height, glGetString(GL_RENDERER));
    return InitGlResources(state);
}

void TermEgl(AndroidAppState& state) {
    if (state.display != EGL_NO_DISPLAY) {
        if (state.context != EGL_NO_CONTEXT && state.surface != EGL_NO_SURFACE) {
            eglMakeCurrent(state.display, state.surface, state.surface, state.context);
            TermGlResources(state);
        }
        eglMakeCurrent(state.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (state.context != EGL_NO_CONTEXT) eglDestroyContext(state.display, state.context);
        if (state.surface != EGL_NO_SURFACE) eglDestroySurface(state.display, state.surface);
        eglTerminate(state.display);
    }
    state.display = EGL_NO_DISPLAY;
    state.context = EGL_NO_CONTEXT;
    state.surface = EGL_NO_SURFACE;
    state.animating = false;
}

void DrawEntityGeometry(const AndroidAppState& state, const SceneEntity& e) {
    auto it = state.meshes.find(e.meshIdx);
    if (it != state.meshes.end() && it->second.vao && it->second.indexCount > 0) {
        glBindVertexArray(it->second.vao);
        glDrawElements(GL_TRIANGLES, it->second.indexCount, GL_UNSIGNED_INT, nullptr);
    } else {
        glBindVertexArray(state.fallbackCube.vao);
        glDrawArrays(GL_TRIANGLES, 0, 36);
    }
}

void RenderFrame(AndroidAppState& state) {
    if (state.display == EGL_NO_DISPLAY || state.surface == EGL_NO_SURFACE || !state.pbrProg) return;
    state.timeSec += 0.016f;

    const SceneLighting& L = state.lighting;
    const float az = L.sunAzimuthDeg * kDeg2Rad;
    const float el = L.sunElevationDeg * kDeg2Rad;
    const Vec3 sunDir = Normalize({std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)});

    // Camera matrices
    const float aspect = static_cast<float>(std::max(1, state.width)) / static_cast<float>(std::max(1, state.height));
    const Mat4 proj = Perspective(state.camFovDeg, aspect, 0.1f, 500.0f);
    const float cosP = std::cos(state.camPitch);
    const Vec3 eye{
        state.camTarget.x + state.camDistance * cosP * std::sin(state.camYaw),
        state.camTarget.y + state.camDistance * std::sin(state.camPitch),
        state.camTarget.z + state.camDistance * cosP * std::cos(state.camYaw)
    };
    const Mat4 view = LookAt(eye, state.camTarget, {0.0f, 1.0f, 0.0f});
    const Mat4 vp = Mul(proj, view);
    Mat4 invVp = Identity();
    InvertMat4(vp, invVp);

    // Light view-projection for shadow map
    const float orthoHalf = std::max(18.0f, state.camDistance * 2.2f);
    const Mat4 lightProj = Ortho(-orthoHalf, orthoHalf, -orthoHalf, orthoHalf, 0.5f, 140.0f);
    const Vec3 lightEye = Add(state.camTarget, MulS(sunDir, 55.0f));
    const Mat4 lightView = LookAt(lightEye, state.camTarget, {0.0f, 1.0f, 0.0f});
    const Mat4 lightVp = Mul(lightProj, lightView);

    // ---------- Pass 1: 2048x2048 Directional Shadow Map ----------
    if (L.shadowsEnabled && state.shadowFbo && state.shadowProg) {
        glBindFramebuffer(GL_FRAMEBUFFER, state.shadowFbo);
        glViewport(0, 0, kShadowSize, kShadowSize);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.0f, 4.0f);
        glUseProgram(state.shadowProg);
        for (size_t i = 0; i < state.entities.size(); ++i) {
            const SceneEntity& e = state.entities[i];
            Vec3 rot = e.rotDeg;
            if (state.usingFallbackScene && i == 1) rot.y = state.timeSec * 32.0f;
            const Mat4 model = BuildModelMatrix(e.pos, rot, e.scale);
            const Mat4 lmvp = Mul(lightVp, model);
            glUniformMatrix4fv(state.shLocMvp, 1, GL_FALSE, lmvp.m);
            DrawEntityGeometry(state, e);
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    // ---------- Main Viewport ----------
    glViewport(0, 0, std::max(1, state.width), std::max(1, state.height));
    glClearColor(L.backgroundColor.x, L.backgroundColor.y, L.backgroundColor.z, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // ---------- Pass 2: Procedural Sky + Sun + FBM Clouds ----------
    if (state.skyProg && state.skyVao) {
        glDepthMask(GL_FALSE);
        glDisable(GL_DEPTH_TEST);
        glUseProgram(state.skyProg);
        glUniformMatrix4fv(state.skyLocInvVp, 1, GL_FALSE, invVp.m);
        glUniform3f(state.skyLocSunDir, sunDir.x, sunDir.y, sunDir.z);
        glUniform3f(state.skyLocSunColor, L.sunColor.x, L.sunColor.y, L.sunColor.z);
        glUniform3f(state.skyLocBgColor, L.backgroundColor.x, L.backgroundColor.y, L.backgroundColor.z);
        glUniform4f(state.skyLocParams, L.skyEnabled ? 1.0f : 0.0f, L.cloudsEnabled ? 1.0f : 0.0f, L.cloudCoverage, L.cloudDensity);
        glUniform3f(state.skyLocTimeExpAces, state.timeSec, L.exposure, L.acesEnabled ? 1.0f : 0.0f);
        glBindVertexArray(state.skyVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
    }

    // ---------- Pass 3: Cook-Torrance GGX PBR ----------
    glUseProgram(state.pbrProg);
    glUniformMatrix4fv(state.pbrLocLightVp, 1, GL_FALSE, lightVp.m);
    glUniform3f(state.pbrLocCamPos, eye.x, eye.y, eye.z);
    glUniform3f(state.pbrLocSunDir, sunDir.x, sunDir.y, sunDir.z);
    glUniform3f(state.pbrLocSunColor, L.sunColor.x, L.sunColor.y, L.sunColor.z);
    glUniform4f(state.pbrLocLightParams, L.sunIntensity, L.ambientIntensity, L.shadowsEnabled ? 1.0f : 0.0f, L.shadowStrength);
    glUniform4f(state.pbrLocPostParams, L.exposure, L.fogDensity, L.acesEnabled ? 1.0f : 0.0f, static_cast<float>(state.pointLights.size()));
    glUniform3f(state.pbrLocBgColor, L.backgroundColor.x, L.backgroundColor.y, L.backgroundColor.z);

    float ptPos[kMaxPointLights * 4]{};
    float ptCol[kMaxPointLights * 4]{};
    for (size_t i = 0; i < state.pointLights.size() && i < kMaxPointLights; ++i) {
        const auto& pl = state.pointLights[i];
        ptPos[i * 4 + 0] = pl.pos.x; ptPos[i * 4 + 1] = pl.pos.y; ptPos[i * 4 + 2] = pl.pos.z; ptPos[i * 4 + 3] = pl.range;
        ptCol[i * 4 + 0] = pl.color.x; ptCol[i * 4 + 1] = pl.color.y; ptCol[i * 4 + 2] = pl.color.z; ptCol[i * 4 + 3] = pl.intensity;
    }
    glUniform4fv(state.pbrLocPtPos, kMaxPointLights, ptPos);
    glUniform4fv(state.pbrLocPtCol, kMaxPointLights, ptCol);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, state.shadowTex);
    glUniform1i(state.pbrLocShadowMap, 1);

    glActiveTexture(GL_TEXTURE0);
    glUniform1i(state.pbrLocAlbedoTex, 0);

    for (size_t i = 0; i < state.entities.size(); ++i) {
        const SceneEntity& e = state.entities[i];
        Vec3 rot = e.rotDeg;
        if (state.usingFallbackScene && i == 1) rot.y = state.timeSec * 32.0f;
        const Mat4 model = BuildModelMatrix(e.pos, rot, e.scale);
        const Mat4 mvp = Mul(vp, model);
        glUniformMatrix4fv(state.pbrLocMvp, 1, GL_FALSE, mvp.m);
        glUniformMatrix4fv(state.pbrLocModel, 1, GL_FALSE, model.m);
        glUniform3f(state.pbrLocBaseColor, e.color.x, e.color.y, e.color.z);
        glUniform3f(state.pbrLocEmissive, e.emissive.x, e.emissive.y, e.emissive.z);

        auto tIt = state.textures.find(e.texIdx);
        const bool hasTex = (tIt != state.textures.end() && tIt->second != 0);
        glBindTexture(GL_TEXTURE_2D, hasTex ? tIt->second : state.whiteTex);
        glUniform3f(state.pbrLocMatParams, e.roughness, e.metallic, hasTex ? 1.0f : 0.0f);

        DrawEntityGeometry(state, e);
    }

    glBindVertexArray(0);
    eglSwapBuffers(state.display, state.surface);
}

void HandleAppCmd(android_app* app, int32_t cmd) {
    auto* state = static_cast<AndroidAppState*>(app->userData);
    if (!state) return;
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        if (app->window) {
            CheckGamePak(*state);
            LoadStartupScene(*state);
            if (InitEgl(*state)) {
                state->animating = true;
                RenderFrame(*state);
            }
        }
        break;
    case APP_CMD_TERM_WINDOW:
        TermEgl(*state);
        break;
    case APP_CMD_GAINED_FOCUS:
        if (state->display != EGL_NO_DISPLAY) state->animating = true;
        break;
    case APP_CMD_LOST_FOCUS:
        if (state->display == EGL_NO_DISPLAY) state->animating = false;
        break;
    case APP_CMD_WINDOW_RESIZED:
        if (state->display != EGL_NO_DISPLAY && state->surface != EGL_NO_SURFACE) {
            eglQuerySurface(state->display, state->surface, EGL_WIDTH, &state->width);
            eglQuerySurface(state->display, state->surface, EGL_HEIGHT, &state->height);
            glViewport(0, 0, std::max(1, state->width), std::max(1, state->height));
        }
        break;
    default:
        break;
    }
}

int32_t HandleInputEvent(android_app* app, AInputEvent* event) {
    auto* state = static_cast<AndroidAppState*>(app->userData);
    if (!state || AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return 0;

    const int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
    const size_t ptrCount = AMotionEvent_getPointerCount(event);

    if (ptrCount >= 2) {
        const float dx = AMotionEvent_getX(event, 1) - AMotionEvent_getX(event, 0);
        const float dy = AMotionEvent_getY(event, 1) - AMotionEvent_getY(event, 0);
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (action == AMOTION_EVENT_ACTION_POINTER_DOWN || !state->pinching) {
            state->pinching = true;
            state->dragging = false;
            state->lastPinchDist = dist;
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            const float delta = dist - state->lastPinchDist;
            state->lastPinchDist = dist;
            state->camDistance = std::clamp(state->camDistance - delta * 0.025f, 1.5f, 80.0f);
        }
        return 1;
    }

    state->pinching = false;
    const float x = AMotionEvent_getX(event, 0);
    const float y = AMotionEvent_getY(event, 0);
    if (action == AMOTION_EVENT_ACTION_DOWN) {
        state->dragging = true;
        state->lastTouchX = x;
        state->lastTouchY = y;
        return 1;
    }
    if (action == AMOTION_EVENT_ACTION_MOVE && state->dragging) {
        const float dx = x - state->lastTouchX;
        const float dy = y - state->lastTouchY;
        state->lastTouchX = x;
        state->lastTouchY = y;
        state->camYaw -= dx * 0.006f;
        state->camPitch = std::clamp(state->camPitch + dy * 0.005f, -1.2f, 1.2f);
        return 1;
    }
    if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
        state->dragging = false;
        return 1;
    }
    return 0;
}

} // namespace

extern "C" void android_main(struct android_app* app) {
    AndroidAppState state{};
    state.app = app;
    app->userData = &state;
    app->onAppCmd = HandleAppCmd;
    app->onInputEvent = HandleInputEvent;

    while (true) {
        int events = 0;
        android_poll_source* source = nullptr;
        while (ALooper_pollOnce(state.animating ? 0 : -1, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested) {
                TermEgl(state);
                return;
            }
        }
        if (state.animating && state.display != EGL_NO_DISPLAY) {
            RenderFrame(state);
        }
    }
}
