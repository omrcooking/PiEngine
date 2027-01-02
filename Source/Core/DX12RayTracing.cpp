#include "Core/DX12RayTracing.hpp"

#ifdef _WIN32

#include "Core/Logger.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>

namespace Pi {

namespace {

using Microsoft::WRL::ComPtr;

struct alignas(256) RtCbData {
    DirectX::XMFLOAT4X4 invViewProj;
    std::array<float, 4> sunDirAndStrength;
    std::array<float, 4> cameraPosAndAoRadius;
    std::array<float, 4> screenAndInvScreen;
    std::array<float, 4> misc;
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

    // Descriptor heap: [0] TLAS SRV, [1] Depth SRV, [2] RtOut UAV, [3] RtOut SRV
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.NumDescriptors = 4;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device5_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap_)))) {
        outError = "Failed to create DXR descriptor heap.";
        return false;
    }
    descriptorSize_ = device5_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // Compute root signature: b0 CBV, t0 TLAS SRV, t1 Depth SRV, u0 Out UAV
    D3D12_DESCRIPTOR_RANGE ranges[3]{};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = 1;
    ranges[0].BaseShaderRegister = 0; // t0
    ranges[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[1].NumDescriptors = 1;
    ranges[1].BaseShaderRegister = 1; // t1
    ranges[1].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[2].NumDescriptors = 1;
    ranges[2].BaseShaderRegister = 0; // u0
    ranges[2].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER params[4]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &ranges[0];
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable.NumDescriptorRanges = 1;
    params[2].DescriptorTable.pDescriptorRanges = &ranges[1];
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[3].DescriptorTable.NumDescriptorRanges = 1;
    params[3].DescriptorTable.pDescriptorRanges = &ranges[2];
    params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rsd{};
    rsd.NumParameters = 4;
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

    // Composite root signature & PSO (fullscreen multiplicative blend onto hdrColor)
    D3D12_DESCRIPTOR_RANGE compRange{};
    compRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    compRange.NumDescriptors = 1;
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

    ComPtr<ID3DBlob> vsBlob, psBlob;
    if (FAILED(D3DCompile(fullscreenVsSrc, fullscreenVsLen, "FullscreenVS.hlsl", nullptr, nullptr,
                          "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &errBlob))) {
        outError = "Failed to compile DXR composite VS.";
        return false;
    }
    if (FAILED(D3DCompile(compositePsSrc, compositePsLen, "RtCompositePS.hlsl", nullptr, nullptr,
                          "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &errBlob))) {
        outError = "Failed to compile DXR composite PS.";
        return false;
    }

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
        outError = "Failed to create DXR composite PSO.";
        return false;
    }

    // Per-frame constant buffers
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
    Logger::Instance().Info("DXR 1.1 hardware inline ray tracing (RayQuery) enabled.");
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
        tlasResultSize_[i] = 0;
        tlasScratchSize_[i] = 0;
        instanceDescsSize_[i] = 0;
    }
    rtOutput_.Reset();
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

bool DX12RayTracing::OnResize(uint32_t width, uint32_t height, std::string& outError) {
    if (!initialized_ || !device5_) return false;
    width = std::max(1u, width);
    height = std::max(1u, height);
    if (width_ == width && height_ == height && rtOutput_) return true;

    rtOutput_.Reset();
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
    rtOutputState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    width_ = width;
    height_ = height;

    // Update UAV (slot 2) and SRV (slot 3) descriptors
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = heap_->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += static_cast<SIZE_T>(2) * descriptorSize_;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = DXGI_FORMAT_R16G16_FLOAT;
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    device5_->CreateUnorderedAccessView(rtOutput_.Get(), nullptr, &uav, cpu);

    cpu.ptr += descriptorSize_;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R16G16_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device5_->CreateShaderResourceView(rtOutput_.Get(), &srv, cpu);
    return true;
}

bool DX12RayTracing::EnsureBlas(ID3D12GraphicsCommandList4* cmd4,
                                uint64_t meshKey,
                                ID3D12Resource* vertexBuffer,
                                uint32_t vertexCount,
                                uint32_t vertexStride,
                                ID3D12Resource* indexBuffer,
                                uint32_t indexCount,
                                uint32_t frameIndex) {
    if (!initialized_ || !device5_ || !cmd4 || !vertexBuffer || !indexBuffer ||
        vertexCount == 0 || indexCount < 3 || meshKey == 0) {
        return false;
    }
    if (blasCache_.find(meshKey) != blasCache_.end()) {
        return true;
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
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = 1;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = &geom;

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pre{};
    device5_->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &pre);
    if (pre.ResultDataMaxSizeInBytes == 0) return false;

    BlasEntry entry{};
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
    // Safe to free scratch buffers from this frame slot (fence already waited by caller).
    retiredScratch_[fi].clear();

    std::string resizeErr;
    if (!OnResize(params.width, params.height, resizeErr)) {
        return false;
    }

    // Gather valid D3D12_RAYTRACING_INSTANCE_DESC array
    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> descs;
    descs.reserve(instances.size());
    for (size_t i = 0; i < instances.size(); ++i) {
        const auto it = blasCache_.find(instances[i].meshKey);
        if (it == blasCache_.end() || !it->second.result) continue;

        D3D12_RAYTRACING_INSTANCE_DESC d{};
        // DirectXMath stores row-major; DXR expects 3x4 row-major transform where column 3 is translation.
        const auto& m = instances[i].world;
        d.Transform[0][0] = m._11; d.Transform[0][1] = m._21; d.Transform[0][2] = m._31; d.Transform[0][3] = m._41;
        d.Transform[1][0] = m._12; d.Transform[1][1] = m._22; d.Transform[1][2] = m._32; d.Transform[1][3] = m._42;
        d.Transform[2][0] = m._13; d.Transform[2][1] = m._23; d.Transform[2][2] = m._33; d.Transform[2][3] = m._43;
        d.InstanceID = static_cast<UINT>(i & 0xFFFFFFu);
        d.InstanceMask = 0xFF;
        d.InstanceContributionToHitGroupIndex = 0;
        d.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
        d.AccelerationStructure = it->second.result->GetGPUVirtualAddress();
        descs.push_back(d);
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

    void* mappedDescs = nullptr;
    D3D12_RANGE rr{0, 0};
    if (FAILED(instanceDescs_[fi]->Map(0, &rr, &mappedDescs))) return false;
    std::memcpy(mappedDescs, descs.data(), static_cast<size_t>(descBytes));
    instanceDescs_[fi]->Unmap(0, nullptr);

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

    // Update descriptors: [0] TLAS SRV, [1] Depth R32_FLOAT SRV
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = heap_->GetCPUDescriptorHandleForHeapStart();
    D3D12_SHADER_RESOURCE_VIEW_DESC tlasSrv{};
    tlasSrv.Format = DXGI_FORMAT_UNKNOWN;
    tlasSrv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
    tlasSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    tlasSrv.RaytracingAccelerationStructure.Location = tlasResult_[fi]->GetGPUVirtualAddress();
    device5_->CreateShaderResourceView(nullptr, &tlasSrv, cpu);

    cpu.ptr += descriptorSize_;
    D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv{};
    depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
    depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    depthSrv.Texture2D.MipLevels = 1;
    device5_->CreateShaderResourceView(sceneDepth, &depthSrv, cpu);

    // Upload CB
    RtCbData cb{};
    DirectX::XMStoreFloat4x4(&cb.invViewProj, params.invViewProj);
    cb.sunDirAndStrength = {params.sunDir[0], params.sunDir[1], params.sunDir[2], params.sunShadowStrength};
    cb.cameraPosAndAoRadius = {params.cameraPos[0], params.cameraPos[1], params.cameraPos[2], params.aoRadius};
    cb.screenAndInvScreen = {
        static_cast<float>(width_), static_cast<float>(height_),
        1.0f / static_cast<float>(width_), 1.0f / static_cast<float>(height_)
    };
    cb.misc = {params.aoStrength, static_cast<float>(params.frameIndex), params.normalBias, params.hasDirLight ? 1.0f : 0.0f};
    std::memcpy(rtCbMapped_[fi], &cb, sizeof(cb));

    // Barrier resources for compute dispatch
    if (sceneDepthState != D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) {
        auto b = Transition(sceneDepth, sceneDepthState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        cmd4->ResourceBarrier(1, &b);
        sceneDepthState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    }
    if (rtOutputState_ != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        auto b = Transition(rtOutput_.Get(), rtOutputState_, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cmd4->ResourceBarrier(1, &b);
        rtOutputState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }

    ID3D12DescriptorHeap* heaps[1]{heap_.Get()};
    cmd4->SetDescriptorHeaps(1, heaps);
    cmd4->SetComputeRootSignature(computeRootSig_.Get());
    cmd4->SetPipelineState(computePso_.Get());

    D3D12_GPU_DESCRIPTOR_HANDLE gpu = heap_->GetGPUDescriptorHandleForHeapStart();
    cmd4->SetComputeRootConstantBufferView(0, rtCb_[fi]->GetGPUVirtualAddress());
    cmd4->SetComputeRootDescriptorTable(1, gpu); // t0 TLAS
    gpu.ptr += descriptorSize_;
    cmd4->SetComputeRootDescriptorTable(2, gpu); // t1 Depth
    gpu.ptr += descriptorSize_;
    cmd4->SetComputeRootDescriptorTable(3, gpu); // u0 Output

    cmd4->Dispatch((width_ + 7u) / 8u, (height_ + 7u) / 8u, 1u);

    // Composite ray-traced shadow & AO onto hdrColor via multiplicative blend
    D3D12_RESOURCE_BARRIER postBarriers[2]{
        Transition(rtOutput_.Get(), rtOutputState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        Transition(hdrColor, hdrColorState, D3D12_RESOURCE_STATE_RENDER_TARGET)
    };
    cmd4->ResourceBarrier(2, postBarriers);
    rtOutputState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    hdrColorState = D3D12_RESOURCE_STATE_RENDER_TARGET;

    D3D12_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    D3D12_RECT sc{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    cmd4->RSSetViewports(1, &vp);
    cmd4->RSSetScissorRects(1, &sc);
    cmd4->OMSetRenderTargets(1, &hdrRtv, FALSE, nullptr);
    cmd4->SetGraphicsRootSignature(compositeRootSig_.Get());
    cmd4->SetPipelineState(compositePso_.Get());

    D3D12_GPU_DESCRIPTOR_HANDLE outSrvGpu = heap_->GetGPUDescriptorHandleForHeapStart();
    outSrvGpu.ptr += static_cast<SIZE_T>(3) * descriptorSize_;
    cmd4->SetGraphicsRootDescriptorTable(0, outSrvGpu);
    cmd4->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd4->DrawInstanced(3, 1, 0, 0);

    // Restore hdrColor back to PIXEL_SHADER_RESOURCE
    auto restoreHdr = Transition(hdrColor, hdrColorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    cmd4->ResourceBarrier(1, &restoreHdr);
    hdrColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    return true;
}

} // namespace Pi

#endif // _WIN32
