// Pi Engine Android NativeActivity Runtime Entry Point (EGL / GLES3)
// Extracts assets/game.pak, loads assets/startup_scene.txt, and renders a lit 3D scene with touch orbit.

#include <android/asset_manager.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PiEngine", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PiEngine", __VA_ARGS__)

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct Mat4 {
    float m[16]{};
};

Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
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
            for (int k = 0; k < 4; ++k) {
                sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            }
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

Mat4 Perspective(float fovDeg, float aspect, float zNear, float zFar) {
    const float f = 1.0f / std::tan(fovDeg * kDeg2Rad * 0.5f);
    Mat4 r{};
    r.m[0] = f / std::max(0.01f, aspect);
    r.m[5] = f;
    r.m[10] = (zFar + zNear) / (zNear - zFar);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * zFar * zNear) / (zNear - zFar);
    return r;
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

Mat4 Translate(Vec3 t) {
    Mat4 r = Identity();
    r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z;
    return r;
}

Mat4 Scale(Vec3 s) {
    Mat4 r{};
    r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z; r.m[15] = 1.0f;
    return r;
}

Mat4 RotX(float deg) {
    const float c = std::cos(deg * kDeg2Rad), s = std::sin(deg * kDeg2Rad);
    Mat4 r = Identity();
    r.m[5] = c; r.m[6] = s;
    r.m[9] = -s; r.m[10] = c;
    return r;
}

Mat4 RotY(float deg) {
    const float c = std::cos(deg * kDeg2Rad), s = std::sin(deg * kDeg2Rad);
    Mat4 r = Identity();
    r.m[0] = c; r.m[2] = -s;
    r.m[8] = s; r.m[10] = c;
    return r;
}

Mat4 RotZ(float deg) {
    const float c = std::cos(deg * kDeg2Rad), s = std::sin(deg * kDeg2Rad);
    Mat4 r = Identity();
    r.m[0] = c; r.m[1] = s;
    r.m[4] = -s; r.m[5] = c;
    return r;
}

Mat4 BuildModelMatrix(Vec3 pos, Vec3 rotDeg, Vec3 scale) {
    return Mul(Translate(pos), Mul(RotY(rotDeg.y), Mul(RotX(rotDeg.x), Mul(RotZ(rotDeg.z), Scale(scale)))));
}

struct SceneEntity {
    Vec3 pos{};
    Vec3 rotDeg{};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    Vec3 color{0.72f, 0.76f, 0.84f};
};

struct AndroidAppState {
    android_app* app = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    int32_t width = 0;
    int32_t height = 0;
    bool animating = false;
    bool pakExtracted = false;
    bool sceneLoaded = false;
    bool usingFallbackScene = false;
    std::string pakDiskPath;
    float timeSec = 0.0f;

    std::vector<SceneEntity> entities;
    Vec3 camTarget{0.0f, 0.8f, 0.0f};
    float camYaw = 0.65f;
    float camPitch = 0.38f;
    float camDistance = 8.5f;

    bool dragging = false;
    float lastTouchX = 0.0f;
    float lastTouchY = 0.0f;

    GLuint program = 0;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLint locMvp = -1;
    GLint locModel = -1;
    GLint locColor = -1;
    GLint locLightDir = -1;
};

constexpr const char* kVertSrc = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 uMvp;
uniform mat4 uModel;
out vec3 vNormal;
void main() {
    vNormal = normalize(mat3(uModel) * aNormal);
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

constexpr const char* kFragSrc = R"(#version 300 es
precision highp float;
in vec3 vNormal;
uniform vec3 uColor;
uniform vec3 uLightDir;
out vec4 fragColor;
void main() {
    vec3 n = normalize(vNormal);
    float ndl = max(dot(n, normalize(uLightDir)), 0.0);
    float hemi = 0.5 + 0.5 * n.y;
    vec3 ambient = mix(vec3(0.16, 0.18, 0.22), vec3(0.42, 0.52, 0.68), hemi);
    vec3 col = uColor * (ambient + vec3(0.95, 0.90, 0.82) * ndl * 0.85);
    col = col / (col + vec3(1.0));
    col = pow(max(col, vec3(0.0)), vec3(1.0 / 2.2));
    fragColor = vec4(col, 1.0);
}
)";

