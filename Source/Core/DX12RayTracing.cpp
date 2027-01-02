#include "Core/DX12RayTracing.hpp"

#ifdef _WIN32

#include "Core/Logger.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>

namespace Pi {

namespace {

using Microsoft::WRL::ComPtr;

// Heap slot layout
constexpr UINT kSlotTlasSrv          = 0;
constexpr UINT kSlotDepthSrv         = 1;
constexpr UINT kSlotInstColorsSrv    = 2;
constexpr UINT kSlotPrevShadowAoSrv  = 3;
constexpr UINT kSlotPrevReflSrv      = 4;
constexpr UINT kSlotShadowAoUav      = 5;
constexpr UINT kSlotReflUav          = 6;
constexpr UINT kSlotShadowAoSrv      = 7;
constexpr UINT kSlotReflSrv          = 8;
constexpr UINT kHeapCount            = 9;

struct alignas(256) RtCbData {
    DirectX::XMFLOAT4X4 invViewProj;
    std::array<float, 4> sunDirAndStrength;
    std::array<float, 4> cameraPosAndAoRadius;
    std::array<float, 4> screenAndInvScreen;
    std::array<float, 4> misc;
    std::array<float, 4> reflParams;
    std::array<float, 4> temporalParams;
};

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    return b;
}

D3D12_RESOURCE_BARRIER UavBarrier(ID3D12Resource* res) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    b.UAV.pResource = res;
    return b;
}

} // namespace

bool DX12RayTracing::CreateBuffer(uint64_t sizeBytes, D3D12_HEAP_TYPE heapType,
                                  D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES initState,
                                  ComPtr<ID3D12Resource>& outBuf) {
    if (!device5_ || sizeBytes == 0) return false;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = heapType;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = sizeBytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = flags;
    return SUCCEEDED(device5_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, initState, nullptr, IID_PPV_ARGS(&outBuf)));
}

