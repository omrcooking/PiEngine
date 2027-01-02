#include "Core/OpenGLRenderer.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Logger.hpp"
#include "Core/Mesh.hpp"
#include "Core/ModelLoader.hpp"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>
#include <DirectXMath.h>

#ifdef LoadImage
#undef LoadImage
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Pi {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr uint32_t kMaxLocalLights = 8;

// Minimal GL / WGL constants (zero external loader dependency)
using GLchar = char;
using GLsizeiptr = ptrdiff_t;

#ifndef WGL_DRAW_TO_WINDOW_ARB
#define WGL_DRAW_TO_WINDOW_ARB              0x2001
#define WGL_SUPPORT_OPENGL_ARB              0x2010
#define WGL_DOUBLE_BUFFER_ARB               0x2011
#define WGL_PIXEL_TYPE_ARB                  0x2013
#define WGL_TYPE_RGBA_ARB                   0x202B
#define WGL_COLOR_BITS_ARB                  0x2014
#define WGL_DEPTH_BITS_ARB                  0x2022
#define WGL_STENCIL_BITS_ARB                0x2023
#define WGL_CONTEXT_MAJOR_VERSION_ARB       0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB       0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB        0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB    0x00000001
#endif

#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER                     0x8892
#define GL_ELEMENT_ARRAY_BUFFER             0x8893
#define GL_STATIC_DRAW                      0x88E4
#define GL_DYNAMIC_DRAW                     0x88E8
#define GL_FRAGMENT_SHADER                  0x8B30
#define GL_VERTEX_SHADER                    0x8B31
#define GL_COMPILE_STATUS                   0x8B81
#define GL_LINK_STATUS                      0x8B82
#define GL_TEXTURE0                         0x84C0
#define GL_TEXTURE1                         0x84C1
#define GL_CLAMP_TO_EDGE                    0x812F
#define GL_CLAMP_TO_BORDER                  0x812D
#define GL_LOWER_LEFT                       0x8CA1
#define GL_ZERO_TO_ONE                      0x935F
#define GL_FRAMEBUFFER                      0x8D40
#define GL_DEPTH_ATTACHMENT                 0x8D00
#define GL_DEPTH_COMPONENT24                0x81A6
#define GL_FRAMEBUFFER_COMPLETE             0x8CD5
#define GL_TEXTURE_BORDER_COLOR             0x1004
#endif
constexpr int kGlShadowSize = 2048;

typedef HGLRC(WINAPI* PFNWGLCREATECONTEXTATTRIBSARBPROC)(HDC, HGLRC, const int*);
typedef BOOL(WINAPI* PFNWGLCHOOSEPIXELFORMATARBPROC)(HDC, const int*, const FLOAT*, UINT, int*, UINT*);
typedef BOOL(WINAPI* PFNWGLSWAPINTERVALEXTPROC)(int);

struct GlProcs {
    void (APIENTRY* GenBuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteBuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindBuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY* BufferData)(GLenum, GLsizeiptr, const void*, GLenum) = nullptr;
    void (APIENTRY* BufferSubData)(GLenum, GLsizeiptr, GLsizeiptr, const void*) = nullptr;
    void (APIENTRY* GenVertexArrays)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindVertexArray)(GLuint) = nullptr;
    void (APIENTRY* EnableVertexAttribArray)(GLuint) = nullptr;
    void (APIENTRY* VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*) = nullptr;
    GLuint (APIENTRY* CreateShader)(GLenum) = nullptr;
    void (APIENTRY* DeleteShader)(GLuint) = nullptr;
    void (APIENTRY* ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
    void (APIENTRY* CompileShader)(GLuint) = nullptr;
    void (APIENTRY* GetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    void (APIENTRY* GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    GLuint (APIENTRY* CreateProgram)(void) = nullptr;
    void (APIENTRY* DeleteProgram)(GLuint) = nullptr;
    void (APIENTRY* AttachShader)(GLuint, GLuint) = nullptr;
    void (APIENTRY* LinkProgram)(GLuint) = nullptr;
    void (APIENTRY* GetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (APIENTRY* GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void (APIENTRY* UseProgram)(GLuint) = nullptr;
    GLint (APIENTRY* GetUniformLocation)(GLuint, const GLchar*) = nullptr;
    void (APIENTRY* Uniform1i)(GLint, GLint) = nullptr;
    void (APIENTRY* Uniform1f)(GLint, GLfloat) = nullptr;
    void (APIENTRY* Uniform3fv)(GLint, GLsizei, const GLfloat*) = nullptr;
    void (APIENTRY* Uniform4fv)(GLint, GLsizei, const GLfloat*) = nullptr;
    void (APIENTRY* UniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*) = nullptr;
    void (APIENTRY* ActiveTexture)(GLenum) = nullptr;
    void (APIENTRY* ClipControl)(GLenum, GLenum) = nullptr;
    void (APIENTRY* GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindFramebuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY* FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum (APIENTRY* CheckFramebufferStatus)(GLenum) = nullptr;

    template <typename T>
    static void Load(T& fn, const char* name) {
        PROC p = wglGetProcAddress(name);
        if (!p || p == reinterpret_cast<PROC>(1) || p == reinterpret_cast<PROC>(2) || p == reinterpret_cast<PROC>(-1)) {
            fn = nullptr;
            return;
        }
        fn = reinterpret_cast<T>(p);
    }

    bool LoadAll() {
        Load(GenBuffers, "glGenBuffers");
        Load(DeleteBuffers, "glDeleteBuffers");
        Load(BindBuffer, "glBindBuffer");
        Load(BufferData, "glBufferData");
        Load(BufferSubData, "glBufferSubData");
        Load(GenVertexArrays, "glGenVertexArrays");
        Load(DeleteVertexArrays, "glDeleteVertexArrays");
        Load(BindVertexArray, "glBindVertexArray");
        Load(EnableVertexAttribArray, "glEnableVertexAttribArray");
        Load(VertexAttribPointer, "glVertexAttribPointer");
        Load(CreateShader, "glCreateShader");
        Load(DeleteShader, "glDeleteShader");
        Load(ShaderSource, "glShaderSource");
        Load(CompileShader, "glCompileShader");
        Load(GetShaderiv, "glGetShaderiv");
        Load(GetShaderInfoLog, "glGetShaderInfoLog");
        Load(CreateProgram, "glCreateProgram");
        Load(DeleteProgram, "glDeleteProgram");
        Load(AttachShader, "glAttachShader");
        Load(LinkProgram, "glLinkProgram");
        Load(GetProgramiv, "glGetProgramiv");
        Load(GetProgramInfoLog, "glGetProgramInfoLog");
        Load(UseProgram, "glUseProgram");
        Load(GetUniformLocation, "glGetUniformLocation");
        Load(Uniform1i, "glUniform1i");
        Load(Uniform1f, "glUniform1f");
        Load(Uniform3fv, "glUniform3fv");
        Load(Uniform4fv, "glUniform4fv");
        Load(UniformMatrix4fv, "glUniformMatrix4fv");
        Load(ActiveTexture, "glActiveTexture");
        Load(ClipControl, "glClipControl");
        Load(GenFramebuffers, "glGenFramebuffers");
        Load(DeleteFramebuffers, "glDeleteFramebuffers");
        Load(BindFramebuffer, "glBindFramebuffer");
        Load(FramebufferTexture2D, "glFramebufferTexture2D");
        Load(CheckFramebufferStatus, "glCheckFramebufferStatus");
        return GenBuffers && GenVertexArrays && CreateShader && CreateProgram && UseProgram && GetUniformLocation;
    }
};

const char* kGlSkyVert = R"(#version 330 core
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID == 2) ? 3.0 : -1.0, (gl_VertexID == 1) ? 3.0 : -1.0);
    gl_Position = vec4(p, 0.9999, 1.0);
    vUv = p;
}
)";

const char* kGlSkyFrag = R"(#version 330 core
in vec2 vUv;
out vec4 outColor;
uniform mat4 uInvViewProj;
uniform vec4 uCamPosTime;
uniform vec4 uSunDirInt;
uniform vec4 uSunColorAmb;
uniform vec4 uCloudParams;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float noise2(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21(i), hash21(i + vec2(1, 0)), f.x),
               mix(hash21(i + vec2(0, 1)), hash21(i + vec2(1, 1)), f.x), f.y);
}
float fbm(vec2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) { v += a * noise2(p); p *= 2.03; a *= 0.5; }
    return v;
}
vec3 ACES(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
void main() {
    vec4 farClip = uInvViewProj * vec4(vUv, 1.0, 1.0);
    vec3 dir = normalize(farClip.xyz / max(farClip.w, 1e-5) - uCamPosTime.xyz);
    vec3 sunDir = normalize(uSunDirInt.xyz);
    float elev = clamp(sunDir.y, -0.3, 1.0);
    float dayT = smoothstep(-0.15, 0.25, elev);
    float h = clamp(dir.y * 1.15, 0.0, 1.0);
    vec3 zenith = mix(vec3(0.015, 0.025, 0.06), vec3(0.14, 0.34, 0.72), dayT);
    vec3 horizon = mix(vec3(0.04, 0.05, 0.09), mix(vec3(0.95, 0.52, 0.28), vec3(0.62, 0.78, 0.96), smoothstep(0.05, 0.45, elev)), dayT);
    vec3 sky = mix(horizon, zenith, pow(h, 0.55));
    if (dir.y < 0.0) sky = mix(horizon * 0.65, vec3(0.08, 0.10, 0.13), clamp(-dir.y * 3.0, 0.0, 1.0));
    float mu = max(dot(dir, sunDir), 0.0);
    sky += uSunColorAmb.rgb * pow(mu, 18.0) * 0.28 * dayT;
    sky += uSunColorAmb.rgb * smoothstep(0.9990, 0.9997, mu) * 5.0 * dayT;
    if (dir.y > 0.02 && uCloudParams.x > 0.01) {
        vec2 uv = dir.xz / (dir.y + 0.16) * 1.35 + vec2(uCamPosTime.w * uCloudParams.z * 0.0025, uCamPosTime.w * 0.004);
        float c = smoothstep(1.0 - uCloudParams.x * 0.9, 1.0 - uCloudParams.x * 0.2 + 0.25, fbm(uv));
        vec3 cCol = mix(vec3(0.28, 0.32, 0.40), vec3(1.0, 0.98, 0.95), 0.45 + 0.55 * dayT) + uSunColorAmb.rgb * pow(mu, 6.0) * 0.35;
        sky = mix(sky, cCol, c * clamp(uCloudParams.y, 0.0, 1.0) * smoothstep(0.02, 0.18, dir.y));
    }
    outColor = vec4(pow(ACES(sky * max(uCloudParams.w, 0.1)), vec3(1.0 / 2.2)), 1.0);
}
)";