// 36 vertices: position (xyz), normal (xyz)
constexpr float kCubeVerts[] = {
    // +Z front
    -0.5f,-0.5f, 0.5f,  0, 0, 1,   0.5f,-0.5f, 0.5f,  0, 0, 1,   0.5f, 0.5f, 0.5f,  0, 0, 1,
    -0.5f,-0.5f, 0.5f,  0, 0, 1,   0.5f, 0.5f, 0.5f,  0, 0, 1,  -0.5f, 0.5f, 0.5f,  0, 0, 1,
    // -Z back
     0.5f,-0.5f,-0.5f,  0, 0,-1,  -0.5f,-0.5f,-0.5f,  0, 0,-1,  -0.5f, 0.5f,-0.5f,  0, 0,-1,
     0.5f,-0.5f,-0.5f,  0, 0,-1,  -0.5f, 0.5f,-0.5f,  0, 0,-1,   0.5f, 0.5f,-0.5f,  0, 0,-1,
    // +X right
     0.5f,-0.5f, 0.5f,  1, 0, 0,   0.5f,-0.5f,-0.5f,  1, 0, 0,   0.5f, 0.5f,-0.5f,  1, 0, 0,
     0.5f,-0.5f, 0.5f,  1, 0, 0,   0.5f, 0.5f,-0.5f,  1, 0, 0,   0.5f, 0.5f, 0.5f,  1, 0, 0,
    // -X left
    -0.5f,-0.5f,-0.5f, -1, 0, 0,  -0.5f,-0.5f, 0.5f, -1, 0, 0,  -0.5f, 0.5f, 0.5f, -1, 0, 0,
    -0.5f,-0.5f,-0.5f, -1, 0, 0,  -0.5f, 0.5f, 0.5f, -1, 0, 0,  -0.5f, 0.5f,-0.5f, -1, 0, 0,
    // +Y top
    -0.5f, 0.5f, 0.5f,  0, 1, 0,   0.5f, 0.5f, 0.5f,  0, 1, 0,   0.5f, 0.5f,-0.5f,  0, 1, 0,
    -0.5f, 0.5f, 0.5f,  0, 1, 0,   0.5f, 0.5f,-0.5f,  0, 1, 0,  -0.5f, 0.5f,-0.5f,  0, 1, 0,
    // -Y bottom
    -0.5f,-0.5f,-0.5f,  0,-1, 0,   0.5f,-0.5f,-0.5f,  0,-1, 0,   0.5f,-0.5f, 0.5f,  0,-1, 0,
    -0.5f,-0.5f,-0.5f,  0,-1, 0,   0.5f,-0.5f, 0.5f,  0,-1, 0,  -0.5f,-0.5f, 0.5f,  0,-1, 0,
};

GLuint CompileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512]{};
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOGE("Shader compile error: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

bool InitGlResources(AndroidAppState& state) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertSrc);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFragSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    state.program = glCreateProgram();
    glAttachShader(state.program, vs);
    glAttachShader(state.program, fs);
    glLinkProgram(state.program);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(state.program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512]{};
        glGetProgramInfoLog(state.program, sizeof(log), nullptr, log);
        LOGE("Program link error: %s", log);
        glDeleteProgram(state.program);
        state.program = 0;
        return false;
    }

    state.locMvp = glGetUniformLocation(state.program, "uMvp");
    state.locModel = glGetUniformLocation(state.program, "uModel");
    state.locColor = glGetUniformLocation(state.program, "uColor");
    state.locLightDir = glGetUniformLocation(state.program, "uLightDir");

    glGenVertexArrays(1, &state.vao);
    glBindVertexArray(state.vao);
    glGenBuffers(1, &state.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, state.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kCubeVerts), kCubeVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glBindVertexArray(0);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    return true;
}