bool DX12RayTracing::Initialize(ID3D12Device* device,
                                const void* csBytecode, size_t csSize,
                                const void* fullscreenVsSrc, size_t fullscreenVsLen,
                                const void* compositePsSrc, size_t compositePsLen,
                                std::string& outError) {
    Shutdown();
    if (!device) {
        outError = "Null D3D12 device.";
        return false;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 opts5{};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &opts5, sizeof(opts5))) ||
        opts5.RaytracingTier < D3D12_RAYTRACING_TIER_1_1) {
        supported_ = false;
        outError = "GPU does not support DXR Tier 1.1 inline ray tracing.";
        return false;
    }

    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&device5_)))) {
        supported_ = false;
        outError = "Failed to query ID3D12Device5.";
        return false;
    }

    supported_ = true;

    if (!csBytecode || csSize == 0) {
        outError = "DXR 1.1 compute shader bytecode missing (dxc.exe not found at configure time).";
        supported_ = false;
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.NumDescriptors = kHeapCount;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device5_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap_)))) {
        outError = "Failed to create DXR descriptor heap.";
        return false;
    }
    descriptorSize_ = device5_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // Compute root sig: b0 CBV, t0..t4 SRVs (table), u0..u1 UAVs (table)
    D3D12_DESCRIPTOR_RANGE srvRange{};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 5; // t0 TLAS, t1 Depth, t2 InstColors, t3 PrevShadowAo, t4 PrevRefl
    srvRange.BaseShaderRegister = 0;
    srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE uavRange{};
    uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    uavRange.NumDescriptors = 2; // u0 ShadowAo, u1 Refl
    uavRange.BaseShaderRegister = 0;
    uavRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &srvRange;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable.NumDescriptorRanges = 1;
    params[2].DescriptorTable.pDescriptorRanges = &uavRange;
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rsd{};
    rsd.NumParameters = 3;
    rsd.pParameters = params;

    ComPtr<ID3DBlob> sigBlob, errBlob;
    if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob))) {
        outError = "Failed to serialize DXR compute root signature.";
        return false;
    }
    if (FAILED(device5_->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                                             IID_PPV_ARGS(&computeRootSig_)))) {
        outError = "Failed to create DXR compute root signature.";
        return false;
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC cpd{};
    cpd.pRootSignature = computeRootSig_.Get();
    cpd.CS.pShaderBytecode = csBytecode;
    cpd.CS.BytecodeLength = csSize;
    if (FAILED(device5_->CreateComputePipelineState(&cpd, IID_PPV_ARGS(&computePso_)))) {
        outError = "Failed to create DXR 1.1 compute pipeline state.";
        return false;
    }

    // Composite root signature (t0 ShadowAo, t1 Refl)
    D3D12_DESCRIPTOR_RANGE compRange{};
    compRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    compRange.NumDescriptors = 2;
    compRange.BaseShaderRegister = 0;
    compRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER compParam{};
    compParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    compParam.DescriptorTable.NumDescriptorRanges = 1;
    compParam.DescriptorTable.pDescriptorRanges = &compRange;
    compParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC samp{};
    samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    samp.MaxLOD = D3D12_FLOAT32_MAX;
    samp.ShaderRegister = 0;
    samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC crsd{};
    crsd.NumParameters = 1;
    crsd.pParameters = &compParam;
    crsd.NumStaticSamplers = 1;
    crsd.pStaticSamplers = &samp;
    crsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    sigBlob.Reset();
    errBlob.Reset();
    if (FAILED(D3D12SerializeRootSignature(&crsd, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob))) {
        outError = "Failed to serialize DXR composite root signature.";
        return false;
    }
    if (FAILED(device5_->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                                             IID_PPV_ARGS(&compositeRootSig_)))) {
        outError = "Failed to create DXR composite root signature.";
        return false;
    }

    ComPtr<ID3DBlob> vsBlob, psBlob, psReflBlob;
    if (FAILED(D3DCompile(fullscreenVsSrc, fullscreenVsLen, "FullscreenVS.hlsl", nullptr, nullptr,
                          "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &errBlob))) {
        outError = "Failed to compile DXR composite VS.";
        return false;
    }
    if (FAILED(D3DCompile(compositePsSrc, compositePsLen, "RtCompositePS.hlsl", nullptr, nullptr,
                          "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &errBlob))) {
        outError = "Failed to compile DXR shadow/AO composite PS.";
        return false;
    }
    if (FAILED(D3DCompile(compositePsSrc, compositePsLen, "RtCompositePS.hlsl", nullptr, nullptr,
                          "PSReflMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psReflBlob, &errBlob))) {
        outError = "Failed to compile DXR reflection composite PS.";
        return false;
    }

    // Multiplicative Shadow/AO PSO
    D3D12_GRAPHICS_PIPELINE_STATE_DESC gpd{};
    gpd.pRootSignature = compositeRootSig_.Get();
    gpd.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    gpd.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    gpd.BlendState.RenderTarget[0].BlendEnable = TRUE;
    gpd.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_DEST_COLOR;
    gpd.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
    gpd.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    gpd.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ZERO;
    gpd.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
    gpd.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    gpd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    gpd.SampleMask = UINT_MAX;
    gpd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    gpd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    gpd.DepthStencilState.DepthEnable = FALSE;
    gpd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    gpd.NumRenderTargets = 1;
    gpd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
    gpd.SampleDesc.Count = 1;
    if (FAILED(device5_->CreateGraphicsPipelineState(&gpd, IID_PPV_ARGS(&compositePso_)))) {
        outError = "Failed to create DXR shadow/AO composite PSO.";
        return false;
    }

    // Alpha-blended hit-colored reflection PSO
    gpd.PS = {psReflBlob->GetBufferPointer(), psReflBlob->GetBufferSize()};
    gpd.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
    gpd.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    if (FAILED(device5_->CreateGraphicsPipelineState(&gpd, IID_PPV_ARGS(&reflCompositePso_)))) {
        outError = "Failed to create DXR reflection composite PSO.";
        return false;
    }

    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        if (!CreateBuffer(sizeof(RtCbData), D3D12_HEAP_TYPE_UPLOAD,
                          D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, rtCb_[i])) {
            outError = "Failed to create DXR constant buffer.";
            return false;
        }
        D3D12_RANGE rr{0, 0};
        if (FAILED(rtCb_[i]->Map(0, &rr, reinterpret_cast<void**>(&rtCbMapped_[i])))) {
            outError = "Failed to map DXR constant buffer.";
            return false;
        }
    }

    initialized_ = true;
    Logger::Instance().Info("DXR 1.1 hardware inline ray tracing (RayQuery: Shadows + AO + Reflections) enabled.");
    return true;
}

void DX12RayTracing::Shutdown() {
    ResetGeometryCache();
    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        if (rtCb_[i] && rtCbMapped_[i]) {
            rtCb_[i]->Unmap(0, nullptr);
            rtCbMapped_[i] = nullptr;
        }
        rtCb_[i].Reset();
        tlasResult_[i].Reset();
        tlasScratch_[i].Reset();
        instanceDescs_[i].Reset();
        instanceColors_[i].Reset();
        tlasResultSize_[i] = 0;
        tlasScratchSize_[i] = 0;
        instanceDescsSize_[i] = 0;
        instanceColorsSize_[i] = 0;
    }
    rtOutput_.Reset();
    rtReflOutput_.Reset();
    reflCompositePso_.Reset();
    compositePso_.Reset();
    compositeRootSig_.Reset();
    computePso_.Reset();
    computeRootSig_.Reset();
    heap_.Reset();
    device5_.Reset();
    width_ = 0;
    height_ = 0;
    initialized_ = false;
    supported_ = false;
    lastInstanceCount_ = 0;
}

void DX12RayTracing::ResetGeometryCache() {
    blasCache_.clear();
    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        retiredScratch_[i].clear();
    }
    lastInstanceCount_ = 0;
}

void DX12RayTracing::InvalidateBlas(uint64_t meshKey) {
    auto it = blasCache_.find(meshKey);
    if (it == blasCache_.end()) return;
    if (it->second.allowUpdate) {
        it->second.needsUpdate = true;
    } else {
        blasCache_.erase(it);
    }
}

bool DX12RayTracing::OnResize(uint32_t width, uint32_t height, std::string& outError) {
    if (!initialized_ || !device5_) return false;
    width = std::max(1u, width);
    height = std::max(1u, height);
    if (width_ == width && height_ == height && rtOutput_ && rtReflOutput_ &&
        rtHistoryShadowAo_ && rtHistoryRefl_) return true;

    rtOutput_.Reset();
    rtReflOutput_.Reset();
    rtHistoryShadowAo_.Reset();
    rtHistoryRefl_.Reset();
    hasHistory_ = false;

    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = width;
    rd.Height = height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R16G16_FLOAT;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    if (FAILED(device5_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                 IID_PPV_ARGS(&rtOutput_)))) {
        outError = "Failed to create DXR shadow/AO output texture.";
        return false;
    }

    rd.Flags = D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(device5_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr,
                                                 IID_PPV_ARGS(&rtHistoryShadowAo_)))) {
        outError = "Failed to create DXR shadow/AO history texture.";
        return false;
    }

    rd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (FAILED(device5_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                 IID_PPV_ARGS(&rtReflOutput_)))) {
        outError = "Failed to create DXR reflection output texture.";
        return false;
    }

    rd.Flags = D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(device5_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr,
                                                 IID_PPV_ARGS(&rtHistoryRefl_)))) {
        outError = "Failed to create DXR reflection history texture.";
        return false;
    }

    rtOutputState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    rtReflState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    rtHistoryShadowAoState_ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    rtHistoryReflState_ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    width_ = width;
    height_ = height;

    const D3D12_CPU_DESCRIPTOR_HANDLE base = heap_->GetCPUDescriptorHandleForHeapStart();
    auto slotCpu = [&](UINT idx) {
        D3D12_CPU_DESCRIPTOR_HANDLE h = base;
        h.ptr += static_cast<SIZE_T>(idx) * descriptorSize_;
        return h;
    };

    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = DXGI_FORMAT_R16G16_FLOAT;
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    device5_->CreateUnorderedAccessView(rtOutput_.Get(), nullptr, &uav, slotCpu(kSlotShadowAoUav));

    uav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    device5_->CreateUnorderedAccessView(rtReflOutput_.Get(), nullptr, &uav, slotCpu(kSlotReflUav));

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R16G16_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device5_->CreateShaderResourceView(rtHistoryShadowAo_.Get(), &srv, slotCpu(kSlotPrevShadowAoSrv));
    device5_->CreateShaderResourceView(rtOutput_.Get(), &srv, slotCpu(kSlotShadowAoSrv));

    srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    device5_->CreateShaderResourceView(rtHistoryRefl_.Get(), &srv, slotCpu(kSlotPrevReflSrv));
    device5_->CreateShaderResourceView(rtReflOutput_.Get(), &srv, slotCpu(kSlotReflSrv));
    return true;
}

