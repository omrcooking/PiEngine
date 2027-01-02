#include "Core/RenderDocHook.hpp"

#include "renderdoc_app.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace Pi {

namespace {
RENDERDOC_API_1_1_2* gRdocApi = nullptr;
bool gTriedInit = false;
}

bool RenderDocHook::Initialize() {
    if (gTriedInit) return gRdocApi != nullptr;
    gTriedInit = true;

    pRENDERDOC_GetAPI getApi = nullptr;
#ifdef _WIN32
    if (HMODULE mod = GetModuleHandleA("renderdoc.dll")) {
        getApi = reinterpret_cast<pRENDERDOC_GetAPI>(GetProcAddress(mod, "RENDERDOC_GetAPI"));
    }
#else
    if (void* mod = dlopen("librenderdoc.so", RTLD_NOW | RTLD_NOLOAD)) {
        getApi = reinterpret_cast<pRENDERDOC_GetAPI>(dlsym(mod, "RENDERDOC_GetAPI"));
    }
#endif
    if (!getApi) return false;

    const int ok = getApi(eRENDERDOC_API_Version_1_1_2, reinterpret_cast<void**>(&gRdocApi));
    if (ok != 1) {
        gRdocApi = nullptr;
        return false;
    }
    return true;
}

bool RenderDocHook::IsAttached() {
    return Initialize();
}

bool RenderDocHook::TriggerCapture() {
    if (!Initialize()) return false;
    gRdocApi->TriggerCapture();
    return true;
}

} // namespace Pi