void TermGlResources(AndroidAppState& state) {
    if (state.vbo) { glDeleteBuffers(1, &state.vbo); state.vbo = 0; }
    if (state.vao) { glDeleteVertexArrays(1, &state.vao); state.vao = 0; }
    if (state.program) { glDeleteProgram(state.program); state.program = 0; }
}

bool CheckGamePak(AndroidAppState& state) {
    if (state.pakExtracted || !state.app || !state.app->activity) return state.pakExtracted;
    AAssetManager* am = state.app->activity->assetManager;
    AAsset* asset = AAssetManager_open(am, "game.pak", AASSET_MODE_UNKNOWN);
    if (!asset) {
        LOGI("assets/game.pak not found inside APK.");
        return false;
    }
    const off_t total = AAsset_getLength(asset);
    AAsset_close(asset);
    state.pakExtracted = true;
    LOGI("Verified assets/game.pak (%lld bytes) — skipping blocking startup copy.", static_cast<long long>(total));
    return true;
}

void LoadFallbackScene(AndroidAppState& state) {
    state.entities.clear();
    // Ground plane
    state.entities.push_back({{0.0f, -0.25f, 0.0f}, {0.0f, 0.0f, 0.0f}, {16.0f, 0.5f, 16.0f}, {0.22f, 0.25f, 0.30f}});
    // Central Pi accent cube
    state.entities.push_back({{0.0f, 1.0f, 0.0f}, {0.0f, 25.0f, 0.0f}, {1.6f, 1.6f, 1.6f}, {0.22f, 0.46f, 0.84f}});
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
    state.usingFallbackScene = false;

    AAssetManager* am = state.app->activity->assetManager;
    AAsset* asset = AAssetManager_open(am, "startup_scene.txt", AASSET_MODE_BUFFER);
    if (!asset) {
        LOGI("assets/startup_scene.txt not found — using fallback 3D scene.");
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
    Vec3 camEye{};
    Vec3 camTarget{};

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty()) continue;
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "E") {
            SceneEntity e{};
            if (ls >> e.pos.x >> e.pos.y >> e.pos.z
                   >> e.rotDeg.x >> e.rotDeg.y >> e.rotDeg.z
                   >> e.scale.x >> e.scale.y >> e.scale.z
                   >> e.color.x >> e.color.y >> e.color.z) {
                state.entities.push_back(e);
            }
        } else if (tag == "C" && !hasCamera) {
            if (ls >> camEye.x >> camEye.y >> camEye.z
                   >> camTarget.x >> camTarget.y >> camTarget.z) {
                hasCamera = true;
            }
        }
    }

    if (state.entities.empty()) {
        LOGI("startup_scene.txt contained 0 drawable entities — using fallback 3D scene.");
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
    LOGI("Loaded startup_scene.txt (%zu entities, camera=%d)", state.entities.size(), hasCamera ? 1 : 0);
}

