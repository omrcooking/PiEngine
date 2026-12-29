#pragma once

#ifdef _WIN32
#include <d3d12.h>
#endif
#include <cstdint>
#include <string>

namespace Pi {

enum class DlssMode : uint8_t {
    Off = 0,
    DLAA = 1,
    Quality = 2,
    Balanced = 3,
    Performance = 4,
    UltraPerformance = 5
};

inline const char* DlssModeName(DlssMode mode) {
    switch (mode) {
    case DlssMode::Off:              return "Off";
    case DlssMode::DLAA:             return "DLAA";
    case DlssMode::Quality:          return "Quality";
    case DlssMode::Balanced:         return "Balanced";
    case DlssMode::Performance:      return "Performance";
    case DlssMode::UltraPerformance: return "Ultra Performance";
    default:                         return "Off";
    }
}

class DLSSContext {
public:
    DLSSContext();
    ~DLSSContext();

    DLSSContext(const DLSSContext&) = delete;
    DLSSContext& operator=(const DLSSContext&) = delete;

#ifdef _WIN32
    bool Initialize(ID3D12Device* device, std::string& outStatus);
    void Shutdown(ID3D12Device* device);
#else
    bool Initialize(void*, std::string& outStatus) { outStatus = "NVIDIA DLSS requires Windows + DirectX 12."; return false; }
    void Shutdown(void*) {}
#endif

    bool IsSupported() const { return supported_; }
    bool IsFeatureReady() const { return featureHandle_ != nullptr; }
    const std::string& StatusMessage() const { return statusMessage_; }

    bool QueryOptimalRenderSize(
        uint32_t outputWidth,
        uint32_t outputHeight,
        DlssMode mode,
        uint32_t& outRenderWidth,
        uint32_t& outRenderHeight) const;

#ifdef _WIN32
    bool EnsureFeature(
        ID3D12GraphicsCommandList* cmdList,
        uint32_t renderWidth,
        uint32_t renderHeight,
        uint32_t outputWidth,
        uint32_t outputHeight,
        DlssMode mode,
        std::string& outError);

    void ReleaseFeature();

    bool Evaluate(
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
        bool resetHistory);
#else
    void ReleaseFeature() {}
#endif

private:
    bool initialized_ = false;
    bool supported_ = false;
    std::string statusMessage_ = "Not initialized";

    void* ngxParams_ = nullptr;
    void* featureHandle_ = nullptr;

    uint32_t featRenderW_ = 0;
    uint32_t featRenderH_ = 0;
    uint32_t featOutW_ = 0;
    uint32_t featOutH_ = 0;
    DlssMode featMode_ = DlssMode::Off;
};

} // namespace Pi
