#include "Core/DLSSContext.hpp"
#include "Core/EngineVersion.hpp"
#include "Core/Logger.hpp"

#ifdef _WIN32
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_d3d.h>

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>

namespace Pi {

namespace {

constexpr const char* kPiEngineProjectId = "a0f57b54-1daf-4934-90ae-c4035c19df04";

std::string NgxResStr(NVSDK_NGX_Result r) {
    const wchar_t* ws = GetNGXResultAsString(r);
    if (!ws) {
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(r));
        return buf;
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return "NGX_Error";
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring GetExeDirW() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0) return L".";
    return std::filesystem::path(std::wstring(buf, len)).parent_path().wstring();
}

NVSDK_NGX_PerfQuality_Value MapDlssMode(DlssMode mode) {
    switch (mode) {
    case DlssMode::DLAA:             return NVSDK_NGX_PerfQuality_Value_DLAA;
    case DlssMode::Quality:          return NVSDK_NGX_PerfQuality_Value_MaxQuality;
    case DlssMode::Balanced:         return NVSDK_NGX_PerfQuality_Value_Balanced;
    case DlssMode::Performance:      return NVSDK_NGX_PerfQuality_Value_MaxPerf;
    case DlssMode::UltraPerformance: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
    default:                         return NVSDK_NGX_PerfQuality_Value_MaxQuality;
    }
}

} // namespace

DLSSContext::DLSSContext() = default;

DLSSContext::~DLSSContext() {
    ReleaseFeature();
}

bool DLSSContext::Initialize(ID3D12Device* device, std::string& outStatus) {
    if (!device) {
        statusMessage_ = "Invalid D3D12 device";
        outStatus = statusMessage_;
        return false;
    }
    if (initialized_) {
        outStatus = statusMessage_;
        return supported_;
    }

    const std::wstring exeDir = GetExeDirW();
    std::error_code ec;
    const std::filesystem::path dlssDllPath = std::filesystem::path(exeDir) / L"nvngx_dlss.dll";
    if (!std::filesystem::exists(dlssDllPath, ec) || ec) {
        statusMessage_ = "nvngx_dlss.dll not found next to the executable. Place nvngx_dlss.dll beside PiEngine.exe to enable NVIDIA DLSS.";
        outStatus = statusMessage_;
        Logger::Instance().Warn(statusMessage_);
        return false;
    }

    const wchar_t* searchPaths[]{exeDir.c_str()};

    NVSDK_NGX_FeatureCommonInfo commonInfo{};
    commonInfo.PathListInfo.Path = searchPaths;
    commonInfo.PathListInfo.Length = 1;

    NVSDK_NGX_Result res = NVSDK_NGX_D3D12_Init_with_ProjectID(
        kPiEngineProjectId,
        NVSDK_NGX_ENGINE_TYPE_CUSTOM,
        PI_ENGINE_VERSION_STRING,
        exeDir.c_str(),
        device,
        &commonInfo);

    if (NVSDK_NGX_FAILED(res)) {
        statusMessage_ = "DLSS NGX init failed: " + NgxResStr(res);
        outStatus = statusMessage_;
        Logger::Instance().Warn(statusMessage_);
        return false;
    }

    initialized_ = true;

    NVSDK_NGX_Parameter* params = nullptr;
    res = NVSDK_NGX_D3D12_GetCapabilityParameters(&params);
    if (NVSDK_NGX_FAILED(res) || !params) {
        statusMessage_ = "DLSS capability query failed: " + NgxResStr(res);
        outStatus = statusMessage_;
        Logger::Instance().Warn(statusMessage_);
        return false;
    }
    ngxParams_ = params;

    int dlssAvailable = 0;
    const NVSDK_NGX_Result availRes = params->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &dlssAvailable);
    if (NVSDK_NGX_FAILED(availRes) || !dlssAvailable) {
        statusMessage_ = "DLSS Super Resolution unavailable on this GPU/driver (" + NgxResStr(availRes) + ")";
        outStatus = statusMessage_;
        Logger::Instance().Warn(statusMessage_);
        return false;
    }

    supported_ = true;
    statusMessage_ = "NVIDIA DLSS Super Resolution ready";
    outStatus = statusMessage_;
    Logger::Instance().Info(statusMessage_);
    return true;
}

void DLSSContext::Shutdown(ID3D12Device* device) {
    ReleaseFeature();
    if (ngxParams_) {
        NVSDK_NGX_D3D12_DestroyParameters(static_cast<NVSDK_NGX_Parameter*>(ngxParams_));
        ngxParams_ = nullptr;
    }
    if (initialized_) {
        NVSDK_NGX_D3D12_Shutdown1(device);
        initialized_ = false;
    }
    supported_ = false;
}

bool DLSSContext::QueryOptimalRenderSize(
    uint32_t outputWidth,
    uint32_t outputHeight,
    DlssMode mode,
    uint32_t& outRenderWidth,
    uint32_t& outRenderHeight) const {
    outRenderWidth = std::max(1u, outputWidth);
    outRenderHeight = std::max(1u, outputHeight);
    if (!supported_ || !ngxParams_ || mode == DlssMode::Off) {
        return false;
    }

    unsigned int optW = 0, optH = 0;
    unsigned int maxW = 0, maxH = 0;
    unsigned int minW = 0, minH = 0;
    float sharpness = 0.0f;

    const NVSDK_NGX_Result res = NGX_DLSS_GET_OPTIMAL_SETTINGS(
        static_cast<NVSDK_NGX_Parameter*>(ngxParams_),
        outputWidth,
        outputHeight,
        MapDlssMode(mode),
        &optW, &optH,
        &maxW, &maxH,
        &minW, &minH,
        &sharpness);

    if (NVSDK_NGX_FAILED(res) || optW == 0 || optH == 0) {
        return false;
    }

    outRenderWidth = std::max(1u, static_cast<uint32_t>(optW));
    outRenderHeight = std::max(1u, static_cast<uint32_t>(optH));
    return true;
}