bool DX12RayTracing::EnsureBlas(ID3D12GraphicsCommandList4* cmd4,
                                uint64_t meshKey,
                                ID3D12Resource* vertexBuffer,
                                uint32_t vertexCount,
                                uint32_t vertexStride,
                                ID3D12Resource* indexBuffer,
                                uint32_t indexCount,
                                uint32_t frameIndex,
                                bool dynamicMesh) {
    if (!initialized_ || !device5_ || !cmd4 || !vertexBuffer || !indexBuffer ||
        vertexCount == 0 || indexCount < 3 || meshKey == 0) {
        return false;
    }

    auto existingIt = blasCache_.find(meshKey);
    bool doUpdate = false;
    if (existingIt != blasCache_.end()) {
        if (!existingIt->second.needsUpdate) {
            return true;
        }
        if (existingIt->second.allowUpdate &&
            existingIt->second.vertexCount == vertexCount &&
            existingIt->second.indexCount == indexCount &&
            existingIt->second.result) {
            doUpdate = true;
        } else {
            blasCache_.erase(existingIt);
            existingIt = blasCache_.end();
        }
    }

    D3D12_RAYTRACING_GEOMETRY_DESC geom{};
    geom.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geom.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    geom.Triangles.VertexBuffer.StartAddress = vertexBuffer->GetGPUVirtualAddress();
    geom.Triangles.VertexBuffer.StrideInBytes = vertexStride;
    geom.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geom.Triangles.VertexCount = vertexCount;
    geom.Triangles.IndexBuffer = indexBuffer->GetGPUVirtualAddress();
    geom.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
    geom.Triangles.IndexCount = indexCount;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    if (doUpdate) {
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD |
                       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
    } else if (dynamicMesh) {
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
    } else {
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    }
    inputs.NumDescs = 1;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = &geom;

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pre{};
    device5_->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &pre);

    if (doUpdate) {
        ComPtr<ID3D12Resource> scratch;
        const uint64_t scratchBytes = std::max<uint64_t>(pre.UpdateScratchDataSizeInBytes, 256);
        if (!CreateBuffer(scratchBytes, D3D12_HEAP_TYPE_DEFAULT,
                          D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                          D3D12_RESOURCE_STATE_UNORDERED_ACCESS, scratch)) {
            return false;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc{};
        buildDesc.Inputs = inputs;
        buildDesc.SourceAccelerationStructureData = existingIt->second.result->GetGPUVirtualAddress();
        buildDesc.DestAccelerationStructureData = existingIt->second.result->GetGPUVirtualAddress();
        buildDesc.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
        cmd4->BuildRaytracingAccelerationStructure(&buildDesc, 0, nullptr);
        auto uavB = UavBarrier(existingIt->second.result.Get());
        cmd4->ResourceBarrier(1, &uavB);
        retiredScratch_[frameIndex % kMaxFramesInFlight].push_back(std::move(scratch));
        existingIt->second.needsUpdate = false;
        return true;
    }

    if (pre.ResultDataMaxSizeInBytes == 0) return false;

    BlasEntry entry{};
    entry.vertexCount = vertexCount;
    entry.indexCount = indexCount;
    entry.allowUpdate = dynamicMesh;
    entry.needsUpdate = false;
    ComPtr<ID3D12Resource> scratch;
    if (!CreateBuffer(pre.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                      D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                      D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, entry.result) ||
        !CreateBuffer(std::max<uint64_t>(pre.ScratchDataSizeInBytes, 256), D3D12_HEAP_TYPE_DEFAULT,
                      D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                      D3D12_RESOURCE_STATE_UNORDERED_ACCESS, scratch)) {
        return false;
    }

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc{};
    buildDesc.Inputs = inputs;
    buildDesc.DestAccelerationStructureData = entry.result->GetGPUVirtualAddress();
    buildDesc.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
    cmd4->BuildRaytracingAccelerationStructure(&buildDesc, 0, nullptr);

    auto uavB = UavBarrier(entry.result.Get());
    cmd4->ResourceBarrier(1, &uavB);

    retiredScratch_[frameIndex % kMaxFramesInFlight].push_back(std::move(scratch));
    blasCache_.emplace(meshKey, std::move(entry));
    return true;
}