const char* kGlShadowVert = R"(#version 330 core
layout(location = 0) in vec3 inPos;
uniform mat4 uLightViewProj;
uniform mat4 uModel;
void main() {
    gl_Position = uLightViewProj * uModel * vec4(inPos, 1.0);
}
)";

const char* kGlShadowFrag = R"(#version 330 core
void main() {}
)";

const char* kGlPbrVert = R"(#version 330 core
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNrm;
layout(location = 2) in vec2 inUv;
uniform mat4 uViewProj;
uniform mat4 uLightViewProj;
uniform mat4 uModel;
out vec3 vWPos;
out vec3 vWNrm;
out vec2 vUv;
out vec4 vShadowPos;
void main() {
    vec4 wp = uModel * vec4(inPos, 1.0);
    vWPos = wp.xyz;
    vWNrm = normalize(mat3(uModel) * inNrm);
    vUv = inUv;
    vShadowPos = uLightViewProj * wp;
    gl_Position = uViewProj * wp;
}
)";

const char* kGlPbrFrag = R"(#version 330 core
in vec3 vWPos;
in vec3 vWNrm;
in vec2 vUv;
in vec4 vShadowPos;
out vec4 outColor;
uniform sampler2D uAlbedoTex;
uniform sampler2D uShadowMap;
uniform int uShadowsEnabled;
uniform vec4 uCamPosTime;
uniform vec4 uSunDirInt;
uniform vec4 uSunColorAmb;
uniform vec4 uBgFog;
uniform vec4 uCloudParams;
uniform int uLightCount;
uniform vec4 uLightPosRange[8];
uniform vec4 uLightColInt[8];
uniform vec4 uBaseColorRough;
uniform vec4 uMetalFlags;
uniform vec4 uEmissive;

