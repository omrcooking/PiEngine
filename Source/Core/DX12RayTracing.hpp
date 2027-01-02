#pragma once

#ifdef _WIN32

#include <DirectXMath.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

struct RtInstanceDesc {
    uint64_t meshKey = 0;
    DirectX::XMFLOAT4X4 world{};
    std::array<float, 4> colorAndReflectivity{0.75f, 0.75f, 0.75f, 0.25f}; // rgb linear albedo, a reflectivity
};

struct RtDispatchParams {
    DirectX::XMMATRIX invViewProj{};
    std::array<float, 3> cameraPos{0.0f, 0.0f, 0.0f};
    std::array<float, 3> sunDir{0.4f, 0.8f, 0.4f};
    bool hasDirLight = true;
    float sunShadowStrength = 0.50f;
    float aoStrength = 0.55f;
    float aoRadius = 2.5f;
    float normalBias = 0.04f;
    bool reflectionsEnabled = true;
    float reflectionStrength = 0.45f;
    float maxReflectionDist = 180.0f;
    float temporalWeight = 0.78f;
    uint32_t width = 1;
    uint32_t height = 1;
    uint32_t frameIndex = 0;
};

class DX12RayTracing {
public:
    bool Initialize(ID3D12Device* device,
                    const void* csBytecode, size_t csSize,
                    const void* fullscreenVsSrc, size_t fullscreenVsLen,
                    const void* compositePsSrc, size_t compositePsLen,
                    std::string& outError);

    void Shutdown();
    void ResetGeometryCache();
    void InvalidateBlas(uint64_t meshKey);
    bool OnResize(uint32_t width, uint32_t height, std::string& outError);

    bool IsSupported() const { return supported_; }
    bool IsReady() const { return supported_ && initialized_; }
    uint32_t BlasCount() const { return static_cast<uint32_t>(blasCache_.size()); }
    uint32_t LastInstanceCount() const { return lastInstanceCount_; }

    // Ensures a real DXR BLAS exists for the given mesh GPU buffers.
    // dynamicMesh=true builds with ALLOW_UPDATE so InvalidateBlas triggers in-place PERFORM_UPDATE.
    bool EnsureBlas(ID3D12GraphicsCommandList4* cmd4,
                    uint64_t meshKey,
                    ID3D12Resource* vertexBuffer,
                    uint32_t vertexCount,
                    uint32_t vertexStride,
                    ID3D12Resource* indexBuffer,
                    uint32_t indexCount,
                    uint32_t frameIndex,
                    bool dynamicMesh = false);

    // Builds per-frame TLAS, dispatches RayQuery CS, and composites shadow/AO + reflections onto hdrColor.
    bool DispatchAndComposite(ID3D12GraphicsCommandList4* cmd4,
                              const std::vector<RtInstanceDesc>& instances,
                              ID3D12Resource* sceneDepth,
                              D3D12_RESOURCE_STATES& sceneDepthState,
                              ID3D12Resource* hdrColor,
                              D3D12_RESOURCE_STATES& hdrColorState,
                              D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv,
                              const RtDispatchParams& params);

private:
    struct BlasEntry {
        Microsoft::WRL::ComPtr<ID3D12Resource> result;
        uint32_t vertexCount = 0;
        uint32_t indexCount = 0;
        bool allowUpdate = false;
        bool needsUpdate = false;
    };

    bool CreateBuffer(uint64_t sizeBytes, D3D12_HEAP_TYPE heapType,
                      D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES initState,
                      Microsoft::WRL::ComPtr<ID3D12Resource>& outBuf);

    Microsoft::WRL::ComPtr<ID3D12Device5> device5_;
    bool supported_ = false;
    bool initialized_ = false;

    // [0]=TLAS SRV, [1]=Depth SRV, [2]=InstColors SRV, [3]=PrevShadowAo SRV, [4]=PrevRefl SRV,
    // [5]=ShadowAo UAV, [6]=Refl UAV, [7]=ShadowAo SRV, [8]=Refl SRV
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_;
    UINT descriptorSize_ = 0;

    Microsoft::WRL::ComPtr<ID3D12RootSignature> computeRootSig_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> computePso_;

    Microsoft::WRL::ComPtr<ID3D12RootSignature> compositeRootSig_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> compositePso_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> reflCompositePso_;

    Microsoft::WRL::ComPtr<ID3D12Resource> rtOutput_;
    D3D12_RESOURCE_STATES rtOutputState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    Microsoft::WRL::ComPtr<ID3D12Resource> rtReflOutput_;
    D3D12_RESOURCE_STATES rtReflState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    Microsoft::WRL::ComPtr<ID3D12Resource> rtHistoryShadowAo_;
    D3D12_RESOURCE_STATES rtHistoryShadowAoState_ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<ID3D12Resource> rtHistoryRefl_;
    D3D12_RESOURCE_STATES rtHistoryReflState_ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    bool hasHistory_ = false;
    uint32_t width_ = 0;
    uint32_t height_ = 0;

    static constexpr uint32_t kMaxFramesInFlight = 3;
    std::unordered_map<uint64_t, BlasEntry> blasCache_;
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> retiredScratch_[kMaxFramesInFlight];

    Microsoft::WRL::ComPtr<ID3D12Resource> tlasResult_[kMaxFramesInFlight];
    Microsoft::WRL::ComPtr<ID3D12Resource> tlasScratch_[kMaxFramesInFlight];
    Microsoft::WRL::ComPtr<ID3D12Resource> instanceDescs_[kMaxFramesInFlight];
    Microsoft::WRL::ComPtr<ID3D12Resource> instanceColors_[kMaxFramesInFlight];
    uint64_t tlasResultSize_[kMaxFramesInFlight]{};
    uint64_t tlasScratchSize_[kMaxFramesInFlight]{};
    uint64_t instanceDescsSize_[kMaxFramesInFlight]{};
    uint64_t instanceColorsSize_[kMaxFramesInFlight]{};

    Microsoft::WRL::ComPtr<ID3D12Resource> rtCb_[kMaxFramesInFlight];
    uint8_t* rtCbMapped_[kMaxFramesInFlight]{};

    uint32_t lastInstanceCount_ = 0;
};

} // namespace Pi

#endif // _WIN32