bool DX12RayTracing::DispatchAndComposite(ID3D12GraphicsCommandList4* cmd4,
                                          const std::vector<RtInstanceDesc>& instances,
                                          ID3D12Resource* sceneDepth,
                                          D3D12_RESOURCE_STATES& sceneDepthState,
                                          ID3D12Resource* hdrColor,
                                          D3D12_RESOURCE_STATES& hdrColorState,
                                          D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv,
                                          const RtDispatchParams& params) {
    if (!initialized_ || !device5_ || !cmd4 || !sceneDepth || !hdrColor || instances.empty()) {
        lastInstanceCount_ = 0;
        return false;
    }

    const uint32_t fi = params.frameIndex % kMaxFramesInFlight;
    retiredScratch_[fi].clear();

    std::string resizeErr;
    if (!OnResize(params.width, params.height, resizeErr)) {
        return false;
    }

    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> descs;
    std::vector<std::array<float, 4>> colors;
    descs.reserve(instances.size());
    colors.reserve(instances.size());
    for (size_t i = 0; i < instances.size(); ++i) {
        const auto it = blasCache_.find(instances[i].meshKey);
        if (it == blasCache_.end() || !it->second.result) continue;

        D3D12_RAYTRACING_INSTANCE_DESC d{};
        const auto& m = instances[i].world;
        d.Transform[0][0] = m._11; d.Transform[0][1] = m._21; d.Transform[0][2] = m._31; d.Transform[0][3] = m._41;
        d.Transform[1][0] = m._12; d.Transform[1][1] = m._22; d.Transform[1][2] = m._32; d.Transform[1][3] = m._42;
        d.Transform[2][0] = m._13; d.Transform[2][1] = m._23; d.Transform[2][2] = m._33; d.Transform[2][3] = m._43;
        d.InstanceID = static_cast<UINT>(descs.size() & 0xFFFFFFu);
        d.InstanceMask = 0xFF;
        d.InstanceContributionToHitGroupIndex = 0;
        d.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
        d.AccelerationStructure = it->second.result->GetGPUVirtualAddress();
        descs.push_back(d);
        colors.push_back(instances[i].colorAndReflectivity);
    }

    lastInstanceCount_ = static_cast<uint32_t>(descs.size());
    if (descs.empty()) return false;

    const uint64_t descBytes = static_cast<uint64_t>(descs.size()) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
    if (descBytes > instanceDescsSize_[fi]) {
        instanceDescs_[fi].Reset();
        const uint64_t allocBytes = std::max<uint64_t>(descBytes, 4096);
        if (!CreateBuffer(allocBytes, D3D12_HEAP_TYPE_UPLOAD,
                          D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ,
                          instanceDescs_[fi])) {
            return false;
        }
        instanceDescsSize_[fi] = allocBytes;
    }

    const uint64_t colorBytes = static_cast<uint64_t>(colors.size()) * sizeof(std::array<float, 4>);
    if (colorBytes > instanceColorsSize_[fi]) {
        instanceColors_[fi].Reset();
        const uint64_t allocBytes = std::max<uint64_t>(colorBytes, 1024);
        if (!CreateBuffer(allocBytes, D3D12_HEAP_TYPE_UPLOAD,
                          D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ,
                          instanceColors_[fi])) {
            return false;
        }
        instanceColorsSize_[fi] = allocBytes;
    }

    void* mapped = nullptr;
    D3D12_RANGE rr{0, 0};
    if (FAILED(instanceDescs_[fi]->Map(0, &rr, &mapped))) return false;
    std::memcpy(mapped, descs.data(), static_cast<size_t>(descBytes));
    instanceDescs_[fi]->Unmap(0, nullptr);

    if (FAILED(instanceColors_[fi]->Map(0, &rr, &mapped))) return false;
    std::memcpy(mapped, colors.data(), static_cast<size_t>(colorBytes));
    instanceColors_[fi]->Unmap(0, nullptr);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
    inputs.NumDescs = static_cast<UINT>(descs.size());
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.InstanceDescs = instanceDescs_[fi]->GetGPUVirtualAddress();

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pre{};
    device5_->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &pre);
    if (pre.ResultDataMaxSizeInBytes == 0) return false;

    if (pre.ResultDataMaxSizeInBytes > tlasResultSize_[fi]) {
        tlasResult_[fi].Reset();
        const uint64_t alloc = std::max<uint64_t>(pre.ResultDataMaxSizeInBytes, 65536);
        if (!CreateBuffer(alloc, D3D12_HEAP_TYPE_DEFAULT,
                          D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                          D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
                          tlasResult_[fi])) {
            return false;
        }
        tlasResultSize_[fi] = alloc;
    }
    if (pre.ScratchDataSizeInBytes > tlasScratchSize_[fi]) {
        tlasScratch_[fi].Reset();
        const uint64_t alloc = std::max<uint64_t>(pre.ScratchDataSizeInBytes, 65536);
        if (!CreateBuffer(alloc, D3D12_HEAP_TYPE_DEFAULT,
                          D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                          D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                          tlasScratch_[fi])) {
            return false;
        }
        tlasScratchSize_[fi] = alloc;
    }

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasDesc{};
    tlasDesc.Inputs = inputs;
    tlasDesc.DestAccelerationStructureData = tlasResult_[fi]->GetGPUVirtualAddress();
    tlasDesc.ScratchAccelerationStructureData = tlasScratch_[fi]->GetGPUVirtualAddress();
    cmd4->BuildRaytracingAccelerationStructure(&tlasDesc, 0, nullptr);
    auto tlasBarrier = UavBarrier(tlasResult_[fi].Get());
    cmd4->ResourceBarrier(1, &tlasBarrier);

    const D3D12_CPU_DESCRIPTOR_HANDLE base = heap_->GetCPUDescriptorHandleForHeapStart();
    auto slotCpu = [&](UINT idx) {
        D3D12_CPU_DESCRIPTOR_HANDLE h = base;
        h.ptr += static_cast<SIZE_T>(idx) * descriptorSize_;
        return h;
    };

    // [0] TLAS SRV
    D3D12_SHADER_RESOURCE_VIEW_DESC tlasSrv{};
    tlasSrv.Format = DXGI_FORMAT_UNKNOWN;
    tlasSrv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
    tlasSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    tlasSrv.RaytracingAccelerationStructure.Location = tlasResult_[fi]->GetGPUVirtualAddress();
    device5_->CreateShaderResourceView(nullptr, &tlasSrv, slotCpu(kSlotTlasSrv));

    // [1] Depth R32_FLOAT SRV
    D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv{};
    depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
    depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    depthSrv.Texture2D.MipLevels = 1;
    device5_->CreateShaderResourceView(sceneDepth, &depthSrv, slotCpu(kSlotDepthSrv));

    // [2] Instance Colors StructuredBuffer<float4> SRV
    D3D12_SHADER_RESOURCE_VIEW_DESC colSrv{};
    colSrv.Format = DXGI_FORMAT_UNKNOWN;
    colSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    colSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    colSrv.Buffer.NumElements = static_cast<UINT>(colors.size());
    colSrv.Buffer.StructureByteStride = sizeof(std::array<float, 4>);
    device5_->CreateShaderResourceView(instanceColors_[fi].Get(), &colSrv, slotCpu(kSlotInstColorsSrv));

    RtCbData cb{};
    DirectX::XMStoreFloat4x4(&cb.invViewProj, params.invViewProj);
    cb.sunDirAndStrength = {params.sunDir[0], params.sunDir[1], params.sunDir[2], params.sunShadowStrength};
    cb.cameraPosAndAoRadius = {params.cameraPos[0], params.cameraPos[1], params.cameraPos[2], params.aoRadius};
    cb.screenAndInvScreen = {
        static_cast<float>(width_), static_cast<float>(height_),
        1.0f / static_cast<float>(width_), 1.0f / static_cast<float>(height_)
    };
    cb.misc = {params.aoStrength, static_cast<float>(params.frameIndex), params.normalBias, params.hasDirLight ? 1.0f : 0.0f};
    cb.reflParams = {
        params.reflectionsEnabled ? 1.0f : 0.0f,
        params.maxReflectionDist,
        params.reflectionStrength,
        static_cast<float>(colors.size())
    };
    cb.temporalParams = {
        std::clamp(params.temporalWeight, 0.0f, 0.95f),
        hasHistory_ ? 1.0f : 0.0f,
        0.0f,
        0.0f
    };
    std::memcpy(rtCbMapped_[fi], &cb, sizeof(cb));

    if (sceneDepthState != D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) {
        auto b = Transition(sceneDepth, sceneDepthState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        cmd4->ResourceBarrier(1, &b);
        sceneDepthState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    }
    D3D12_RESOURCE_BARRIER uavBs[2]{};
    UINT uavCount = 0;
    if (rtOutputState_ != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        uavBs[uavCount++] = Transition(rtOutput_.Get(), rtOutputState_, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        rtOutputState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }
    if (rtReflState_ != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        uavBs[uavCount++] = Transition(rtReflOutput_.Get(), rtReflState_, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        rtReflState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }
    if (uavCount > 0) cmd4->ResourceBarrier(uavCount, uavBs);

    ID3D12DescriptorHeap* heaps[1]{heap_.Get()};
    cmd4->SetDescriptorHeaps(1, heaps);
    cmd4->SetComputeRootSignature(computeRootSig_.Get());
    cmd4->SetPipelineState(computePso_.Get());

    auto slotGpu = [&](UINT idx) {
        D3D12_GPU_DESCRIPTOR_HANDLE h = heap_->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(idx) * descriptorSize_;
        return h;
    };

    cmd4->SetComputeRootConstantBufferView(0, rtCb_[fi]->GetGPUVirtualAddress());
    cmd4->SetComputeRootDescriptorTable(1, slotGpu(kSlotTlasSrv));      // t0..t2
    cmd4->SetComputeRootDescriptorTable(2, slotGpu(kSlotShadowAoUav));  // u0..u1
    cmd4->Dispatch((width_ + 7u) / 8u, (height_ + 7u) / 8u, 1u);

    D3D12_RESOURCE_BARRIER postBarriers[3]{
        Transition(rtOutput_.Get(), rtOutputState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        Transition(rtReflOutput_.Get(), rtReflState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        Transition(hdrColor, hdrColorState, D3D12_RESOURCE_STATE_RENDER_TARGET)
    };
    cmd4->ResourceBarrier(3, postBarriers);
    rtOutputState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    rtReflState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    hdrColorState = D3D12_RESOURCE_STATE_RENDER_TARGET;

    D3D12_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    D3D12_RECT sc{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    cmd4->RSSetViewports(1, &vp);
    cmd4->RSSetScissorRects(1, &sc);
    cmd4->OMSetRenderTargets(1, &hdrRtv, FALSE, nullptr);
    cmd4->SetGraphicsRootSignature(compositeRootSig_.Get());
    cmd4->SetGraphicsRootDescriptorTable(0, slotGpu(kSlotShadowAoSrv)); // t0..t1
    cmd4->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // 1) Multiplicative Shadow & AO
    cmd4->SetPipelineState(compositePso_.Get());
    cmd4->DrawInstanced(3, 1, 0, 0);

    // 2) Alpha-blended Hit-Colored Reflections
    if (params.reflectionsEnabled && reflCompositePso_) {
        cmd4->SetPipelineState(reflCompositePso_.Get());
        cmd4->DrawInstanced(3, 1, 0, 0);
    }

    // 3) Copy current outputs into history buffers for next frame temporal accumulation
    if (rtHistoryShadowAo_ && rtHistoryRefl_) {
        D3D12_RESOURCE_BARRIER copyPrep[4]{
            Transition(rtOutput_.Get(), rtOutputState_, D3D12_RESOURCE_STATE_COPY_SOURCE),
            Transition(rtReflOutput_.Get(), rtReflState_, D3D12_RESOURCE_STATE_COPY_SOURCE),
            Transition(rtHistoryShadowAo_.Get(), rtHistoryShadowAoState_, D3D12_RESOURCE_STATE_COPY_DEST),
            Transition(rtHistoryRefl_.Get(), rtHistoryReflState_, D3D12_RESOURCE_STATE_COPY_DEST)
        };
        cmd4->ResourceBarrier(4, copyPrep);
        cmd4->CopyResource(rtHistoryShadowAo_.Get(), rtOutput_.Get());
        cmd4->CopyResource(rtHistoryRefl_.Get(), rtReflOutput_.Get());
        D3D12_RESOURCE_BARRIER copyDone[4]{
            Transition(rtOutput_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            Transition(rtReflOutput_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            Transition(rtHistoryShadowAo_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            Transition(rtHistoryRefl_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
        };
        cmd4->ResourceBarrier(4, copyDone);
        rtOutputState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        rtReflState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        rtHistoryShadowAoState_ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        rtHistoryReflState_ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        hasHistory_ = true;
    }

    auto restoreHdr = Transition(hdrColor, hdrColorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    cmd4->ResourceBarrier(1, &restoreHdr);
    hdrColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    return true;
}

} // namespace Pi

#endif // _WIN32