float SampleShadowPCF(vec4 sp, float ndl) {
    if (uShadowsEnabled == 0) return 1.0;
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

const float PI = 3.14159265;
float DistributionGGX(vec3 N, vec3 H, float r) {
    float a = r * r, a2 = a * a, ndh = max(dot(N, H), 0.0);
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
vec3 ACES(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
void main() {
    vec3 albedo = pow(max(uBaseColorRough.rgb, vec3(0.0)), vec3(2.2));
    if (uMetalFlags.y > 0.5) albedo *= pow(max(texture(uAlbedoTex, vUv).rgb, vec3(0.0)), vec3(2.2));
    float rough = clamp(uBaseColorRough.a, 0.05, 1.0);
    float metal = clamp(uMetalFlags.x, 0.0, 1.0);
    vec3 N = normalize(vWNrm);
    vec3 V = normalize(uCamPosTime.xyz - vWPos);
    vec3 L = normalize(uSunDirInt.xyz);
    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 color = EvalLight(N, V, L, uSunColorAmb.rgb * uSunDirInt.w, albedo, rough, metal, F0) * SampleShadowPCF(vShadowPos, max(dot(N, L), 0.0));
    for (int i = 0; i < uLightCount; ++i) {
        vec3 toL = uLightPosRange[i].xyz - vWPos;
        float dist = length(toL);
        float rng = max(uLightPosRange[i].w, 0.1);
        if (dist < rng) {
            float att = pow(clamp(1.0 - dist / rng, 0.0, 1.0), 2.0) / max(dist * dist * 0.25 + 1.0, 1.0);
            color += EvalLight(N, V, toL / max(dist, 1e-4), uLightColInt[i].rgb * uLightColInt[i].w * att, albedo, rough, metal, F0);
        }
    }
    vec3 hemi = mix(vec3(0.14, 0.15, 0.18), vec3(0.45, 0.58, 0.78), N.y * 0.5 + 0.5);
    color += albedo * hemi * uSunColorAmb.w * (1.0 - metal * 0.65);
    vec3 R = reflect(-V, N);
    vec3 skySpec = mix(vec3(0.16, 0.17, 0.20), vec3(0.48, 0.64, 0.88), clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
    float sunSpec = pow(clamp(dot(R, L), 0.0, 1.0), mix(64.0, 4.0, rough)) * uSunDirInt.w * 0.35;
    vec3 F_ibl = FresnelSchlick(max(dot(N, V), 0.0), F0);
    color += (skySpec * uSunColorAmb.w + uSunColorAmb.rgb * sunSpec) * F_ibl * (1.0 - rough * 0.85);
    color += uEmissive.rgb * uMetalFlags.w;
    float dCam = length(uCamPosTime.xyz - vWPos);
    color = mix(color, pow(max(uBgFog.rgb, vec3(0.0)), vec3(2.2)), clamp(1.0 - exp(-uBgFog.w * dCam * 0.28), 0.0, 1.0));
    if (uMetalFlags.z > 0.5) color += vec3(0.22, 0.52, 1.0) * pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.6;
    outColor = vec4(pow(ACES(color * max(uCloudParams.w, 0.1)), vec3(1.0 / 2.2)), 1.0);
}
)";

const char* kGlLineVert = R"(#version 330 core
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inCol;
uniform mat4 uViewProj;
out vec3 vCol;
void main() {
    gl_Position = uViewProj * vec4(inPos, 1.0);
    vCol = inCol;
}
)";

const char* kGlLineFrag = R"(#version 330 core
in vec3 vCol;
out vec4 outColor;
void main() { outColor = vec4(vCol, 1.0); }
)";

void StoreMat(DirectX::XMMATRIX m, float out[16]) {
    DirectX::XMFLOAT4X4 tmp{};
    DirectX::XMStoreFloat4x4(&tmp, m);
    std::memcpy(out, &tmp, sizeof(tmp));
}

DirectX::XMMATRIX BuildEntityWorld(const TransformComponent& t) {
    const auto S = DirectX::XMMatrixScaling(t.scale[0], t.scale[1], t.scale[2]);
    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
        t.rotationDeg[0] * kDegToRad, t.rotationDeg[1] * kDegToRad, t.rotationDeg[2] * kDegToRad);
    const auto T = DirectX::XMMatrixTranslation(t.position[0], t.position[1], t.position[2]);
    return S * R * T;
}

void AppendLineBox(std::vector<LineVertex>& out, const std::array<float, 3>& mn, const std::array<float, 3>& mx, const std::array<float, 3>& col) {
    const auto add = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
        out.push_back({{x0, y0, z0}, col});
        out.push_back({{x1, y1, z1}, col});
    };
    add(mn[0], mn[1], mn[2], mx[0], mn[1], mn[2]); add(mx[0], mn[1], mn[2], mx[0], mn[1], mx[2]);
    add(mx[0], mn[1], mx[2], mn[0], mn[1], mx[2]); add(mn[0], mn[1], mx[2], mn[0], mn[1], mn[2]);
    add(mn[0], mx[1], mn[2], mx[0], mx[1], mn[2]); add(mx[0], mx[1], mn[2], mx[0], mx[1], mx[2]);
    add(mx[0], mx[1], mx[2], mn[0], mx[1], mx[2]); add(mn[0], mx[1], mx[2], mn[0], mx[1], mn[2]);
    add(mn[0], mn[1], mn[2], mn[0], mx[1], mn[2]); add(mx[0], mn[1], mn[2], mx[0], mx[1], mn[2]);
    add(mx[0], mn[1], mx[2], mx[0], mx[1], mx[2]); add(mn[0], mn[1], mx[2], mn[0], mx[1], mx[2]);
}

void AppendGizmoLines(std::vector<LineVertex>& out, const std::array<float, 3>& origin, float scale, GizmoAxis hi) {
    auto axisCol = [hi](GizmoAxis a, std::array<float, 3> base) -> std::array<float, 3> {
        return (hi == a) ? std::array<float, 3>{1.0f, 0.92f, 0.25f} : base;
    };
    const float L = std::max(0.4f, scale);
    out.push_back({origin, axisCol(GizmoAxis::X, {0.95f, 0.24f, 0.24f})});
    out.push_back({{origin[0] + L, origin[1], origin[2]}, axisCol(GizmoAxis::X, {0.95f, 0.24f, 0.24f})});
    out.push_back({origin, axisCol(GizmoAxis::Y, {0.25f, 0.92f, 0.35f})});
    out.push_back({{origin[0], origin[1] + L, origin[2]}, axisCol(GizmoAxis::Y, {0.25f, 0.92f, 0.35f})});
    out.push_back({origin, axisCol(GizmoAxis::Z, {0.24f, 0.56f, 0.98f})});
    out.push_back({{origin[0], origin[1], origin[2] + L}, axisCol(GizmoAxis::Z, {0.24f, 0.56f, 0.98f})});
}

struct GpuMeshGL {
    GLuint vao = 0, vbo = 0, ibo = 0;
    uint32_t indexCount = 0;
    std::array<float, 3> bmin{-0.5f, -0.5f, -0.5f};
    std::array<float, 3> bmax{0.5f, 0.5f, 0.5f};
};

} // namespace

struct OpenGLRenderer::Impl {
    bool initialized = false;
    HWND hwnd = nullptr;
    HDC hdc = nullptr;
    HGLRC hglrc = nullptr;
    GlProcs gl{};
    uint32_t width = 0, height = 0;
    std::string pendingScreenshot;
    ImageRGBA* pendingCapture = nullptr;
    bool pendingCaptureOk = false;
    RenderStats stats{};

    GLuint skyProg = 0, pbrProg = 0, lineProg = 0, shadowProg = 0;
    GLuint shadowFbo = 0, shadowTex = 0;
    bool shadowReady = false;
    GLuint skyVao = 0, lineVao = 0, lineVbo = 0;
    uint32_t lineCap = 0;
    GLuint whiteTex = 0;

    std::unordered_map<int, GpuMeshGL> primMeshes;
    std::unordered_map<std::string, GpuMeshGL> customMeshes;
    std::unordered_set<std::string> failedMeshes;
    std::unordered_map<std::string, GLuint> textures;
    std::unordered_set<std::string> failedTextures;

    std::vector<std::array<float, 3>> camPreviewCurve;
    std::vector<std::array<float, 3>> camPreviewKeys;
    std::vector<LineVertex> baseGridLines;

