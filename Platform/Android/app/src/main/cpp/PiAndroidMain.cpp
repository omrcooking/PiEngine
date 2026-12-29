// Pi Engine Android NativeActivity Runtime Entry Point (EGL / GLES3 + Vulkan-ready)
// Extracts encrypted assets/game.pak from APK into internalDataPath and runs the frame loop.

#include <android/asset_manager.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PiEngine", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PiEngine", __VA_ARGS__)

namespace {

struct AndroidAppState {
    android_app* app = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    int32_t width = 0;
    int32_t height = 0;
    bool animating = false;
    bool pakExtracted = false;
    std::string pakDiskPath;
    float timeSec = 0.0f;
};

bool ExtractGamePak(AndroidAppState& state) {
    if (state.pakExtracted || !state.app || !state.app->activity) return state.pakExtracted;
    AAssetManager* am = state.app->activity->assetManager;
    AAsset* asset = AAssetManager_open(am, "game.pak", AASSET_MODE_STREAMING);
    if (!asset) {
        LOGE("assets/game.pak not found inside APK.");
        return false;
    }
    const char* dataDir = state.app->activity->internalDataPath;
    state.pakDiskPath = std::string(dataDir ? dataDir : "/data/local/tmp") + "/game.pak";
    FILE* out = std::fopen(state.pakDiskPath.c_str(), "wb");
    if (!out) {
        AAsset_close(asset);
        LOGE("Failed to open destination: %s", state.pakDiskPath.c_str());
        return false;
    }
    std::vector<char> buf(65536);
    int readBytes = 0;
    size_t total = 0;
    while ((readBytes = AAsset_read(asset, buf.data(), buf.size())) > 0) {
        std::fwrite(buf.data(), 1, static_cast<size_t>(readBytes), out);
        total += static_cast<size_t>(readBytes);
    }
    std::fclose(out);
    AAsset_close(asset);
    state.pakExtracted = true;
    LOGI("Extracted game.pak (%zu bytes) to %s", total, state.pakDiskPath.c_str());
    return true;
}

bool InitEgl(AndroidAppState& state) {
    const EGLint attribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_BLUE_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_RED_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_NONE
    };
    state.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (state.display == EGL_NO_DISPLAY) return false;
    eglInitialize(state.display, nullptr, nullptr);

    EGLConfig config{};
    EGLint numConfigs = 0;
    if (!eglChooseConfig(state.display, attribs, &config, 1, &numConfigs) || numConfigs <= 0) {
        LOGE("eglChooseConfig failed for GLES3.");
        return false;
    }
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    state.surface = eglCreateWindowSurface(state.display, config, state.app->window, nullptr);
    state.context = eglCreateContext(state.display, config, EGL_NO_CONTEXT, ctxAttribs);
    if (eglMakeCurrent(state.display, state.surface, state.surface, state.context) == EGL_FALSE) {
        LOGE("eglMakeCurrent failed.");
        return false;
    }
    eglQuerySurface(state.display, state.surface, EGL_WIDTH, &state.width);
    eglQuerySurface(state.display, state.surface, EGL_HEIGHT, &state.height);
    glViewport(0, 0, state.width, state.height);
    LOGI("EGL/GLES3 initialized (%dx%d): %s", state.width, state.height, glGetString(GL_RENDERER));
    return true;
}

void TermEgl(AndroidAppState& state) {
    if (state.display != EGL_NO_DISPLAY) {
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

void HandleAppCmd(android_app* app, int32_t cmd) {
    auto* state = static_cast<AndroidAppState*>(app->userData);
    if (!state) return;
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        if (app->window) {
            ExtractGamePak(*state);
            if (InitEgl(*state)) state->animating = true;
        }
        break;
    case APP_CMD_TERM_WINDOW:
        TermEgl(*state);
        break;
    case APP_CMD_GAINED_FOCUS:
        if (state->display != EGL_NO_DISPLAY) state->animating = true;
        break;
    case APP_CMD_LOST_FOCUS:
        state->animating = false;
        break;
    default:
        break;
    }
}

int32_t HandleInputEvent(android_app*, AInputEvent* event) {
    if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION) {
        const float x = AMotionEvent_getX(event, 0);
        const float y = AMotionEvent_getY(event, 0);
        (void)x; (void)y;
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
        const int timeout = state.animating ? 0 : -1;
        while (ALooper_pollOnce(timeout, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested) {
                TermEgl(state);
                return;
            }
        }
        if (state.animating && state.display != EGL_NO_DISPLAY) {
            state.timeSec += 0.016f;
            const float pulse = 0.06f + 0.03f * std::sin(state.timeSec * 1.4f);
            glClearColor(0.05f, 0.07f + pulse * 0.5f, 0.14f + pulse, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            eglSwapBuffers(state.display, state.surface);
        }
    }
}