bool DLSSContext::EnsureFeature(
    ID3D12GraphicsCommandList* cmdList,
    uint32_t renderWidth,
    uint32_t renderHeight,
    uint32_t outputWidth,
    uint32_t outputHeight,
    DlssMode mode,
    std::string& outError) {
    if (!supported_ || !ngxParams_ || mode == DlssMode::Off) {
        return false;
    }

    if (featureHandle_ &&
        featRenderW_ == renderWidth && featRenderH_ == renderHeight &&
        featOutW_ == outputWidth && featOutH_ == outputHeight &&
        featMode_ == mode) {
        return true;
    }

    ReleaseFeature();

    NVSDK_NGX_DLSS_Create_Params createParams{};
    createParams.Feature.InWidth = renderWidth;
    createParams.Feature.InHeight = renderHeight;
    createParams.Feature.InTargetWidth = outputWidth;
    createParams.Feature.InTargetHeight = outputHeight;
    createParams.Feature.InPerfQualityValue = MapDlssMode(mode);
    createParams.InFeatureCreateFlags =
        NVSDK_NGX_DLSS_Feature_Flags_IsHDR |
        NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
    createParams.InEnableOutputSubrects = false;

    NVSDK_NGX_Handle* handle = nullptr;
    const NVSDK_NGX_Result res = NGX_D3D12_CREATE_DLSS_EXT(
        cmdList,
        1,
        1,
        &handle,
        static_cast<NVSDK_NGX_Parameter*>(ngxParams_),
        &createParams);

    if (NVSDK_NGX_FAILED(res) || !handle) {
        outError = "DLSS CreateFeature failed: " + NgxResStr(res);
        Logger::Instance().Error(outError);
        return false;
    }

    featureHandle_ = handle;
    featRenderW_ = renderWidth;
    featRenderH_ = renderHeight;
    featOutW_ = outputWidth;
    featOutH_ = outputHeight;
    featMode_ = mode;

    Logger::Instance().Info(
        std::string("DLSS feature created: ") + DlssModeName(mode) + " (" +
        std::to_string(renderWidth) + "x" + std::to_string(renderHeight) + " -> " +
        std::to_string(outputWidth) + "x" + std::to_string(outputHeight) + ")");
    return true;
}

void DLSSContext::ReleaseFeature() {
    if (featureHandle_) {
        NVSDK_NGX_D3D12_ReleaseFeature(static_cast<NVSDK_NGX_Handle*>(featureHandle_));
        featureHandle_ = nullptr;
    }
    featRenderW_ = featRenderH_ = featOutW_ = featOutH_ = 0;
    featMode_ = DlssMode::Off;
}

bool DLSSContext::Evaluate(
    ID3D12GraphicsCommandList* cmdList,
    ID3D12Resource* colorIn,
    ID3D12Resource* depthIn,
    ID3D12Resource* motionVectorsIn,
    ID3D12Resource* colorOut,
    uint32_t renderWidth,
    uint32_t renderHeight,
    float jitterX,
    float jitterY,
    float deltaTimeMs,
    bool resetHistory) {
    if (!featureHandle_ || !ngxParams_ || !colorIn || !depthIn || !motionVectorsIn || !colorOut) {
        return false;
    }

    NVSDK_NGX_D3D12_DLSS_Eval_Params evalParams{};
    evalParams.Feature.pInColor = colorIn;
    evalParams.Feature.pInOutput = colorOut;
    evalParams.Feature.InSharpness = 0.0f;
    evalParams.pInDepth = depthIn;
    evalParams.pInMotionVectors = motionVectorsIn;
    evalParams.InJitterOffsetX = jitterX;
    evalParams.InJitterOffsetY = jitterY;
    evalParams.InRenderSubrectDimensions = {renderWidth, renderHeight};
    evalParams.InReset = resetHistory ? 1 : 0;
    evalParams.InMVScaleX = static_cast<float>(renderWidth);
    evalParams.InMVScaleY = static_cast<float>(renderHeight);
    evalParams.InPreExposure = 1.0f;
    evalParams.InExposureScale = 1.0f;
    evalParams.InFrameTimeDeltaInMsec = std::clamp(deltaTimeMs, 1.0f, 100.0f);

    const NVSDK_NGX_Result res = NGX_D3D12_EVALUATE_DLSS_EXT(
        cmdList,
        static_cast<NVSDK_NGX_Handle*>(featureHandle_),
        static_cast<NVSDK_NGX_Parameter*>(ngxParams_),
        &evalParams);

    if (NVSDK_NGX_FAILED(res)) {
        Logger::Instance().Error("DLSS Evaluate failed: " + NgxResStr(res));
        return false;
    }
    return true;
}

} // namespace Pi
#else
namespace Pi {
DLSSContext::DLSSContext() = default;
DLSSContext::~DLSSContext() = default;
bool DLSSContext::QueryOptimalRenderSize(uint32_t outW, uint32_t outH, DlssMode, uint32_t& rw, uint32_t& rh) const {
    rw = outW; rh = outH; return false;
}
} // namespace Pi
#endif