    std::chrono::steady_clock::time_point startTime{};
    std::chrono::steady_clock::time_point lastFrameTime{};
    bool hasLastFrame = false;

    bool MakeCurrent() const {
        return hdc && hglrc && wglMakeCurrent(hdc, hglrc) == TRUE;
    }

    GLuint CompileProgram(const char* vSrc, const char* fSrc, std::string& outErr) {
        auto compile = [&](GLenum type, const char* src) -> GLuint {
            GLuint s = gl.CreateShader(type);
            gl.ShaderSource(s, 1, &src, nullptr);
            gl.CompileShader(s);
            GLint ok = 0;
            gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
            if (!ok) {
                char log[1024]{};
                gl.GetShaderInfoLog(s, sizeof(log), nullptr, log);
                outErr = std::string("GLSL compile error: ") + log;
                gl.DeleteShader(s);
                return 0;
            }
            return s;
        };
        GLuint vs = compile(GL_VERTEX_SHADER, vSrc);
        if (!vs) return 0;
        GLuint fs = compile(GL_FRAGMENT_SHADER, fSrc);
        if (!fs) { gl.DeleteShader(vs); return 0; }
        GLuint prog = gl.CreateProgram();
        gl.AttachShader(prog, vs);
        gl.AttachShader(prog, fs);
        gl.LinkProgram(prog);
        GLint ok = 0;
        gl.GetProgramiv(prog, GL_LINK_STATUS, &ok);
        gl.DeleteShader(vs);
        gl.DeleteShader(fs);
        if (!ok) {
            char log[1024]{};
            gl.GetProgramInfoLog(prog, sizeof(log), nullptr, log);
            outErr = std::string("GLSL link error: ") + log;
            gl.DeleteProgram(prog);
            return 0;
        }
        return prog;
    }

    bool UploadMesh(const MeshData& md, GpuMeshGL& out) {
        if (md.vertices.empty() || md.indices.empty()) return false;
        gl.GenVertexArrays(1, &out.vao);
        gl.BindVertexArray(out.vao);
        gl.GenBuffers(1, &out.vbo);
        gl.BindBuffer(GL_ARRAY_BUFFER, out.vbo);
        gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(md.vertices.size() * sizeof(MeshVertex)), md.vertices.data(), GL_STATIC_DRAW);
        gl.GenBuffers(1, &out.ibo);
        gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, out.ibo);
        gl.BufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(md.indices.size() * sizeof(uint32_t)), md.indices.data(), GL_STATIC_DRAW);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<const void*>(offsetof(MeshVertex, position)));
        gl.EnableVertexAttribArray(1);
        gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<const void*>(offsetof(MeshVertex, normal)));
        gl.EnableVertexAttribArray(2);
        gl.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<const void*>(offsetof(MeshVertex, uv)));
        gl.BindVertexArray(0);
        out.indexCount = static_cast<uint32_t>(md.indices.size());
        out.bmin = md.boundsMin;
        out.bmax = md.boundsMax;
        return true;
    }

    void DestroyMesh(GpuMeshGL& m) {
        if (m.ibo) gl.DeleteBuffers(1, &m.ibo);
        if (m.vbo) gl.DeleteBuffers(1, &m.vbo);
        if (m.vao) gl.DeleteVertexArrays(1, &m.vao);
        m = GpuMeshGL{};
    }

    const GpuMeshGL* ResolveMesh(const Entity& e) {
        if (e.primitive == PrimitiveType::CustomMesh) {
            if (e.meshPath.empty()) return nullptr;
            if (auto it = customMeshes.find(e.meshPath); it != customMeshes.end()) return &it->second;
            if (failedMeshes.count(e.meshPath)) return nullptr;
            std::string err;
            auto md = ModelLoader::LoadCached(e.meshPath, err);
            GpuMeshGL gm;
            if (!md || !UploadMesh(*md, gm)) { failedMeshes.insert(e.meshPath); return nullptr; }
            auto [it, _] = customMeshes.emplace(e.meshPath, gm);
            stats.loadedCustomMeshes = static_cast<uint32_t>(customMeshes.size());
            return &it->second;
        }
        if (auto it = primMeshes.find(static_cast<int>(e.primitive)); it != primMeshes.end()) return &it->second;
        return nullptr;
    }

    GLuint ResolveTexture(const std::string& path, bool& outHasTex) {
        outHasTex = false;
        if (path.empty()) return whiteTex;
        if (auto it = textures.find(path); it != textures.end()) { outHasTex = true; return it->second; }
        if (failedTextures.count(path)) return whiteTex;
        ImageRGBA img;
        std::string err;
        if (!ImageIO::LoadImage(path, img, err) || img.width == 0 || img.height == 0) {
            failedTextures.insert(path);
            return whiteTex;
        }
        const auto mips = ImageIO::BuildMipChain(img.pixels.data(), img.width, img.height, 4);
        const GLint maxLevel = static_cast<GLint>(mips.size() > 0 ? mips.size() - 1 : 0);
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, maxLevel > 0 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, maxLevel);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        for (size_t m = 0; m < mips.size(); ++m) {
            glTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(m), GL_RGBA8,
                         static_cast<GLsizei>(mips[m].width), static_cast<GLsizei>(mips[m].height),
                         0, GL_RGBA, GL_UNSIGNED_BYTE, mips[m].pixels.data());
        }
        textures.emplace(path, tex);
        stats.loadedTextures = static_cast<uint32_t>(textures.size());
        outHasTex = true;
        return tex;
    }

    bool ReadbackRgba(ImageRGBA& outImg) {
        if (width == 0 || height == 0) return false;
        const size_t rowBytes = static_cast<size_t>(width) * 4u;
        std::vector<uint8_t> flipped(rowBytes * height);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), GL_RGBA, GL_UNSIGNED_BYTE, flipped.data());
        outImg.width = width;
        outImg.height = height;
        outImg.pixels.resize(flipped.size());
        for (uint32_t y = 0; y < height; ++y) {
            std::memcpy(outImg.pixels.data() + static_cast<size_t>(y) * rowBytes,
                        flipped.data() + static_cast<size_t>(height - 1u - y) * rowBytes,
                        rowBytes);
        }
        return true;
    }
};

OpenGLRenderer::OpenGLRenderer() : impl_(std::make_unique<Impl>()) {}
OpenGLRenderer::~OpenGLRenderer() { Shutdown(); }