bool InitEgl(AndroidAppState& state) {
    if (!state.app || !state.app->window) return false;

    state.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (state.display == EGL_NO_DISPLAY) {
        LOGE("eglGetDisplay failed.");
        return false;
    }
    if (!eglInitialize(state.display, nullptr, nullptr)) {
        LOGE("eglInitialize failed.");
        return false;
    }

    const EGLint attribs24[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_NONE
    };
    const EGLint attribs16[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_DEPTH_SIZE, 16,
        EGL_NONE
    };

    const EGLint attribsEs2_16[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_DEPTH_SIZE, 16,
        EGL_NONE
    };

    EGLConfig config{};
    EGLint numConfigs = 0;
    if (!eglChooseConfig(state.display, attribs24, &config, 1, &numConfigs) || numConfigs <= 0) {
        LOGI("EGL ES3 depth 24 unavailable, falling back to ES3 depth 16.");
        if (!eglChooseConfig(state.display, attribs16, &config, 1, &numConfigs) || numConfigs <= 0) {
            LOGI("EGL ES3 depth 16 unavailable, falling back to ES2 depth 16.");
            if (!eglChooseConfig(state.display, attribsEs2_16, &config, 1, &numConfigs) || numConfigs <= 0) {
                LOGE("eglChooseConfig failed for GLES3/GLES2.");
                return false;
            }
        }
    }

    EGLint visualFormat = 0;
    if (eglGetConfigAttrib(state.display, config, EGL_NATIVE_VISUAL_ID, &visualFormat)) {
        ANativeWindow_setBuffersGeometry(state.app->window, 0, 0, visualFormat);
    }

    state.surface = eglCreateWindowSurface(state.display, config, state.app->window, nullptr);
    if (state.surface == EGL_NO_SURFACE) {
        LOGE("eglCreateWindowSurface failed (err=0x%X).", eglGetError());
        return false;
    }

    const EGLint ctxAttribs3[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint ctxAttribs2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    state.context = eglCreateContext(state.display, config, EGL_NO_CONTEXT, ctxAttribs3);
    if (state.context == EGL_NO_CONTEXT) {
        LOGI("GLES3 context failed (err=0x%X), retrying with GLES2 context.", eglGetError());
        state.context = eglCreateContext(state.display, config, EGL_NO_CONTEXT, ctxAttribs2);
    }
    if (state.context == EGL_NO_CONTEXT) {
        LOGE("eglCreateContext failed (err=0x%X).", eglGetError());
        eglDestroySurface(state.display, state.surface);
        state.surface = EGL_NO_SURFACE;
        return false;
    }

    if (eglMakeCurrent(state.display, state.surface, state.surface, state.context) == EGL_FALSE) {
        LOGE("eglMakeCurrent failed (err=0x%X).", eglGetError());
        eglDestroyContext(state.display, state.context);
        eglDestroySurface(state.display, state.surface);
        state.context = EGL_NO_CONTEXT;
        state.surface = EGL_NO_SURFACE;
        return false;
    }

    eglQuerySurface(state.display, state.surface, EGL_WIDTH, &state.width);
    eglQuerySurface(state.display, state.surface, EGL_HEIGHT, &state.height);
    glViewport(0, 0, std::max(1, state.width), std::max(1, state.height));
    LOGI("EGL/GLES3 initialized (%dx%d): %s", state.width, state.height, glGetString(GL_RENDERER));

    if (!InitGlResources(state)) {
        LOGE("InitGlResources failed.");
        return false;
    }
    return true;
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

void RenderFrame(AndroidAppState& state) {
    if (state.display == EGL_NO_DISPLAY || state.surface == EGL_NO_SURFACE || !state.program) return;

    state.timeSec += 0.016f;
    glClearColor(0.24f, 0.36f, 0.56f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(std::max(1, state.width)) /
                         static_cast<float>(std::max(1, state.height));
    const Mat4 proj = Perspective(60.0f, aspect, 0.1f, 500.0f);

    const float cosP = std::cos(state.camPitch);
    const Vec3 eye{
        state.camTarget.x + state.camDistance * cosP * std::sin(state.camYaw),
        state.camTarget.y + state.camDistance * std::sin(state.camPitch),
        state.camTarget.z + state.camDistance * cosP * std::cos(state.camYaw)
    };
    const Mat4 view = LookAt(eye, state.camTarget, {0.0f, 1.0f, 0.0f});
    const Mat4 vp = Mul(proj, view);

    glUseProgram(state.program);
    glBindVertexArray(state.vao);
    glUniform3f(state.locLightDir, 0.45f, 0.85f, 0.35f);

    for (size_t i = 0; i < state.entities.size(); ++i) {
        const SceneEntity& e = state.entities[i];
        Vec3 rot = e.rotDeg;
        if (state.usingFallbackScene && i == 1) {
            rot.y = state.timeSec * 32.0f;
        }
        const Mat4 model = BuildModelMatrix(e.pos, rot, e.scale);
        const Mat4 mvp = Mul(vp, model);
        glUniformMatrix4fv(state.locMvp, 1, GL_FALSE, mvp.m);
        glUniformMatrix4fv(state.locModel, 1, GL_FALSE, model.m);
        glUniform3f(state.locColor, e.color.x, e.color.y, e.color.z);
        glDrawArrays(GL_TRIANGLES, 0, 36);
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