bool OpenGLRenderer::Initialize(
    void* nativeHwnd, uint32_t width, uint32_t height, std::string& outError,
    const InitProgressCallback& progressCb) {
    Shutdown();
    HWND hwnd = static_cast<HWND>(nativeHwnd);
    if (!hwnd) { outError = "OpenGLRenderer: null HWND."; return false; }
    if (progressCb) progressCb(0.1f, "Creating OpenGL Core context...");

    // 1. Dummy window to load WGL extensions
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PiGLDummyClass";
    RegisterClassW(&wc);
    HWND dummy = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPED, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummy) { outError = "Failed to create dummy OpenGL window."; return false; }
    HDC dummyDc = GetDC(dummy);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    const int dpf = ChoosePixelFormat(dummyDc, &pfd);
    SetPixelFormat(dummyDc, dpf, &pfd);
    HGLRC dummyRc = wglCreateContext(dummyDc);
    wglMakeCurrent(dummyDc, dummyRc);

    auto wglCreateContextAttribsARB = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(wglGetProcAddress("wglCreateContextAttribsARB"));
    auto wglChoosePixelFormatARB = reinterpret_cast<PFNWGLCHOOSEPIXELFORMATARBPROC>(wglGetProcAddress("wglChoosePixelFormatARB"));
    auto wglSwapIntervalEXT = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(wglGetProcAddress("wglSwapIntervalEXT"));

    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(dummyRc);
    ReleaseDC(dummy, dummyDc);
    DestroyWindow(dummy);

    // 2. Choose pixel format and create core context on target HWND
    impl_->hwnd = hwnd;
    impl_->hdc = GetDC(hwnd);
    if (!impl_->hdc) { outError = "GetDC failed for OpenGL viewport."; return false; }

    int pf = 0;
    if (wglChoosePixelFormatARB) {
        const int attribs[]{
            WGL_DRAW_TO_WINDOW_ARB, GL_TRUE,
            WGL_SUPPORT_OPENGL_ARB, GL_TRUE,
            WGL_DOUBLE_BUFFER_ARB, GL_TRUE,
            WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB,
            WGL_COLOR_BITS_ARB, 32,
            WGL_DEPTH_BITS_ARB, 24,
            WGL_STENCIL_BITS_ARB, 8,
            0
        };
        UINT numFmts = 0;
        if (!wglChoosePixelFormatARB(impl_->hdc, attribs, nullptr, 1, &pf, &numFmts) || numFmts == 0) {
            pf = 0;
        }
    }
    if (pf == 0) pf = ChoosePixelFormat(impl_->hdc, &pfd);
    PIXELFORMATDESCRIPTOR chosenPfd{};
    DescribePixelFormat(impl_->hdc, pf, sizeof(chosenPfd), &chosenPfd);
    if (!SetPixelFormat(impl_->hdc, pf, &chosenPfd)) {
        outError = "SetPixelFormat failed for OpenGL viewport (ensure fresh HWND).";
        return false;
    }

    if (wglCreateContextAttribsARB) {
        const std::pair<int, int> versions[]{{4, 6}, {4, 5}, {4, 1}, {3, 3}};
        for (const auto& [maj, min] : versions) {
            const int cattrs[]{
                WGL_CONTEXT_MAJOR_VERSION_ARB, maj,
                WGL_CONTEXT_MINOR_VERSION_ARB, min,
                WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
                0
            };
            impl_->hglrc = wglCreateContextAttribsARB(impl_->hdc, nullptr, cattrs);
            if (impl_->hglrc) break;
        }
    }
    if (!impl_->hglrc) {
        impl_->hglrc = wglCreateContext(impl_->hdc);
    }
    if (!impl_->hglrc || !impl_->MakeCurrent()) {
        outError = "Failed to create/activate OpenGL context.";
        return false;
    }
    if (wglSwapIntervalEXT) wglSwapIntervalEXT(0);

    if (!impl_->gl.LoadAll()) {
        outError = "Failed to load modern OpenGL function pointers.";
        return false;
    }
    if (impl_->gl.ClipControl) {
        impl_->gl.ClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    }

    const char* glRendererStr = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* glVersionStr = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    impl_->stats.backendName = "OpenGL";
    impl_->stats.adapterName = glRendererStr ? glRendererStr : "OpenGL GPU";
    impl_->stats.featureLevel = glVersionStr ? glVersionStr : "OpenGL 4.x";
    impl_->stats.msaaSamples = 1;
    impl_->width = std::max(width, 4u);
    impl_->height = std::max(height, 4u);
    impl_->stats.viewportWidth = impl_->width;
    impl_->stats.viewportHeight = impl_->height;
    impl_->stats.renderWidth = impl_->width;
    impl_->stats.renderHeight = impl_->height;

    if (progressCb) progressCb(0.55f, "Compiling OpenGL GLSL shaders...");
    impl_->skyProg = impl_->CompileProgram(kGlSkyVert, kGlSkyFrag, outError);
    if (!impl_->skyProg) return false;
    impl_->pbrProg = impl_->CompileProgram(kGlPbrVert, kGlPbrFrag, outError);
    if (!impl_->pbrProg) return false;
    impl_->lineProg = impl_->CompileProgram(kGlLineVert, kGlLineFrag, outError);
    if (!impl_->lineProg) return false;
    if (impl_->gl.GenFramebuffers && impl_->gl.BindFramebuffer && impl_->gl.FramebufferTexture2D && impl_->gl.CheckFramebufferStatus) {
        std::string shErr;
        impl_->shadowProg = impl_->CompileProgram(kGlShadowVert, kGlShadowFrag, shErr);
        if (impl_->shadowProg) {
            glGenTextures(1, &impl_->shadowTex);
            glBindTexture(GL_TEXTURE_2D, impl_->shadowTex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kGlShadowSize, kGlShadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
            const float borderCol[4]{1.0f, 1.0f, 1.0f, 1.0f};
            glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderCol);
            impl_->gl.GenFramebuffers(1, &impl_->shadowFbo);
            impl_->gl.BindFramebuffer(GL_FRAMEBUFFER, impl_->shadowFbo);
            impl_->gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, impl_->shadowTex, 0);
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
            impl_->shadowReady = (impl_->gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
            impl_->gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }

    impl_->gl.GenVertexArrays(1, &impl_->skyVao);
    impl_->gl.GenVertexArrays(1, &impl_->lineVao);
    impl_->gl.GenBuffers(1, &impl_->lineVbo);

    // 1x1 white texture
    const uint32_t whitePx = 0xFFFFFFFFu;
    glGenTextures(1, &impl_->whiteTex);
    glBindTexture(GL_TEXTURE_2D, impl_->whiteTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &whitePx);

    for (PrimitiveType pt : {PrimitiveType::Cube, PrimitiveType::Sphere, PrimitiveType::Pyramid,
                             PrimitiveType::Plane, PrimitiveType::Cylinder, PrimitiveType::Capsule}) {
        GpuMeshGL gm;
        if (impl_->UploadMesh(MeshGenerator::CreatePrimitive(pt), gm)) {
            impl_->primMeshes.emplace(static_cast<int>(pt), gm);
        }
    }
    impl_->baseGridLines = MeshGenerator::CreateWorldGrid(24, 1.0f);

    impl_->startTime = std::chrono::steady_clock::now();
    impl_->initialized = true;
    Logger::Instance().Info("OpenGL renderer initialized: " + impl_->stats.adapterName + " (" + impl_->stats.featureLevel + ")");
    if (progressCb) progressCb(1.0f, "OpenGL ready.");
    return true;
}

void OpenGLRenderer::Resize(uint32_t width, uint32_t height) {
    if (!impl_->initialized) return;
    impl_->width = std::max(width, 4u);
    impl_->height = std::max(height, 4u);
    impl_->stats.viewportWidth = impl_->width;
    impl_->stats.viewportHeight = impl_->height;
    impl_->stats.renderWidth = impl_->width;
    impl_->stats.renderHeight = impl_->height;
}

bool OpenGLRenderer::RenderFrame(
    const Scene& scene, const Camera& camera, uint32_t selectedEntityId, const RenderOptions& options) {
    if (!impl_->initialized || !impl_->MakeCurrent()) return false;

    const auto now = std::chrono::steady_clock::now();
    if (impl_->hasLastFrame) {
        const float ms = std::chrono::duration<float, std::milli>(now - impl_->lastFrameTime).count();
        impl_->stats.frameTimeMs = ms;
        impl_->stats.fps = (ms > 0.01f) ? (1000.0f / ms) : 0.0f;
    }
    impl_->lastFrameTime = now;
    impl_->hasLastFrame = true;
    const float tSec = std::chrono::duration<float>(now - impl_->startTime).count();

    glViewport(0, 0, static_cast<GLsizei>(impl_->width), static_cast<GLsizei>(impl_->height));
    const LightingSettings& l = scene.Lighting();
    glClearColor(l.backgroundColor[0], l.backgroundColor[1], l.backgroundColor[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float az = l.sunAzimuthDeg * kDegToRad;
    const float el = l.sunElevationDeg * kDegToRad;
    const float cosEl = std::cos(el);
    DirectX::XMFLOAT3 sunDir{};
    DirectX::XMStoreFloat3(&sunDir, DirectX::XMVector3Normalize(
        DirectX::XMVectorSet(std::sin(az) * cosEl, std::sin(el), std::cos(az) * cosEl, 0.0f)));

    const auto camPos = camera.GetPosition();
    const auto camTgt = camera.GetTarget();
    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(std::max(1u, impl_->height));
    const auto view = DirectX::XMMatrixLookAtLH(
        DirectX::XMVectorSet(camPos[0], camPos[1], camPos[2], 1.0f),
        DirectX::XMVectorSet(camTgt[0], camTgt[1], camTgt[2], 1.0f),
        DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    const auto proj = DirectX::XMMatrixPerspectiveFovLH(
        camera.GetFovDeg() * kDegToRad, aspect, camera.GetNearPlane(), std::max(camera.GetFarPlane(), 600.0f));
    const auto vp = view * proj;
    const auto invVp = DirectX::XMMatrixInverse(nullptr, vp);
    float vpMat[16]{}, invVpMat[16]{};
    StoreMat(vp, vpMat);
    StoreMat(invVp, invVpMat);

    const float camPosTime[4]{camPos[0], camPos[1], camPos[2], tSec};
    const float sunDirInt[4]{sunDir.x, sunDir.y, sunDir.z, l.sunIntensity};
    const float sunColorAmb[4]{l.sunColor[0], l.sunColor[1], l.sunColor[2], l.ambientIntensity};
    const float bgFog[4]{l.backgroundColor[0], l.backgroundColor[1], l.backgroundColor[2], l.fogDensity};
    const float cloudParams[4]{l.cloudCoverage, l.cloudDensity, l.cloudWindSpeed, l.exposure};

    // Light View-Projection for 2048x2048 directional shadow map
    const auto shadowUp = (std::fabs(sunDir.y) > 0.99f)
        ? DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f)
        : DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    const auto lightEye = DirectX::XMVectorSet(sunDir.x * 65.0f, sunDir.y * 65.0f, sunDir.z * 65.0f, 1.0f);
    const auto lightView = DirectX::XMMatrixLookAtLH(lightEye, DirectX::XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f), shadowUp);
    const auto lightProj = DirectX::XMMatrixOrthographicLH(90.0f, 90.0f, 1.0f, 180.0f);
    float lightVpMat[16]{};
    StoreMat(lightView * lightProj, lightVpMat);

    // 0. Directional Shadow Map Pass (2048x2048 depth-only)
    if (impl_->shadowReady && impl_->shadowProg) {
        impl_->gl.BindFramebuffer(GL_FRAMEBUFFER, impl_->shadowFbo);
        glViewport(0, 0, kGlShadowSize, kGlShadowSize);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        impl_->gl.UseProgram(impl_->shadowProg);
        impl_->gl.UniformMatrix4fv(impl_->gl.GetUniformLocation(impl_->shadowProg, "uLightViewProj"), 1, GL_FALSE, lightVpMat);
        const GLint shLocModel = impl_->gl.GetUniformLocation(impl_->shadowProg, "uModel");
        for (const Entity& e : scene.Entities()) {
            if (!e.visible || !scene.IsWorldVisible(e.id) || e.primitive == PrimitiveType::Empty) continue;
            const GpuMeshGL* gm = impl_->ResolveMesh(e);
            if (!gm) continue;
            float modelMat[16]{};
            StoreMat(BuildEntityWorld(scene.ComputeWorldTransform(e.id)), modelMat);
            impl_->gl.UniformMatrix4fv(shLocModel, 1, GL_FALSE, modelMat);
            impl_->gl.BindVertexArray(gm->vao);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(gm->indexCount), GL_UNSIGNED_INT, nullptr);
        }
        impl_->gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, static_cast<GLsizei>(impl_->width), static_cast<GLsizei>(impl_->height));
    }

    // 1. Sky pass
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    impl_->gl.UseProgram(impl_->skyProg);
    impl_->gl.UniformMatrix4fv(impl_->gl.GetUniformLocation(impl_->skyProg, "uInvViewProj"), 1, GL_FALSE, invVpMat);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->skyProg, "uCamPosTime"), 1, camPosTime);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->skyProg, "uSunDirInt"), 1, sunDirInt);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->skyProg, "uSunColorAmb"), 1, sunColorAmb);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->skyProg, "uCloudParams"), 1, cloudParams);
    impl_->gl.BindVertexArray(impl_->skyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // 2. PBR 3D pass
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    impl_->gl.UseProgram(impl_->pbrProg);
    impl_->gl.UniformMatrix4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uViewProj"), 1, GL_FALSE, vpMat);
    impl_->gl.UniformMatrix4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uLightViewProj"), 1, GL_FALSE, lightVpMat);
    impl_->gl.Uniform1i(impl_->gl.GetUniformLocation(impl_->pbrProg, "uShadowsEnabled"), impl_->shadowReady ? 1 : 0);
    impl_->gl.Uniform1i(impl_->gl.GetUniformLocation(impl_->pbrProg, "uShadowMap"), 1);
    impl_->gl.ActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, impl_->shadowReady ? impl_->shadowTex : impl_->whiteTex);
    impl_->gl.ActiveTexture(GL_TEXTURE0);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uCamPosTime"), 1, camPosTime);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uSunDirInt"), 1, sunDirInt);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uSunColorAmb"), 1, sunColorAmb);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uBgFog"), 1, bgFog);
    impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uCloudParams"), 1, cloudParams);
    impl_->gl.Uniform1i(impl_->gl.GetUniformLocation(impl_->pbrProg, "uAlbedoTex"), 0);

    float lPosRng[kMaxLocalLights * 4]{};
    float lColInt[kMaxLocalLights * 4]{};
    int lc = 0;
    for (const Entity& e : scene.Entities()) {
        if (!e.visible || !e.light.enabled || lc >= static_cast<int>(kMaxLocalLights) || e.light.type == LightType::Directional) continue;
        const auto wt = scene.ComputeWorldTransform(e.id);
        lPosRng[lc * 4 + 0] = wt.position[0]; lPosRng[lc * 4 + 1] = wt.position[1];
        lPosRng[lc * 4 + 2] = wt.position[2]; lPosRng[lc * 4 + 3] = std::max(0.5f, e.light.range);
        lColInt[lc * 4 + 0] = e.light.color[0]; lColInt[lc * 4 + 1] = e.light.color[1];
        lColInt[lc * 4 + 2] = e.light.color[2]; lColInt[lc * 4 + 3] = e.light.intensity;
        ++lc;
    }
    impl_->gl.Uniform1i(impl_->gl.GetUniformLocation(impl_->pbrProg, "uLightCount"), lc);
    if (lc > 0) {
        impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uLightPosRange"), lc, lPosRng);
        impl_->gl.Uniform4fv(impl_->gl.GetUniformLocation(impl_->pbrProg, "uLightColInt"), lc, lColInt);
    }

    const GLint locModel = impl_->gl.GetUniformLocation(impl_->pbrProg, "uModel");
    const GLint locBase = impl_->gl.GetUniformLocation(impl_->pbrProg, "uBaseColorRough");
    const GLint locFlags = impl_->gl.GetUniformLocation(impl_->pbrProg, "uMetalFlags");
    const GLint locEmis = impl_->gl.GetUniformLocation(impl_->pbrProg, "uEmissive");

    uint32_t draws = 0, tris = 0;
    const Entity* selectedEnt = nullptr;
    const GpuMeshGL* selectedMesh = nullptr;

    impl_->gl.ActiveTexture(GL_TEXTURE0);
    for (const Entity& e : scene.Entities()) {
        if (!e.visible || !scene.IsWorldVisible(e.id) || e.primitive == PrimitiveType::Empty) continue;
        const GpuMeshGL* gm = impl_->ResolveMesh(e);
        if (!gm) continue;
        if (e.id == selectedEntityId) { selectedEnt = &e; selectedMesh = gm; }

        bool hasTex = false;
        GLuint tex = impl_->ResolveTexture(e.material.texturePath, hasTex);
        glBindTexture(GL_TEXTURE_2D, tex);

        float modelMat[16]{};
        StoreMat(BuildEntityWorld(scene.ComputeWorldTransform(e.id)), modelMat);
        const float baseRough[4]{e.material.baseColor[0], e.material.baseColor[1], e.material.baseColor[2], e.material.roughness};
        const float flags[4]{e.material.metallic, hasTex ? 1.0f : 0.0f, (e.id == selectedEntityId && options.showSelectionBounds) ? 1.0f : 0.0f, e.material.emissiveIntensity};
        const float emis[4]{e.material.emissiveColor[0], e.material.emissiveColor[1], e.material.emissiveColor[2], 0.0f};
        impl_->gl.UniformMatrix4fv(locModel, 1, GL_FALSE, modelMat);
        impl_->gl.Uniform4fv(locBase, 1, baseRough);
        impl_->gl.Uniform4fv(locFlags, 1, flags);
        impl_->gl.Uniform4fv(locEmis, 1, emis);

        impl_->gl.BindVertexArray(gm->vao);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(gm->indexCount), GL_UNSIGNED_INT, nullptr);
        ++draws;
        tris += gm->indexCount / 3u;
    }

    // 3. Line overlay pass
    std::vector<LineVertex> lines;
    if (options.showGrid) lines.insert(lines.end(), impl_->baseGridLines.begin(), impl_->baseGridLines.end());
    if (selectedEnt && options.showSelectionBounds && selectedMesh) {
        const auto wt = scene.ComputeWorldTransform(selectedEnt->id);
        std::array<float, 3> mn{wt.position[0] + selectedMesh->bmin[0] * wt.scale[0], wt.position[1] + selectedMesh->bmin[1] * wt.scale[1], wt.position[2] + selectedMesh->bmin[2] * wt.scale[2]};
        std::array<float, 3> mx{wt.position[0] + selectedMesh->bmax[0] * wt.scale[0], wt.position[1] + selectedMesh->bmax[1] * wt.scale[1], wt.position[2] + selectedMesh->bmax[2] * wt.scale[2]};
        AppendLineBox(lines, mn, mx, {0.98f, 0.78f, 0.22f});
    }
    if (impl_->camPreviewCurve.size() >= 2) {
        for (size_t i = 0; i + 1 < impl_->camPreviewCurve.size(); ++i) {
            lines.push_back({impl_->camPreviewCurve[i], {0.22f, 0.65f, 1.0f}});
            lines.push_back({impl_->camPreviewCurve[i + 1], {0.22f, 0.65f, 1.0f}});
        }
    }
    if (selectedEnt && options.showTransformGizmo) {
        AppendGizmoLines(lines, scene.ComputeWorldTransform(selectedEnt->id).position, 1.4f, options.highlightedAxis);
    }
    if (!lines.empty()) {
        glDepthMask(GL_FALSE);
        impl_->gl.UseProgram(impl_->lineProg);
        impl_->gl.UniformMatrix4fv(impl_->gl.GetUniformLocation(impl_->lineProg, "uViewProj"), 1, GL_FALSE, vpMat);
        impl_->gl.BindVertexArray(impl_->lineVao);
        impl_->gl.BindBuffer(GL_ARRAY_BUFFER, impl_->lineVbo);
        if (lines.size() > impl_->lineCap) {
            impl_->lineCap = std::max(static_cast<uint32_t>(lines.size()) * 2u, 4096u);
            impl_->gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(impl_->lineCap * sizeof(LineVertex)), nullptr, GL_DYNAMIC_DRAW);
            impl_->gl.EnableVertexAttribArray(0);
            impl_->gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(LineVertex), reinterpret_cast<const void*>(offsetof(LineVertex, position)));
            impl_->gl.EnableVertexAttribArray(1);
            impl_->gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(LineVertex), reinterpret_cast<const void*>(offsetof(LineVertex, color)));
        }
        impl_->gl.BufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(lines.size() * sizeof(LineVertex)), lines.data());
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size()));
        glDepthMask(GL_TRUE);
    }

    glFinish();
    if (!impl_->pendingScreenshot.empty()) {
        ImageRGBA shot;
        std::string sErr;
        if (impl_->ReadbackRgba(shot)) {
            ImageIO::SavePng(impl_->pendingScreenshot, shot.width, shot.height, shot.pixels.data(), sErr);
        }
        impl_->pendingScreenshot.clear();
    }

    if (impl_->pendingCapture) {
        impl_->pendingCaptureOk = impl_->ReadbackRgba(*impl_->pendingCapture);
    }

    SwapBuffers(impl_->hdc);
    impl_->stats.drawCalls = draws;
    impl_->stats.triangles = tris;
    impl_->stats.visibleEntities = draws;
    impl_->stats.culledEntities = 0;
    return true;
}

void OpenGLRenderer::RequestScreenshot(const std::string& pngPath) { impl_->pendingScreenshot = pngPath; }

bool OpenGLRenderer::CaptureFrameRgba(
    const Scene& scene, const Camera& camera, uint32_t selectedEntityId, const RenderOptions& options, ImageRGBA& outImage) {
    impl_->pendingCapture = &outImage;
    impl_->pendingCaptureOk = false;
    const bool rendered = RenderFrame(scene, camera, selectedEntityId, options);
    const bool ok = rendered && impl_->pendingCaptureOk;
    impl_->pendingCapture = nullptr;
    impl_->pendingCaptureOk = false;
    return ok;
}

void OpenGLRenderer::SetCameraPathPreview(
    const std::vector<std::array<float, 3>>& curvePoints,
    const std::vector<std::array<float, 3>>& keyframePoints) {
    impl_->camPreviewCurve = curvePoints;
    impl_->camPreviewKeys = keyframePoints;
}

void OpenGLRenderer::InvalidateTexture(const std::string& texturePath) {
    if (impl_->initialized && impl_->MakeCurrent()) {
        if (auto it = impl_->textures.find(texturePath); it != impl_->textures.end()) {
            glDeleteTextures(1, &it->second);
            impl_->textures.erase(it);
        }
    }
    impl_->failedTextures.erase(texturePath);
    impl_->stats.loadedTextures = static_cast<uint32_t>(impl_->textures.size());
}

void OpenGLRenderer::InvalidateMesh(const std::string& meshPath) {
    if (impl_->initialized && impl_->MakeCurrent()) {
        if (auto it = impl_->customMeshes.find(meshPath); it != impl_->customMeshes.end()) {
            impl_->DestroyMesh(it->second);
            impl_->customMeshes.erase(it);
        }
    }
    impl_->failedMeshes.erase(meshPath);
    impl_->stats.loadedCustomMeshes = static_cast<uint32_t>(impl_->customMeshes.size());
}

void OpenGLRenderer::Shutdown() {
    if (!impl_) return;
    if (impl_->hdc && impl_->hglrc && impl_->MakeCurrent()) {
        for (auto& [_, tex] : impl_->textures) glDeleteTextures(1, &tex);
        impl_->textures.clear();
        impl_->failedTextures.clear();
        if (impl_->whiteTex) { glDeleteTextures(1, &impl_->whiteTex); impl_->whiteTex = 0; }
        for (auto& [_, m] : impl_->customMeshes) impl_->DestroyMesh(m);
        impl_->customMeshes.clear();
        impl_->failedMeshes.clear();
        for (auto& [_, m] : impl_->primMeshes) impl_->DestroyMesh(m);
        impl_->primMeshes.clear();
        if (impl_->lineVbo) { impl_->gl.DeleteBuffers(1, &impl_->lineVbo); impl_->lineVbo = 0; }
        if (impl_->lineVao) { impl_->gl.DeleteVertexArrays(1, &impl_->lineVao); impl_->lineVao = 0; }
        if (impl_->skyVao) { impl_->gl.DeleteVertexArrays(1, &impl_->skyVao); impl_->skyVao = 0; }
        if (impl_->lineProg) { impl_->gl.DeleteProgram(impl_->lineProg); impl_->lineProg = 0; }
        if (impl_->shadowProg) { impl_->gl.DeleteProgram(impl_->shadowProg); impl_->shadowProg = 0; }
        if (impl_->shadowFbo && impl_->gl.DeleteFramebuffers) { impl_->gl.DeleteFramebuffers(1, &impl_->shadowFbo); impl_->shadowFbo = 0; }
        if (impl_->shadowTex) { glDeleteTextures(1, &impl_->shadowTex); impl_->shadowTex = 0; }
        impl_->shadowReady = false;
        if (impl_->pbrProg) { impl_->gl.DeleteProgram(impl_->pbrProg); impl_->pbrProg = 0; }
        if (impl_->skyProg) { impl_->gl.DeleteProgram(impl_->skyProg); impl_->skyProg = 0; }
        wglMakeCurrent(nullptr, nullptr);
    }
    if (impl_->hglrc) { wglDeleteContext(impl_->hglrc); impl_->hglrc = nullptr; }
    if (impl_->hdc && impl_->hwnd) { ReleaseDC(impl_->hwnd, impl_->hdc); impl_->hdc = nullptr; }
    impl_->hwnd = nullptr;
    impl_->lineCap = 0;
    impl_->initialized = false;
}

bool OpenGLRenderer::IsInitialized() const { return impl_->initialized; }
const RenderStats& OpenGLRenderer::Stats() const { return impl_->stats; }

} // namespace Pi

#else // !_WIN32
namespace Pi {
struct OpenGLRenderer::Impl {
    RenderStats stats = [] {
        RenderStats s{};
        s.backendName = "OpenGL";
        s.adapterName = "POSIX OpenGL/GLES";
        s.featureLevel = "EGL/GLX surface required";
        return s;
    }();
};
OpenGLRenderer::OpenGLRenderer() : impl_(std::make_unique<Impl>()) {}
OpenGLRenderer::~OpenGLRenderer() = default;
bool OpenGLRenderer::Initialize(void*, uint32_t, uint32_t, std::string& outError, const InitProgressCallback&) {
    outError = "OpenGL WGL initialization is Windows-only; use GLX on Linux, NSOpenGL/Metal on macOS, or EGL/GLES3 on Android.";
    return false;
}
void OpenGLRenderer::Resize(uint32_t, uint32_t) {}
bool OpenGLRenderer::RenderFrame(const Scene&, const Camera&, uint32_t, const RenderOptions&) { return false; }
void OpenGLRenderer::RequestScreenshot(const std::string&) {}
bool OpenGLRenderer::CaptureFrameRgba(const Scene&, const Camera&, uint32_t, const RenderOptions&, ImageRGBA&) { return false; }
void OpenGLRenderer::SetCameraPathPreview(const std::vector<std::array<float, 3>>&, const std::vector<std::array<float, 3>>&) {}
void OpenGLRenderer::InvalidateTexture(const std::string&) {}
void OpenGLRenderer::InvalidateMesh(const std::string&) {}
void OpenGLRenderer::Shutdown() {}
bool OpenGLRenderer::IsInitialized() const { return false; }
const RenderStats& OpenGLRenderer::Stats() const { return impl_->stats; }
} // namespace Pi
#endif // _WIN32
