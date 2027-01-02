#include "Core/DX12Renderer.hpp"
#ifdef _WIN32
#include "Core/ConsoleVars.hpp"
#include "Core/DX12RayTracing.hpp"
#include "Core/DX12Shaders.hpp"
#if defined(PI_HAS_DXC_DXIL) && PI_HAS_DXC_DXIL
#include "DX12RayTracingCS.hpp"
#endif
#include "Core/FontAtlas.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Logger.hpp"
#include "Core/Mesh.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/Parci.hpp"
#include "Core/Spline.hpp"
#include "Core/TimeOfDay.hpp"

#include <DirectXMath.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Pi {

namespace {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kFrameCount = 3;
constexpr uint32_t kShadowMapSize = 2048;
constexpr uint32_t kMaxSrvSlots = 256;

constexpr uint32_t kSrvWhiteSlot = 0;
constexpr uint32_t kSrvFontAtlasSlot = 1;
constexpr uint32_t kSrvFlatNormalSlot = 2;
constexpr uint32_t kSrvShadowMapSlot = 3;
constexpr uint32_t kSrvReflectionSlot = 4;
constexpr uint32_t kSrvHdrColorSlot = 5;
constexpr uint32_t kSrvDlssOutputSlot = 6;
constexpr uint32_t kSrvBloomASlot = 7;
constexpr uint32_t kSrvBloomBSlot = 8;
constexpr uint32_t kSrvMirrorSlot = 9;
constexpr uint32_t kSrvFirstUserTextureSlot = 10;

constexpr uint32_t kAuxRtvHdrMsaa = 0;
constexpr uint32_t kAuxRtvHdr = 1;
constexpr uint32_t kAuxRtvMotion = 2;
constexpr uint32_t kAuxRtvReflection = 3;
constexpr uint32_t kAuxRtvBloomA = 4;
constexpr uint32_t kAuxRtvBloomB = 5;
constexpr uint32_t kAuxRtvMirror = 6;
constexpr uint32_t kAuxRtvCount = 7;

constexpr uint32_t kDsvScene = 0;
constexpr uint32_t kDsvShadow = 1;
constexpr uint32_t kDsvReflection = 2;
constexpr uint32_t kDsvMirror = 3;
constexpr uint32_t kDsvCount = 4;

constexpr uint32_t kMaxHudVertices = 65536;
constexpr uint32_t kMaxDebugLineVertices = 32768;
constexpr uint32_t kRainDropCount = 5000;
constexpr uint32_t kRainVertexCount = kRainDropCount * 2;
constexpr uint32_t kGrassBladeCount = 60000;
constexpr uint32_t kGrassVertexCount = kGrassBladeCount * 3;
constexpr uint32_t kMirrorWidth = 512;
constexpr uint32_t kMirrorHeight = 288;
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

std::string HrToHex(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return std::string(buf);
}

std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), size, nullptr, nullptr);
    return out;
}

const char* FeatureLevelName(D3D_FEATURE_LEVEL level) {
    switch (level) {
    case D3D_FEATURE_LEVEL_12_2: return "12.2";
    case D3D_FEATURE_LEVEL_12_1: return "12.1";
    case D3D_FEATURE_LEVEL_12_0: return "12.0";
    case D3D_FEATURE_LEVEL_11_1: return "11.1";
    case D3D_FEATURE_LEVEL_11_0: return "11.0";
    default:                     return "Unknown";
    }
}

constexpr uint32_t Align256(size_t size) {
    return static_cast<uint32_t>((size + 255u) & ~255u);
}

float Halton(uint32_t index, uint32_t base) {
    float f = 1.0f;
    float r = 0.0f;
    while (index > 0) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
        index /= base;
    }
    return r;
}

D3D12_RESOURCE_BARRIER MakeTransition(
    ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,
    D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    return barrier;
}

D3D12_HEAP_PROPERTIES MakeHeapProps(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES props{};
    props.Type = type;
    props.CreationNodeMask = 1;
    props.VisibleNodeMask = 1;
    return props;
}

D3D12_RESOURCE_DESC MakeBufferDesc(UINT64 sizeInBytes) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = sizeInBytes;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return desc;
}

struct alignas(16) FrameConstants {
    DirectX::XMFLOAT4X4 viewProj;
    DirectX::XMFLOAT4X4 prevViewProj;
    DirectX::XMFLOAT4X4 lightViewProj;
    DirectX::XMFLOAT4X4 reflectionViewProj;
    DirectX::XMFLOAT4 cameraPos;
    DirectX::XMFLOAT4 sunDirAndIntensity;
    DirectX::XMFLOAT4 sunColorAndAmbient;
    DirectX::XMFLOAT4 backgroundColor;
    DirectX::XMFLOAT4 shadowParams; // x=enabled, y=strength, z=invSize, w=isReflectionPass
    DirectX::XMFLOAT4 postParams;   // x=bloomEnabled, y=bloomThreshold, z=bloomIntensity, w=acesEnabled
    DirectX::XMFLOAT4 renderParams; // x=exposure, y=planarReflEnabled, z=jitterX, w=jitterY
    DirectX::XMFLOAT4 lightMeta;    // x=localLightCount (0..8)
    std::array<DirectX::XMFLOAT4, 8> lightPosRange;
    std::array<DirectX::XMFLOAT4, 8> lightColorInt;
    std::array<DirectX::XMFLOAT4, 8> lightDirCone;
};

struct alignas(16) ObjectConstants {
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4X4 normalMatrix;
    DirectX::XMFLOAT4X4 prevWorld;
    DirectX::XMFLOAT4 baseColorAndRoughness;
    DirectX::XMFLOAT4 materialParams;  // x=metallic, y=selected, z=useAlbedo, w=useNormal
    DirectX::XMFLOAT4 materialFlags2;  // x=useRoughness, y=useAO, z=noiseStrength, w=noiseScale
    DirectX::XMFLOAT4 emissiveAndInt;  // xyz=emissiveColor(lin), w=emissiveIntensity
    DirectX::XMFLOAT4 sssColorAndStr;  // xyz=sssColor(lin), w=sssStrength
    DirectX::XMFLOAT4 reflectParams;   // x=planarReflective, y=reflectivity, z=isDlss, w=unused
    DirectX::XMFLOAT4 waterParams;     // x=isWater, y=waveSpeed, z=waveScale, w=waveStrength
};
static_assert(sizeof(ObjectConstants) <= 512, "ObjectConstants <= 512");

struct alignas(16) LineConstants {
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4 tintColor;
};

struct alignas(16) PostConstants {
    DirectX::XMFLOAT4 params0;        // x=mode, y=bloomThreshold, z=bloomIntensity, w=acesEnabled
    DirectX::XMFLOAT4 params1;        // x=exposure, y=invW, z=invH, w=bloomEnabled
    DirectX::XMFLOAT4 params2;        // x=radialBlur, y=chromatic, z=vignette, w=mirrorFlip
    DirectX::XMFLOAT4 gradeParams;    // x=saturation, y=contrast, z=temperature, w=vignetteIntensity
    DirectX::XMFLOAT4 sunShaftParams; // xy=sunScreenUv, z=strength, w=decay
    DirectX::XMFLOAT4 postFxExtra;    // x=fxaaEnabled, y=lensFlareIntensity, z=autoExposureEnabled, w=paniniStrength
    DirectX::XMFLOAT4 screenParams;   // x=invFullW, y=invFullH, z=ssrStrength, w=vignetteOverride
};
static_assert(sizeof(PostConstants) <= 256, "PostConstants must fit within 256-byte CB stride");
static_assert(sizeof(FrameConstants) <= Align256(sizeof(FrameConstants)), "FrameConstants alignment check");

struct alignas(16) SkyConstants {
    DirectX::XMFLOAT4X4 invViewProj;
    DirectX::XMFLOAT4 sunDirAndIntensity;
    DirectX::XMFLOAT4 horizonAndFog;
    DirectX::XMFLOAT4 sunColor;
    DirectX::XMFLOAT4 cloudParams0; // x=coverage, y=density, z=altitude, w=timeSec
    DirectX::XMFLOAT4 cloudParams1; // x=windSpeed, y=cloudsEnabled, z=skyEnabled, w=quality
    DirectX::XMFLOAT4 cameraPos;    // xyz=camPos
};

struct alignas(16) ParticleConstants {
    DirectX::XMFLOAT4X4 viewProj;
    DirectX::XMFLOAT4 softFloor; // x=floorY, y=enabled, z=fadeWidth, w=0
};

struct alignas(16) RainConstants {
    DirectX::XMFLOAT4X4 viewProj;
    DirectX::XMFLOAT4 camAndTime;
    DirectX::XMFLOAT4 rainParams;
};

struct RainVertex {
    float x, y, z;
    float endFlag;
};

struct alignas(16) GrassConstants {
    DirectX::XMFLOAT4X4 viewProj;
    DirectX::XMFLOAT4 camAndTime;
    DirectX::XMFLOAT4 sunDirAndInt;
    DirectX::XMFLOAT4 sunColorAndFog;
    DirectX::XMFLOAT4 fogColor;
    DirectX::XMFLOAT4 maskParams;
    DirectX::XMFLOAT4 heightParams;
    std::array<DirectX::XMFLOAT4, 16> stamps;
    std::array<DirectX::XMFLOAT4, 16> stampDirs;
};

struct GrassVertex {
    float rx, ry, rz;
    float bx, by, bz;
    float cr, cg, cb;
};

struct GrassStamp {
    float x = 0.0f, z = 0.0f, radius = 1.0f, strength = 0.0f;
    float dx = 0.0f, dz = 1.0f;
};

struct MirrorViewState {
    bool enabled = false;
    std::array<float, 3> eyePos{0.0f, 1.5f, 0.0f};
    std::array<float, 3> targetPos{0.0f, 1.2f, -10.0f};
    float rectX = 0.0f, rectY = 0.0f, rectW = 240.0f, rectH = 72.0f;
    std::vector<std::string> excludeNames;
};

struct HudVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
    float mode;
};

constexpr const char* kLineShaderSource = R"HLSL(
cbuffer FrameCB : register(b0)
{
    row_major float4x4 gViewProj;
    row_major float4x4 gPrevViewProj;
    row_major float4x4 gLightViewProj;
    row_major float4x4 gReflectionViewProj;
    float4 gCameraPos;
    float4 gSunDirAndIntensity;
    float4 gSunColorAndAmbient;
    float4 gBackgroundColor;
    float4 gShadowParams;
    float4 gPostParams;
    float4 gRenderParams;
};

cbuffer LineCB : register(b1)
{
    row_major float4x4 gWorld;
    float4 gTintColor;
};

struct VSInput { float3 position : POSITION; float3 color : COLOR; };
struct PSInput { float4 position : SV_POSITION; float3 color : COLOR; };
struct PSOut   { float4 color : SV_TARGET0; float2 motion : SV_TARGET1; };

PSInput VSMain(VSInput input)
{
    PSInput o;
    float4 wp = mul(float4(input.position, 1.0), gWorld);
    o.position = mul(wp, gViewProj);
    o.color = input.color * gTintColor.rgb;
    return o;
}

PSOut PSMain(PSInput input)
{
    PSOut o;
    o.color = float4(pow(max(input.color, 0.0), 2.2), 1.0);
    o.motion = float2(0.0, 0.0);
    return o;
}
)HLSL";

constexpr const char* kHudShaderSource = R"HLSL(
Texture2D gAtlas : register(t0);
SamplerState gLinearClamp : register(s0);

struct VSInput { float2 pos : POSITION; float2 uv : TEXCOORD; float4 color : COLOR; float mode : TEXCOORD1; };
struct PSInput { float4 pos : SV_POSITION; float2 uv : TEXCOORD; float4 color : COLOR; float mode : TEXCOORD1; };

PSInput VSMain(VSInput input)
{
    PSInput o;
    o.pos = float4(input.pos, 0.0, 1.0);
    o.uv = input.uv;
    o.color = input.color;
    o.mode = input.mode;
    return o;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    if (input.mode > 1.5)
    {
        return gAtlas.Sample(gLinearClamp, input.uv) * input.color;
    }
    if (input.mode > 0.5)
    {
        float rawAlpha = gAtlas.Sample(gLinearClamp, input.uv).r;
        float alpha = pow(saturate(rawAlpha), 0.86);
        return float4(input.color.rgb, input.color.a * alpha);
    }
    return input.color;
}
)HLSL";

struct GpuMesh {
    ComPtr<ID3D12Resource> vertexBuffer;
    ComPtr<ID3D12Resource> indexBuffer;
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    D3D12_INDEX_BUFFER_VIEW ibv{};
    uint32_t indexCount = 0;
    std::array<float, 3> boundsMin{-0.5f, -0.5f, -0.5f};
    std::array<float, 3> boundsMax{0.5f, 0.5f, 0.5f};
};

struct DeformableGpuMesh {
    std::string sourcePath;
    std::vector<MeshVertex> origVertices;
    std::vector<MeshVertex> curVertices;
    std::vector<uint32_t> indices;
    GpuMesh gpu{};
    uint8_t* vbMapped = nullptr;
};

struct GpuLineBuffer {
    ComPtr<ID3D12Resource> vertexBuffer;
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    uint32_t vertexCount = 0;
};

struct GpuTexture {
    ComPtr<ID3D12Resource> resource;
    uint32_t srvSlot = 0;
};

std::mutex gShaderCacheMutex;
std::string gShaderCacheAppName = "PiEngine";
std::string gShaderCacheCustomDir;

std::string SanitizeAppFolderName(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c < 32 || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            out.push_back('_');
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '\t')) out.erase(out.begin());
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '.')) out.pop_back();
    return out.empty() ? std::string("PiEngine") : out;
}

std::filesystem::path GetShaderCacheDir() {
    std::string customDir;
    std::string appFolder;
    {
        std::lock_guard<std::mutex> lock(gShaderCacheMutex);
        customDir = gShaderCacheCustomDir;
        appFolder = gShaderCacheAppName;
    }
    std::filesystem::path base;
    if (!customDir.empty()) {
        base = std::filesystem::path(std::u8string_view(
            reinterpret_cast<const char8_t*>(customDir.data()), customDir.size()));
    } else {
#ifdef _WIN32
        wchar_t* localApp = nullptr;
        size_t len = 0;
        if (_wdupenv_s(&localApp, &len, L"LOCALAPPDATA") == 0 && localApp && localApp[0] != L'\0') {
            base = std::filesystem::path(localApp) / std::filesystem::path(std::u8string_view(
                reinterpret_cast<const char8_t*>(appFolder.data()), appFolder.size())) / L"ShaderCache";
        }
        if (localApp) std::free(localApp);
#else
        if (const char* localApp = std::getenv("LOCALAPPDATA"); localApp && localApp[0] != '\0') {
            base = std::filesystem::path(localApp) / appFolder / "ShaderCache";
        }
#endif
        if (base.empty()) {
            std::error_code ec;
            base = std::filesystem::temp_directory_path(ec) / std::filesystem::path(std::u8string_view(
                reinterpret_cast<const char8_t*>(appFolder.data()), appFolder.size())) / "ShaderCache";
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    return base;
}

uint64_t HashShaderKey(const char* source, const char* entryPoint, const char* target, UINT flags) {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](const void* data, size_t len) {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < len; ++i) {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    };
    const char verTag[] = "PI_DXBC_CACHE_V1";
    mix(verTag, sizeof(verTag));
    mix(entryPoint, std::strlen(entryPoint) + 1);
    mix(target, std::strlen(target) + 1);
    mix(&flags, sizeof(flags));
    mix(source, std::strlen(source));
    return h;
}

struct ShaderJob { const char* src; const char* entry; const char* target; };
constexpr size_t kShaderJobCount = 21;

const std::array<ShaderJob, kShaderJobCount>& GetShaderJobs() {
    static const std::array<ShaderJob, kShaderJobCount> kJobs{{
        {kShadowShaderSource,       "VSMain", "vs_5_0"}, // 0: shVS
        {kMeshShaderSource,         "VSMain", "vs_5_0"}, // 1: meshVS
        {kMeshShaderSource,         "PSMain", "ps_5_0"}, // 2: meshPS
        {kLineShaderSource,         "VSMain", "vs_5_0"}, // 3: lineVS
        {kLineShaderSource,         "PSMain", "ps_5_0"}, // 4: linePS
        {kInfiniteGridShaderSource, "VSMain", "vs_5_0"}, // 5: igVS
        {kInfiniteGridShaderSource, "PSMain", "ps_5_0"}, // 6: igPS
        {kFullscreenVsSource,       "VSMain", "vs_5_0"}, // 7: fsVS
        {kPostProcessPsSource,      "PSMain", "ps_5_0"}, // 8: postPS
        {kSkyShaderSource,          "VSMain", "vs_5_0"}, // 9: skyVS
        {kSkyShaderSource,          "PSMain", "ps_5_0"}, // 10: skyPS
        {kParticleShaderSource,     "VSMain", "vs_5_0"}, // 11: ptVS
        {kParticleShaderSource,     "PSMain", "ps_5_0"}, // 12: ptPS
        {kRainShaderSource,         "VSMain", "vs_5_0"}, // 13: rnVS
        {kRainShaderSource,         "PSMain", "ps_5_0"}, // 14: rnPS
        {kGrassShaderSource,        "VSMain", "vs_5_0"}, // 15: grVS
        {kGrassShaderSource,        "PSMain", "ps_5_0"}, // 16: grPS
        {kHudShaderSource,          "VSMain", "vs_5_0"}, // 17: hudVS
        {kHudShaderSource,          "PSMain", "ps_5_0"}, // 18: hudPS
        {kSpriteShaderSource,       "VSMain", "vs_5_0"}, // 19: spVS
        {kSpriteShaderSource,       "PSMain", "ps_5_0"}, // 20: spPS
    }};
    return kJobs;
}

UINT DefaultShaderCompileFlags() {
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
    return flags;
}

std::filesystem::path ShaderCacheFilePath(const char* source, const char* entryPoint, const char* target, UINT flags) {
    const uint64_t key = HashShaderKey(source, entryPoint, target, flags);
    char hexName[32]{};
    std::snprintf(hexName, sizeof(hexName), "%016llx.dxbc", static_cast<unsigned long long>(key));
    return GetShaderCacheDir() / hexName;
}

bool CompileShader(const char* source, const char* entryPoint, const char* target,
                   ComPtr<ID3DBlob>& outBlob, std::string& outError, bool* outFromCache = nullptr) {
    const UINT flags = DefaultShaderCompileFlags();
    if (outFromCache) *outFromCache = false;

    // Persistent DXBC disk cache so subsequent launches load shaders in < 1 ms instead of recompiling.
    const std::filesystem::path cachePath = ShaderCacheFilePath(source, entryPoint, target, flags);
    {
        std::error_code ec;
        if (std::filesystem::exists(cachePath, ec) && std::filesystem::file_size(cachePath, ec) >= 32) {
            std::ifstream in(cachePath, std::ios::binary | std::ios::ate);
            if (in.is_open()) {
                const std::streamsize sz = in.tellg();
                if (sz > 0) {
                    ComPtr<ID3DBlob> cachedBlob;
                    if (SUCCEEDED(D3DCreateBlob(static_cast<SIZE_T>(sz), &cachedBlob))) {
                        in.seekg(0, std::ios::beg);
                        if (in.read(static_cast<char*>(cachedBlob->GetBufferPointer()), sz)) {
                            outBlob = std::move(cachedBlob);
                            if (outFromCache) *outFromCache = true;
                            return true;
                        }
                    }
                }
            }
        }
    }

    ComPtr<ID3DBlob> errorBlob;
    const HRESULT hr = D3DCompile(source, std::strlen(source), nullptr, nullptr, nullptr,
        entryPoint, target, flags, 0, &outBlob, &errorBlob);
    if (FAILED(hr)) {
        outError = std::string("HLSL compile failed (") + entryPoint + ", " + target + "): ";
        if (errorBlob) outError.append(static_cast<const char*>(errorBlob->GetBufferPointer()), errorBlob->GetBufferSize());
        else outError += HrToHex(hr);
        return false;
    }

    // Atomic cache write (.tmp -> .dxbc) so parallel threads never read partial blobs.
    if (outBlob && outBlob->GetBufferSize() > 0) {
        std::error_code ec;
        std::filesystem::path tmpPath = cachePath;
        tmpPath += L".tmp." + std::to_wstring(GetCurrentThreadId());
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (out.is_open()) {
            out.write(static_cast<const char*>(outBlob->GetBufferPointer()),
                      static_cast<std::streamsize>(outBlob->GetBufferSize()));
            out.close();
            if (!std::filesystem::exists(cachePath, ec)) {
                std::filesystem::rename(tmpPath, cachePath, ec);
            }
            if (std::filesystem::exists(tmpPath, ec)) {
                std::filesystem::remove(tmpPath, ec);
            }
        }
    }
    return true;
}

DirectX::XMFLOAT3 SrgbToLinear(const std::array<float, 3>& c) {
    return {
        std::pow(std::clamp(c[0], 0.0f, 1.0f), 2.2f),
        std::pow(std::clamp(c[1], 0.0f, 1.0f), 2.2f),
        std::pow(std::clamp(c[2], 0.0f, 1.0f), 2.2f)
    };
}

DirectX::XMMATRIX BuildEntityWorldMatrix(const TransformComponent& t) {
    const auto S = DirectX::XMMatrixScaling(t.scale[0], t.scale[1], t.scale[2]);
    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
        t.rotationDeg[0] * kDegToRad,
        t.rotationDeg[1] * kDegToRad,
        t.rotationDeg[2] * kDegToRad);
    const auto T = DirectX::XMMatrixTranslation(t.position[0], t.position[1], t.position[2]);
    return S * R * T;
}

DirectX::XMMATRIX GetEntityWorldMatrix(const Scene& scene, const Entity& entity) {
    if (entity.parentId == 0) {
        return BuildEntityWorldMatrix(entity.transform);
    }
    const std::array<float, 16> m = scene.ComputeWorldMatrix(entity.id);
    const DirectX::XMFLOAT4X4 mf(m.data());
    return DirectX::XMLoadFloat4x4(&mf);
}

TransformComponent GetEntityWorldTransform(const Scene& scene, const Entity& entity) {
    if (entity.parentId == 0) {
        return entity.transform;
    }
    return scene.ComputeWorldTransform(entity.id);
}

struct Frustum {
    // Plane equation: dot(normal, p) + d >= 0 means inside.
    std::array<DirectX::XMFLOAT4, 6> planes{};

    static Frustum FromViewProj(const DirectX::XMMATRIX& vp) {
        DirectX::XMFLOAT4X4 m{};
        DirectX::XMStoreFloat4x4(&m, vp);
        // Columns for row-vector clip = v * M
        const float c0[4]{m._11, m._21, m._31, m._41};
        const float c1[4]{m._12, m._22, m._32, m._42};
        const float c2[4]{m._13, m._23, m._33, m._43};
        const float c3[4]{m._14, m._24, m._34, m._44};

        auto normPlane = [](float a, float b, float c, float d) -> DirectX::XMFLOAT4 {
            const float len = std::sqrt(a * a + b * b + c * c);
            if (len < 1e-6f) return {0.0f, 0.0f, 0.0f, 1.0f};
            const float inv = 1.0f / len;
            return {a * inv, b * inv, c * inv, d * inv};
        };

        Frustum f;
        f.planes[0] = normPlane(c3[0] + c0[0], c3[1] + c0[1], c3[2] + c0[2], c3[3] + c0[3]); // Left
        f.planes[1] = normPlane(c3[0] - c0[0], c3[1] - c0[1], c3[2] - c0[2], c3[3] - c0[3]); // Right
        f.planes[2] = normPlane(c3[0] + c1[0], c3[1] + c1[1], c3[2] + c1[2], c3[3] + c1[3]); // Bottom
        f.planes[3] = normPlane(c3[0] - c1[0], c3[1] - c1[1], c3[2] - c1[2], c3[3] - c1[3]); // Top
        f.planes[4] = normPlane(c2[0],         c2[1],         c2[2],         c2[3]);         // Near (LH 0..1)
        f.planes[5] = normPlane(c3[0] - c2[0], c3[1] - c2[1], c3[2] - c2[2], c3[3] - c2[3]); // Far
        return f;
    }

    bool IntersectsSphere(const std::array<float, 3>& center, float radius) const {
        for (const auto& p : planes) {
            const float dist = p.x * center[0] + p.y * center[1] + p.z * center[2] + p.w;
            if (dist < -radius) {
                return false;
            }
        }
        return true;
    }
};

void ComputeEntityBoundingSphere(
    const Entity& entity,
    const TransformComponent& worldTf,
    const GpuMesh* mesh,
    std::array<float, 3>& outCenter,
    float& outRadius) {
    std::array<float, 3> bmin{-0.5f, -0.5f, -0.5f};
    std::array<float, 3> bmax{ 0.5f,  0.5f,  0.5f};
    if (entity.primitive == PrimitiveType::Plane) {
        bmin = {-0.5f, -0.05f, -0.5f};
        bmax = { 0.5f,  0.05f,  0.5f};
    } else if (entity.primitive == PrimitiveType::CustomMesh && mesh) {
        bmin = mesh->boundsMin;
        bmax = mesh->boundsMax;
    }
    const float sx = std::fabs(worldTf.scale[0]);
    const float sy = std::fabs(worldTf.scale[1]);
    const float sz = std::fabs(worldTf.scale[2]);
    const float lx = 0.5f * (bmin[0] + bmax[0]) * worldTf.scale[0];
    const float ly = 0.5f * (bmin[1] + bmax[1]) * worldTf.scale[1];
    const float lz = 0.5f * (bmin[2] + bmax[2]) * worldTf.scale[2];
    outCenter = {
        worldTf.position[0] + lx,
        worldTf.position[1] + ly,
        worldTf.position[2] + lz
    };
    const float hx = 0.5f * (bmax[0] - bmin[0]) * sx;
    const float hy = 0.5f * (bmax[1] - bmin[1]) * sy;
    const float hz = 0.5f * (bmax[2] - bmin[2]) * sz;
    outRadius = std::sqrt(hx * hx + hy * hy + hz * hz);
}

} // namespace

struct DX12Renderer::Impl {
    bool initialized = false;
    HWND hwnd = nullptr;
    RenderStats stats{};
    DLSSContext dlss;
    std::thread dlssInitThread;
    std::atomic<bool> dlssInitDone{false};
    std::atomic<bool> dlssSupportedAtomic{false};
    std::mutex dlssStatusMutex;
    std::string dlssStatusPending;

    ComPtr<IDXGIFactory6> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> commandQueue;
    ComPtr<IDXGISwapChain4> swapChain;

    ComPtr<ID3D12DescriptorHeap> rtvHeap;
    ComPtr<ID3D12DescriptorHeap> auxRtvHeap;
    ComPtr<ID3D12DescriptorHeap> dsvHeap;
    ComPtr<ID3D12DescriptorHeap> srvHeap;
    uint32_t rtvDescriptorSize = 0;
    uint32_t dsvDescriptorSize = 0;
    uint32_t srvDescriptorSize = 0;

    std::array<ComPtr<ID3D12Resource>, kFrameCount> renderTargets;
    ComPtr<ID3D12Resource> hdrMsaaColor;
    ComPtr<ID3D12Resource> hdrColor;
    ComPtr<ID3D12Resource> motionVectors;
    ComPtr<ID3D12Resource> dlssOutput;
    ComPtr<ID3D12Resource> reflectionColor;
    ComPtr<ID3D12Resource> bloomA;
    ComPtr<ID3D12Resource> bloomB;
    ComPtr<ID3D12Resource> sceneDepth;
    ComPtr<ID3D12Resource> shadowDepth;
    ComPtr<ID3D12Resource> reflectionDepth;

    D3D12_RESOURCE_STATES hdrColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES hdrMsaaState = D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
    D3D12_RESOURCE_STATES motionState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES dlssOutState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES reflColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES bloomAState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES bloomBState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES mirrorColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES shadowState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES sceneDepthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    ComPtr<ID3D12Resource> mirrorColor;
    ComPtr<ID3D12Resource> mirrorDepth;

    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    uint32_t msaaRequested = 4;
    uint32_t msaaActive = 4;
    uint32_t maxSupportedMsaa = 1;
    DlssMode dlssMode = DlssMode::Off;
    uint32_t jitterIndex = 0;
    bool resetDlssHistory = true;
    float appliedScreenPct = 100.0f;

    DirectX::XMFLOAT4X4 prevViewProj{};
    bool hasPrevViewProj = false;
    std::unordered_map<uint32_t, DirectX::XMFLOAT4X4> prevEntityWorlds;

    std::array<ComPtr<ID3D12CommandAllocator>, kFrameCount> commandAllocators;
    ComPtr<ID3D12GraphicsCommandList> commandList;

    ComPtr<ID3D12Fence> fence;
    HANDLE fenceEvent = nullptr;
    uint64_t nextFenceValue = 1;
    std::array<uint64_t, kFrameCount> frameFenceValues{};
    uint32_t frameIndex = 0;

    // Pipelines
    ComPtr<ID3D12RootSignature> meshRootSignature;
    ComPtr<ID3D12PipelineState> shadowPso;
    ComPtr<ID3D12PipelineState> meshPsoMain;
    ComPtr<ID3D12PipelineState> meshPsoWireframe;
    ComPtr<ID3D12PipelineState> meshPsoRefl;
    ComPtr<ID3D12PipelineState> linePso;
    ComPtr<ID3D12PipelineState> infiniteGridPso;

    ComPtr<ID3D12RootSignature> postRootSignature;
    ComPtr<ID3D12PipelineState> postBloomPso;
    ComPtr<ID3D12PipelineState> postComposePso;

    ComPtr<ID3D12RootSignature> skyRootSignature;
    ComPtr<ID3D12PipelineState> skyPsoMain;
    ComPtr<ID3D12PipelineState> skyPsoRefl;

    ComPtr<ID3D12RootSignature> particleRootSignature;
    ComPtr<ID3D12PipelineState> particleAlphaPso;
    ComPtr<ID3D12PipelineState> particleAddPso;

    ComPtr<ID3D12RootSignature> rainRootSignature;
    ComPtr<ID3D12PipelineState> rainPso;

    ComPtr<ID3D12RootSignature> grassRootSignature;
    ComPtr<ID3D12PipelineState> grassPso;

    ComPtr<ID3D12RootSignature> hudRootSignature;
    ComPtr<ID3D12PipelineState> hudPso;

    ComPtr<ID3D12RootSignature> spriteRootSignature;
    ComPtr<ID3D12PipelineState> spritePso;

    DX12RayTracing rayTracing;

    // Geometry & textures
    std::array<GpuMesh, 6> primitiveMeshes;
    GpuMesh cameraIconMesh{};
    std::unordered_map<std::string, GpuMesh> customMeshCache;
    std::unordered_map<std::string, bool> failedMeshPaths;
    std::unordered_map<uint32_t, DeformableGpuMesh> deformedMeshes;
    GpuLineBuffer gridBuffer;
    GpuLineBuffer boundsBuffer;

    GpuTexture whiteTexture;
    GpuTexture flatNormalTexture;
    GpuTexture fontTexture;
    FontAtlas fontAtlas;
    bool fontReady = false;
    std::unordered_map<std::string, GpuTexture> textureCache;
    std::unordered_map<std::string, bool> failedTexturePaths;
    std::vector<uint32_t> freeSrvSlots;
    uint32_t nextTextureSlot = kSrvFirstUserTextureSlot;

    // Async background asset streaming (Editor mode)
    struct DecodedMeshJob {
        std::string path;
        std::shared_ptr<const MeshData> data;
        std::string error;
    };
    struct DecodedTexJob {
        std::string path;
        ImageRGBA img;
        std::string error;
    };
    bool asyncAssetStreaming = false;
    std::mutex assetMutex;
    std::condition_variable assetCv;
    std::vector<std::thread> assetWorkers;
    bool stopAssetWorkers = false;
    std::deque<std::string> pendingMeshJobs;
    std::deque<std::string> pendingTexJobs;
    std::unordered_set<std::string> queuedMeshPaths;
    std::unordered_set<std::string> queuedTexPaths;
    std::deque<DecodedMeshJob> readyMeshJobs;
    std::deque<DecodedTexJob> readyTexJobs;
    std::atomic<uint32_t> streamPending{0};
    std::atomic<uint32_t> streamCompleted{0};
    std::atomic<uint32_t> streamTotal{0};

    std::string warnedGrassHeightmapPath;
    std::vector<std::array<float, 3>> debugNavPath;
    std::vector<std::array<float, 3>> camPathCurve;
    std::vector<std::array<float, 3>> camPathKeyframes;
    std::vector<std::pair<uint32_t, uint32_t>> aiPerceivedPairs;
    std::vector<std::array<float, 4>> aiNoiseRings;

    static constexpr uint32_t kFrameCbStride = Align256(sizeof(FrameConstants));
    static constexpr uint32_t kObjectCbStride = Align256(sizeof(ObjectConstants));
    static constexpr uint32_t kLineCbStride = Align256(sizeof(LineConstants));
    static constexpr uint32_t kPostCbStride = Align256(sizeof(PostConstants));
    static constexpr uint32_t kSkyCbStride = Align256(sizeof(SkyConstants));
    static constexpr uint32_t kParticleCbStride = Align256(sizeof(ParticleConstants));
    static constexpr uint32_t kRainCbStride = Align256(sizeof(RainConstants));
    static constexpr uint32_t kGrassCbStride = Align256(sizeof(GrassConstants));
    static constexpr uint32_t kInitialObjectSlots = 4096;

    ComPtr<ID3D12Resource> frameCbBuffer;
    uint8_t* frameCbMapped = nullptr;
    ComPtr<ID3D12Resource> objectCbBuffer;
    uint8_t* objectCbMapped = nullptr;
    uint32_t objectCbSlotsPerFrame = kInitialObjectSlots;
    ComPtr<ID3D12Resource> lineCbBuffer;
    uint8_t* lineCbMapped = nullptr;
    ComPtr<ID3D12Resource> debugLineVbBuffer;
    uint8_t* debugLineVbMapped = nullptr;
    ComPtr<ID3D12Resource> postCbBuffer;
    uint8_t* postCbMapped = nullptr;
    ComPtr<ID3D12Resource> skyCbBuffer;
    uint8_t* skyCbMapped = nullptr;
    ComPtr<ID3D12Resource> particleCbBuffer;
    uint8_t* particleCbMapped = nullptr;
    ComPtr<ID3D12Resource> particleVbBuffer;
    uint8_t* particleVbMapped = nullptr;
    struct SpriteVertex { float x, y, z, u, v, r, g, b, a; };
    static constexpr uint32_t kMaxSpriteVerts = 512u * 6u;
    ComPtr<ID3D12Resource> spriteVbBuffer;
    uint8_t* spriteVbMapped = nullptr;
    ParciEngine parci;
    ComPtr<ID3D12Resource> rainCbBuffer;
    uint8_t* rainCbMapped = nullptr;
    ComPtr<ID3D12Resource> rainVbBuffer;
    D3D12_VERTEX_BUFFER_VIEW rainVbv{};
    ComPtr<ID3D12Resource> grassCbBuffer;
    uint8_t* grassCbMapped = nullptr;
    ComPtr<ID3D12Resource> grassVbBuffer;
    D3D12_VERTEX_BUFFER_VIEW grassVbv{};
    bool grassEnabled = false;
    std::string grassMaskPath;
    float grassMaskHalfExtent = 0.0f;
    std::string grassHeightmapPath;
    float grassHeightHalfExtent = 0.0f;
    float grassHeightMinY = 0.0f;
    float grassHeightMaxY = 22.0f;
    std::array<GrassStamp, 16> grassStamps{};
    uint32_t nextGrassStamp = 0;
    float rainIntensity = 0.0f;
    float rainTimeSec = 0.0f;
    float skyTimeSec = 0.0f;
    float radialBlur = 0.0f;
    float chromaticAberration = 0.0f;
    float vignetteStrength = 0.24f;
    std::array<bool, 9> techEnabled{true, true, true, true, true, true, true, true, true};
    MirrorViewState mirrorView{};
    std::vector<HudDrawCmd> gameHudCmds;
    ComPtr<ID3D12Resource> hudVbBuffer;
    uint8_t* hudVbMapped = nullptr;

    std::string pendingScreenshotPath;
    ImageRGBA* pendingRgbaCapture = nullptr;
    std::chrono::steady_clock::time_point lastFrameTime{};
    float smoothedFrameMs = 16.0f;
    bool hasLastFrame = false;

    D3D12_GPU_DESCRIPTOR_HANDLE SrvGpuHandle(uint32_t slot) const {
        D3D12_GPU_DESCRIPTOR_HANDLE h = srvHeap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(slot) * srvDescriptorSize;
        return h;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE SrvCpuHandle(uint32_t slot) const {
        D3D12_CPU_DESCRIPTOR_HANDLE h = srvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(slot) * srvDescriptorSize;
        return h;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE AuxRtvHandle(uint32_t slot) const {
        D3D12_CPU_DESCRIPTOR_HANDLE h = auxRtvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(slot) * rtvDescriptorSize;
        return h;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE DsvHandle(uint32_t slot) const {
        D3D12_CPU_DESCRIPTOR_HANDLE h = dsvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(slot) * dsvDescriptorSize;
        return h;
    }

    void StartAsyncDlssInit() {
        WaitForDlssInit();
        dlssInitDone.store(false);
        dlssSupportedAtomic.store(false);
        ID3D12Device* dev = device.Get();
        if (!dev) return;
        dlssInitThread = std::thread([this, dev]() {
            std::string st;
            const bool ok = dlss.Initialize(dev, st);
            {
                std::lock_guard<std::mutex> lk(dlssStatusMutex);
                dlssStatusPending = std::move(st);
            }
            dlssSupportedAtomic.store(ok);
            dlssInitDone.store(true);
        });
    }

    void WaitForDlssInit() {
        if (dlssInitThread.joinable()) {
            dlssInitThread.join();
        }
        if (dlssInitDone.load()) {
            stats.dlssSupported = dlssSupportedAtomic.load();
            std::lock_guard<std::mutex> lk(dlssStatusMutex);
            stats.dlssStatus = dlssStatusPending;
        }
    }

    bool IsDlssActive() const {
        return dlssMode != DlssMode::Off && dlssSupportedAtomic.load();
    }

    bool WaitForGpu() {
        if (!commandQueue || !fence || !fenceEvent) return true;
        const uint64_t value = nextFenceValue++;
        if (FAILED(commandQueue->Signal(fence.Get(), value))) return false;
        if (fence->GetCompletedValue() < value) {
            if (FAILED(fence->SetEventOnCompletion(value, fenceEvent))) return false;
            WaitForSingleObject(fenceEvent, INFINITE);
        }
        frameFenceValues.fill(value);
        return true;
    }

    bool WaitForFrame(uint32_t index) {
        const uint64_t needed = frameFenceValues[index];
        if (needed == 0) return true;
        if (fence->GetCompletedValue() < needed) {
            if (FAILED(fence->SetEventOnCompletion(needed, fenceEvent))) return false;
            WaitForSingleObject(fenceEvent, INFINITE);
        }
        return true;
    }

    uint32_t ProbeMaxMsaa() const {
        if (!device) return 1;
        static constexpr uint32_t kAll[5]{16, 8, 4, 2, 1};
        for (uint32_t s : kAll) {
            if (s == 1) return 1;
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS qColor{};
            qColor.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            qColor.SampleCount = s;
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS qDepth{};
            qDepth.Format = DXGI_FORMAT_D32_FLOAT;
            qDepth.SampleCount = s;
            if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &qColor, sizeof(qColor))) &&
                SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &qDepth, sizeof(qDepth))) &&
                qColor.NumQualityLevels > 0 && qDepth.NumQualityLevels > 0) {
                return s;
            }
        }
        return 1;
    }

    void ChooseMsaa(uint32_t requested) {
        maxSupportedMsaa = ProbeMaxMsaa();
        if (IsDlssActive()) {
            msaaActive = 1;
            stats.msaaSamples = 1;
            return;
        }
        static constexpr uint32_t kOrder[5]{16, 8, 4, 2, 1};
        const uint32_t capped = (requested >= 16) ? 16 : (requested >= 8 ? 8 : (requested >= 4 ? 4 : (requested >= 2 ? 2 : 1)));
        for (uint32_t s : kOrder) {
            if (s > capped || s > maxSupportedMsaa) continue;
            if (s == 1) { msaaActive = 1; stats.msaaSamples = 1; return; }
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS qColor{};
            qColor.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            qColor.SampleCount = s;
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS qDepth{};
            qDepth.Format = DXGI_FORMAT_D32_FLOAT;
            qDepth.SampleCount = s;
            if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &qColor, sizeof(qColor))) &&
                SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &qDepth, sizeof(qDepth))) &&
                qColor.NumQualityLevels > 0 && qDepth.NumQualityLevels > 0) {
                msaaActive = s;
                stats.msaaSamples = s;
                return;
            }
        }
        msaaActive = 1;
        stats.msaaSamples = 1;
    }

    bool CreateShadowResources(std::string& outError) {
        if (shadowDepth) return true;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = kShadowMapSize;
        d.Height = kShadowMapSize;
        d.DepthOrArraySize = 1;
        d.MipLevels = 1;
        d.Format = DXGI_FORMAT_R32_TYPELESS;
        d.SampleDesc.Count = 1;
        d.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE cv{};
        cv.Format = DXGI_FORMAT_D32_FLOAT;
        cv.DepthStencil.Depth = 1.0f;

        const auto hp = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        const HRESULT hr = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &cv, IID_PPV_ARGS(&shadowDepth));
        if (FAILED(hr)) {
            outError = "Failed to create shadow map: " + HrToHex(hr);
            return false;
        }
        shadowState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(shadowDepth.Get(), &dsv, DsvHandle(kDsvShadow));

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(shadowDepth.Get(), &srv, SrvCpuHandle(kSrvShadowMapSlot));
        return true;
    }

    bool CreateBackBufferAndTargets(uint32_t outW, uint32_t outH, std::string& outError) {
        ChooseMsaa(msaaRequested);

        renderWidth = outW;
        renderHeight = outH;
        if (IsDlssActive()) {
            dlss.QueryOptimalRenderSize(outW, outH, dlssMode, renderWidth, renderHeight);
            appliedScreenPct = 100.0f;
        } else {
            const float pct = std::clamp(ConsoleVars::Instance().GetFloat("r.screenpercentage", 100.0f), 50.0f, 100.0f);
            appliedScreenPct = pct;
            if (pct < 99.5f) {
                renderWidth = std::max(64u, static_cast<uint32_t>(std::lround(outW * (pct * 0.01f))));
                renderHeight = std::max(64u, static_cast<uint32_t>(std::lround(outH * (pct * 0.01f))));
            }
        }

        const auto hp = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);

        // Swapchain backbuffers
        D3D12_CPU_DESCRIPTOR_HANDLE rtvH = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        for (uint32_t i = 0; i < kFrameCount; ++i) {
            const HRESULT hr = swapChain->GetBuffer(i, IID_PPV_ARGS(&renderTargets[i]));
            if (FAILED(hr)) { outError = "GetBuffer failed: " + HrToHex(hr); return false; }
            device->CreateRenderTargetView(renderTargets[i].Get(), nullptr, rtvH);
            rtvH.ptr += rtvDescriptorSize;
        }

        auto makeRT = [&](uint32_t w, uint32_t h, DXGI_FORMAT fmt, uint32_t samples,
                          D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES initState,
                          uint32_t rtvSlot, int srvSlot, ComPtr<ID3D12Resource>& outRes) -> bool {
            D3D12_RESOURCE_DESC d{};
            d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            d.Width = std::max(1u, w);
            d.Height = std::max(1u, h);
            d.DepthOrArraySize = 1;
            d.MipLevels = 1;
            d.Format = fmt;
            d.SampleDesc.Count = samples;
            d.Flags = flags;
            D3D12_CLEAR_VALUE cv{};
            cv.Format = fmt;
            cv.Color[3] = 1.0f;
            const bool useClear = (flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0;
            const HRESULT hr = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
                initState, useClear ? &cv : nullptr, IID_PPV_ARGS(&outRes));
            if (FAILED(hr)) { outError = "CreateCommittedResource RT failed: " + HrToHex(hr); return false; }
            if (useClear) {
                device->CreateRenderTargetView(outRes.Get(), nullptr, AuxRtvHandle(rtvSlot));
            }
            if (srvSlot >= 0) {
                D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Format = fmt;
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Texture2D.MipLevels = 1;
                device->CreateShaderResourceView(outRes.Get(), &srv, SrvCpuHandle(static_cast<uint32_t>(srvSlot)));
            }
            return true;
        };

        // HDR resolved color + Motion vectors + optional MSAA color
        if (!makeRT(renderWidth, renderHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, 1,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                kAuxRtvHdr, static_cast<int>(kSrvHdrColorSlot), hdrColor)) return false;
        hdrColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        if (!makeRT(renderWidth, renderHeight, DXGI_FORMAT_R16G16_FLOAT, 1,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                kAuxRtvMotion, -1, motionVectors)) return false;
        motionState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        if (msaaActive > 1) {
            if (!makeRT(renderWidth, renderHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, msaaActive,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE,
                    kAuxRtvHdrMsaa, -1, hdrMsaaColor)) return false;
            hdrMsaaState = D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
        }

        // DLSS UAV output texture (full viewport output resolution)
        if (!makeRT(outW, outH, DXGI_FORMAT_R16G16B16A16_FLOAT, 1,
                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                kAuxRtvHdr, static_cast<int>(kSrvDlssOutputSlot), dlssOutput)) return false;
        // Restore AuxRtvHdr pointing to hdrColor!
        device->CreateRenderTargetView(hdrColor.Get(), nullptr, AuxRtvHandle(kAuxRtvHdr));
        dlssOutState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        // Full-res Planar Reflection (eliminates blocky shimmering) & half-res Bloom buffers
        const uint32_t hw = std::max(1u, outW / 2);
        const uint32_t hh = std::max(1u, outH / 2);
        if (!makeRT(outW, outH, DXGI_FORMAT_R16G16B16A16_FLOAT, 1,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                kAuxRtvReflection, static_cast<int>(kSrvReflectionSlot), reflectionColor)) return false;
        reflColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        if (!makeRT(hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, 1,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                kAuxRtvBloomA, static_cast<int>(kSrvBloomASlot), bloomA)) return false;
        bloomAState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        if (!makeRT(hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, 1,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                kAuxRtvBloomB, static_cast<int>(kSrvBloomBSlot), bloomB)) return false;
        bloomBState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        if (!makeRT(kMirrorWidth, kMirrorHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, 1,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                kAuxRtvMirror, static_cast<int>(kSrvMirrorSlot), mirrorColor)) return false;
        mirrorColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        // Scene depth (R32_TYPELESS when 1x for DLSS readback, D32_FLOAT when MSAA)
        D3D12_RESOURCE_DESC sd{};
        sd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        sd.Width = renderWidth;
        sd.Height = renderHeight;
        sd.DepthOrArraySize = 1;
        sd.MipLevels = 1;
        sd.Format = (msaaActive > 1) ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_R32_TYPELESS;
        sd.SampleDesc.Count = msaaActive;
        sd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE scv{};
        scv.Format = DXGI_FORMAT_D32_FLOAT;
        scv.DepthStencil.Depth = 1.0f;
        HRESULT hr = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &sd,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &scv, IID_PPV_ARGS(&sceneDepth));
        if (FAILED(hr)) { outError = "Failed to create scene depth: " + HrToHex(hr); return false; }
        sceneDepthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;

        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = (msaaActive > 1) ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(sceneDepth.Get(), &dsv, DsvHandle(kDsvScene));

        // Reflection depth (full-res matching reflectionColor)
        D3D12_RESOURCE_DESC rd = sd;
        rd.Width = outW;
        rd.Height = outH;
        rd.Format = DXGI_FORMAT_D32_FLOAT;
        rd.SampleDesc.Count = 1;
        hr = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &scv, IID_PPV_ARGS(&reflectionDepth));
        if (FAILED(hr)) { outError = "Failed to create reflection depth: " + HrToHex(hr); return false; }
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(reflectionDepth.Get(), &dsv, DsvHandle(kDsvReflection));

        D3D12_RESOURCE_DESC md = rd;
        md.Width = kMirrorWidth;
        md.Height = kMirrorHeight;
        hr = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &md,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &scv, IID_PPV_ARGS(&mirrorDepth));
        if (FAILED(hr)) { outError = "Failed to create mirror depth: " + HrToHex(hr); return false; }
        device->CreateDepthStencilView(mirrorDepth.Get(), &dsv, DsvHandle(kDsvMirror));

        if (!CreateShadowResources(outError)) return false;

        stats.viewportWidth = outW;
        stats.viewportHeight = outH;
        stats.renderWidth = renderWidth;
        stats.renderHeight = renderHeight;
        stats.dlssMode = IsDlssActive() ? dlssMode : DlssMode::Off;
        resetDlssHistory = true;
        return true;
    }

    void ReleaseViewportTargets() {
        for (auto& rt : renderTargets) rt.Reset();
        hdrMsaaColor.Reset();
        hdrColor.Reset();
        motionVectors.Reset();
        dlssOutput.Reset();
        reflectionColor.Reset();
        bloomA.Reset();
        bloomB.Reset();
        sceneDepth.Reset();
        reflectionDepth.Reset();
        mirrorColor.Reset();
        mirrorDepth.Reset();
    }

    bool CreateUploadBuffer(UINT64 totalSize, ComPtr<ID3D12Resource>& outBuffer,
                            uint8_t** outMapped, std::string& outError) {
        const auto hp = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
        const auto desc = MakeBufferDesc(totalSize);
        HRESULT hr = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&outBuffer));
        if (FAILED(hr)) { outError = "CreateUploadBuffer failed: " + HrToHex(hr); return false; }
        D3D12_RANGE rr{0, 0};
        hr = outBuffer->Map(0, &rr, reinterpret_cast<void**>(outMapped));
        if (FAILED(hr)) { outError = "Map upload buffer failed: " + HrToHex(hr); return false; }
        return true;
    }

    bool UploadToDefaultBuffer(const void* data, UINT64 byteSize, D3D12_RESOURCE_STATES finalState,
                               ComPtr<ID3D12Resource>& outBuffer,
                               std::vector<ComPtr<ID3D12Resource>>& keepAlive, std::string& outError) {
        const auto dh = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        const auto uh = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
        const auto desc = MakeBufferDesc(byteSize);

        HRESULT hr = device->CreateCommittedResource(&dh, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&outBuffer));
        if (FAILED(hr)) { outError = "Create default buffer failed: " + HrToHex(hr); return false; }

        ComPtr<ID3D12Resource> staging;
        hr = device->CreateCommittedResource(&uh, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging));
        if (FAILED(hr)) { outError = "Create staging buffer failed: " + HrToHex(hr); return false; }

        void* mapped = nullptr;
        D3D12_RANGE rr{0, 0};
        if (FAILED(staging->Map(0, &rr, &mapped))) { outError = "Map staging failed."; return false; }
        std::memcpy(mapped, data, static_cast<size_t>(byteSize));
        staging->Unmap(0, nullptr);

        auto b1 = MakeTransition(outBuffer.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        commandList->ResourceBarrier(1, &b1);
        commandList->CopyBufferRegion(outBuffer.Get(), 0, staging.Get(), 0, byteSize);
        auto b2 = MakeTransition(outBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, finalState);
        commandList->ResourceBarrier(1, &b2);
        keepAlive.push_back(std::move(staging));
        return true;
    }

    bool UploadTexture2D(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t bpp,
                         DXGI_FORMAT format, uint32_t srvSlot, GpuTexture& outTex, std::string& outError) {
        const bool genMips = (bpp == 4 || bpp == 1) && (width > 1 || height > 1);
        std::vector<MipLevel> mips;
        if (genMips) {
            mips = ImageIO::BuildMipChain(pixels, width, height, bpp);
        } else {
            MipLevel l0{};
            l0.width = width;
            l0.height = height;
            l0.pixels.assign(pixels, pixels + static_cast<size_t>(width) * height * bpp);
            mips.push_back(std::move(l0));
        }
        const UINT mipCount = static_cast<UINT>(std::max<size_t>(1, mips.size()));

        D3D12_RESOURCE_DESC td{};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = width;
        td.Height = height;
        td.DepthOrArraySize = 1;
        td.MipLevels = static_cast<UINT16>(mipCount);
        td.Format = format;
        td.SampleDesc.Count = 1;

        const auto dh = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        HRESULT hr = device->CreateCommittedResource(&dh, D3D12_HEAP_FLAG_NONE, &td,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&outTex.resource));
        if (FAILED(hr)) { outError = "Create texture failed: " + HrToHex(hr); return false; }

        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fps(mipCount);
        std::vector<UINT> rows(mipCount);
        std::vector<UINT64> rowSz(mipCount);
        UINT64 total = 0;
        device->GetCopyableFootprints(&td, 0, mipCount, 0, fps.data(), rows.data(), rowSz.data(), &total);

        ComPtr<ID3D12Resource> staging;
        const auto uh = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
        const auto sd = MakeBufferDesc(total);
        hr = device->CreateCommittedResource(&uh, D3D12_HEAP_FLAG_NONE, &sd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging));
        if (FAILED(hr)) { outError = "Create tex staging failed: " + HrToHex(hr); return false; }

        uint8_t* mapped = nullptr;
        D3D12_RANGE rr{0, 0};
        if (FAILED(staging->Map(0, &rr, reinterpret_cast<void**>(&mapped)))) { outError = "Map tex staging failed."; return false; }
        for (UINT m = 0; m < mipCount; ++m) {
            const auto& lvl = mips[m];
            const size_t srcPitch = static_cast<size_t>(lvl.width) * bpp;
            for (uint32_t y = 0; y < lvl.height; ++y) {
                std::memcpy(mapped + fps[m].Offset + static_cast<size_t>(y) * fps[m].Footprint.RowPitch,
                            lvl.pixels.data() + static_cast<size_t>(y) * srcPitch, srcPitch);
            }
        }
        staging->Unmap(0, nullptr);

        WaitForGpu();
        if (FAILED(commandAllocators[0]->Reset()) || FAILED(commandList->Reset(commandAllocators[0].Get(), nullptr))) {
            outError = "Reset cmd list failed."; return false;
        }
        for (UINT m = 0; m < mipCount; ++m) {
            D3D12_TEXTURE_COPY_LOCATION dst{outTex.resource.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            dst.SubresourceIndex = m;
            D3D12_TEXTURE_COPY_LOCATION src{staging.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, fps[m]};
            commandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        }
        auto b = MakeTransition(outTex.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
        commandList->ResourceBarrier(1, &b);
        commandList->Close();
        ID3D12CommandList* lists[]{commandList.Get()};
        commandQueue->ExecuteCommandLists(1, lists);
        WaitForGpu();

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Format = format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = mipCount;
        device->CreateShaderResourceView(outTex.resource.Get(), &srv, SrvCpuHandle(srvSlot));
        outTex.srvSlot = srvSlot;
        return true;
    }

    uint32_t ResolveTextureSlot(const std::string& path, uint32_t fallbackSlot, bool& outHasTexture) {
        outHasTexture = false;
        if (path.empty()) return fallbackSlot;
        if (auto it = textureCache.find(path); it != textureCache.end()) {
            outHasTexture = true;
            return it->second.srvSlot;
        }
        if (failedTexturePaths.count(path)) return fallbackSlot;
        if (freeSrvSlots.empty() && nextTextureSlot >= kMaxSrvSlots) {
            Logger::Instance().Warn("SRV heap full (max 119 user textures).");
            failedTexturePaths[path] = true;
            return fallbackSlot;
        }
        ImageRGBA img;
        std::string err;
        if (!ImageIO::LoadImage(path, img, err)) {
            Logger::Instance().Error("Texture load failed: " + err);
            failedTexturePaths[path] = true;
            return fallbackSlot;
        }
        GpuTexture tex;
        const bool reusedSlot = !freeSrvSlots.empty();
        const uint32_t slot = reusedSlot ? freeSrvSlots.back() : nextTextureSlot;
        if (!UploadTexture2D(img.pixels.data(), img.width, img.height, 4, DXGI_FORMAT_R8G8B8A8_UNORM, slot, tex, err)) {
            Logger::Instance().Error("Texture GPU upload failed: " + err);
            failedTexturePaths[path] = true;
            return fallbackSlot;
        }
        if (reusedSlot) freeSrvSlots.pop_back();
        else ++nextTextureSlot;
        textureCache[path] = std::move(tex);
        stats.loadedTextures = static_cast<uint32_t>(textureCache.size());
        outHasTexture = true;
        return slot;
    }

    const GpuMesh* ResolveCustomMesh(const std::string& path) {
        if (path.empty()) return nullptr;
        if (auto it = customMeshCache.find(path); it != customMeshCache.end()) return &it->second;
        if (failedMeshPaths.count(path)) return nullptr;

        std::string err;
        auto data = ModelLoader::LoadCached(path, err);
        if (!data) {
            Logger::Instance().Error("Model load failed: " + err);
            failedMeshPaths[path] = true;
            return nullptr;
        }
        WaitForGpu();
        if (FAILED(commandAllocators[0]->Reset()) || FAILED(commandList->Reset(commandAllocators[0].Get(), nullptr))) return nullptr;

        GpuMesh gpu;
        std::vector<ComPtr<ID3D12Resource>> staging;
        const UINT64 vbSize = data->vertices.size() * sizeof(MeshVertex);
        const UINT64 ibSize = data->indices.size() * sizeof(uint32_t);
        if (!UploadToDefaultBuffer(data->vertices.data(), vbSize, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, gpu.vertexBuffer, staging, err) ||
            !UploadToDefaultBuffer(data->indices.data(), ibSize, D3D12_RESOURCE_STATE_INDEX_BUFFER, gpu.indexBuffer, staging, err)) {
            commandList->Close();
            failedMeshPaths[path] = true;
            return nullptr;
        }
        commandList->Close();
        ID3D12CommandList* lists[]{commandList.Get()};
        commandQueue->ExecuteCommandLists(1, lists);
        WaitForGpu();

        gpu.vbv = {gpu.vertexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(vbSize), sizeof(MeshVertex)};
        gpu.ibv = {gpu.indexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(ibSize), DXGI_FORMAT_R32_UINT};
        gpu.indexCount = static_cast<uint32_t>(data->indices.size());
        gpu.boundsMin = data->boundsMin;
        gpu.boundsMax = data->boundsMax;
        auto [it, _] = customMeshCache.emplace(path, std::move(gpu));
        stats.loadedCustomMeshes = static_cast<uint32_t>(customMeshCache.size());
        return &it->second;
    }

    void EnsureAssetWorkersStarted() {
        std::lock_guard<std::mutex> lk(assetMutex);
        if (!assetWorkers.empty()) return;
        stopAssetWorkers = false;
        const unsigned hw = std::thread::hardware_concurrency();
        const size_t workerCount = std::clamp<size_t>(hw > 2 ? (hw / 4) : 2, 2, 4);
        assetWorkers.reserve(workerCount);
        for (size_t i = 0; i < workerCount; ++i) {
            assetWorkers.emplace_back([this]() {
                while (true) {
                    bool isMesh = false;
                    std::string jobPath;
                    {
                        std::unique_lock<std::mutex> ul(assetMutex);
                        assetCv.wait(ul, [this]() {
                            return stopAssetWorkers || !pendingMeshJobs.empty() || !pendingTexJobs.empty();
                        });
                        if (stopAssetWorkers) return;
                        if (!pendingMeshJobs.empty()) {
                            isMesh = true;
                            jobPath = std::move(pendingMeshJobs.front());
                            pendingMeshJobs.pop_front();
                        } else if (!pendingTexJobs.empty()) {
                            isMesh = false;
                            jobPath = std::move(pendingTexJobs.front());
                            pendingTexJobs.pop_front();
                        } else {
                            continue;
                        }
                    }

                    if (isMesh) {
                        DecodedMeshJob job;
                        job.path = jobPath;
                        job.data = ModelLoader::LoadCached(jobPath, job.error);
                        std::lock_guard<std::mutex> ul(assetMutex);
                        readyMeshJobs.push_back(std::move(job));
                    } else {
                        DecodedTexJob job;
                        job.path = jobPath;
                        if (!ImageIO::LoadImage(jobPath, job.img, job.error)) {
                            job.img.pixels.clear();
                        }
                        std::lock_guard<std::mutex> ul(assetMutex);
                        readyTexJobs.push_back(std::move(job));
                    }
                }
            });
        }
    }

    void StopAssetWorkers() {
        std::vector<std::thread> workers;
        {
            std::lock_guard<std::mutex> lk(assetMutex);
            stopAssetWorkers = true;
            pendingMeshJobs.clear();
            pendingTexJobs.clear();
            readyMeshJobs.clear();
            readyTexJobs.clear();
            queuedMeshPaths.clear();
            queuedTexPaths.clear();
            workers = std::move(assetWorkers);
        }
        assetCv.notify_all();
        for (auto& t : workers) {
            if (t.joinable()) t.join();
        }
        streamPending.store(0);
        streamCompleted.store(0);
        streamTotal.store(0);
    }

    void EnqueueMeshLoad(const std::string& path) {
        if (path.empty()) return;
        EnsureAssetWorkersStarted();
        {
            std::lock_guard<std::mutex> lk(assetMutex);
            if (queuedMeshPaths.count(path)) return;
            if (streamPending.load() == 0) {
                streamCompleted.store(0);
                streamTotal.store(0);
            }
            queuedMeshPaths.insert(path);
            pendingMeshJobs.push_back(path);
            streamPending.fetch_add(1);
            streamTotal.fetch_add(1);
        }
        assetCv.notify_one();
    }

    void EnqueueTextureLoad(const std::string& path) {
        if (path.empty()) return;
        EnsureAssetWorkersStarted();
        {
            std::lock_guard<std::mutex> lk(assetMutex);
            if (queuedTexPaths.count(path)) return;
            if (streamPending.load() == 0) {
                streamCompleted.store(0);
                streamTotal.store(0);
            }
            queuedTexPaths.insert(path);
            pendingTexJobs.push_back(path);
            streamPending.fetch_add(1);
            streamTotal.fetch_add(1);
        }
        assetCv.notify_one();
    }

    uint32_t TryResolveTextureSlot(const std::string& path, uint32_t fallbackSlot, bool& outHasTexture) {
        outHasTexture = false;
        if (path.empty()) return fallbackSlot;
        if (auto it = textureCache.find(path); it != textureCache.end()) {
            outHasTexture = true;
            return it->second.srvSlot;
        }
        if (failedTexturePaths.count(path)) return fallbackSlot;
        if (asyncAssetStreaming) {
            EnqueueTextureLoad(path);
            return fallbackSlot;
        }
        return ResolveTextureSlot(path, fallbackSlot, outHasTexture);
    }

    const GpuMesh* TryResolveCustomMesh(const std::string& path) {
        if (path.empty()) return nullptr;
        if (auto it = customMeshCache.find(path); it != customMeshCache.end()) return &it->second;
        if (failedMeshPaths.count(path)) return nullptr;
        if (asyncAssetStreaming) {
            EnqueueMeshLoad(path);
            return nullptr;
        }
        return ResolveCustomMesh(path);
    }

    void DrainReadyAssetsBatch(uint32_t maxMeshes, uint32_t maxTextures, double budgetMs) {
        std::vector<DecodedMeshJob> meshes;
        std::vector<DecodedTexJob> textures;
        {
            std::lock_guard<std::mutex> lk(assetMutex);
            if (readyMeshJobs.empty() && readyTexJobs.empty()) return;
            while (!readyMeshJobs.empty() && meshes.size() < maxMeshes) {
                meshes.push_back(std::move(readyMeshJobs.front()));
                readyMeshJobs.pop_front();
            }
            while (!readyTexJobs.empty() && textures.size() < maxTextures) {
                textures.push_back(std::move(readyTexJobs.front()));
                readyTexJobs.pop_front();
            }
        }
        if (meshes.empty() && textures.empty()) return;

        // Filter out already cached / failed entries and handle decode failures immediately.
        std::vector<DecodedMeshJob> validMeshes;
        std::vector<DecodedTexJob> validTextures;
        uint32_t finishedCount = 0;

        for (auto& mj : meshes) {
            {
                std::lock_guard<std::mutex> lk(assetMutex);
                queuedMeshPaths.erase(mj.path);
            }
            if (customMeshCache.count(mj.path) || failedMeshPaths.count(mj.path)) {
                ++finishedCount;
                continue;
            }
            if (!mj.data || mj.data->vertices.empty() || mj.data->indices.empty()) {
                Logger::Instance().Error("Model load failed: " + mj.error);
                failedMeshPaths[mj.path] = true;
                ++finishedCount;
                continue;
            }
            validMeshes.push_back(std::move(mj));
        }

        for (auto& tj : textures) {
            {
                std::lock_guard<std::mutex> lk(assetMutex);
                queuedTexPaths.erase(tj.path);
            }
            if (textureCache.count(tj.path) || failedTexturePaths.count(tj.path)) {
                ++finishedCount;
                continue;
            }
            if (tj.img.pixels.empty() || tj.img.width == 0 || tj.img.height == 0) {
                Logger::Instance().Error("Texture load failed: " + tj.error);
                failedTexturePaths[tj.path] = true;
                ++finishedCount;
                continue;
            }
            validTextures.push_back(std::move(tj));
        }

        // Batch ALL valid mesh + texture GPU uploads into ONE command list submit & ONE WaitForGpu().
        if (!validMeshes.empty() || !validTextures.empty()) {
            const auto tStart = std::chrono::steady_clock::now();
            WaitForGpu();
            if (SUCCEEDED(commandAllocators[0]->Reset()) && SUCCEEDED(commandList->Reset(commandAllocators[0].Get(), nullptr))) {
                std::vector<ComPtr<ID3D12Resource>> staging;
                staging.reserve(validMeshes.size() * 2 + validTextures.size());

                struct PendingMeshOut { std::string path; GpuMesh gpu; };
                struct PendingTexOut { std::string path; GpuTexture tex; bool reusedSlot; };
                std::vector<PendingMeshOut> uploadedMeshes;
                std::vector<PendingTexOut> uploadedTex;
                uploadedMeshes.reserve(validMeshes.size());
                uploadedTex.reserve(validTextures.size());

                for (size_t i = 0; i < validMeshes.size(); ++i) {
                    auto& mj = validMeshes[i];
                    if (i > 0) {
                        const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
                        if (elapsed >= budgetMs) {
                            std::lock_guard<std::mutex> lk(assetMutex);
                            for (size_t r = validMeshes.size(); r-- > i;) {
                                queuedMeshPaths.insert(validMeshes[r].path);
                                readyMeshJobs.push_front(std::move(validMeshes[r]));
                            }
                            break;
                        }
                    }
                    GpuMesh gpu;
                    std::string err;
                    const UINT64 vbSize = mj.data->vertices.size() * sizeof(MeshVertex);
                    const UINT64 ibSize = mj.data->indices.size() * sizeof(uint32_t);
                    if (!UploadToDefaultBuffer(mj.data->vertices.data(), vbSize, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, gpu.vertexBuffer, staging, err) ||
                        !UploadToDefaultBuffer(mj.data->indices.data(), ibSize, D3D12_RESOURCE_STATE_INDEX_BUFFER, gpu.indexBuffer, staging, err)) {
                        Logger::Instance().Error("Mesh GPU upload failed: " + err);
                        failedMeshPaths[mj.path] = true;
                        ++finishedCount;
                        continue;
                    }
                    gpu.vbv = {gpu.vertexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(vbSize), sizeof(MeshVertex)};
                    gpu.ibv = {gpu.indexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(ibSize), DXGI_FORMAT_R32_UINT};
                    gpu.indexCount = static_cast<uint32_t>(mj.data->indices.size());
                    gpu.boundsMin = mj.data->boundsMin;
                    gpu.boundsMax = mj.data->boundsMax;
                    uploadedMeshes.push_back({std::move(mj.path), std::move(gpu)});
                }

                for (size_t i = 0; i < validTextures.size(); ++i) {
                    auto& tj = validTextures[i];
                    if (i > 0) {
                        const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
                        if (elapsed >= budgetMs) {
                            std::lock_guard<std::mutex> lk(assetMutex);
                            for (size_t r = validTextures.size(); r-- > i;) {
                                queuedTexPaths.insert(validTextures[r].path);
                                readyTexJobs.push_front(std::move(validTextures[r]));
                            }
                            break;
                        }
                    }
                    if (freeSrvSlots.empty() && nextTextureSlot >= kMaxSrvSlots) {
                        Logger::Instance().Warn("SRV heap full (max 119 user textures).");
                        failedTexturePaths[tj.path] = true;
                        ++finishedCount;
                        continue;
                    }
                    const bool genMips = (tj.img.width > 1 || tj.img.height > 1);
                    std::vector<MipLevel> mips;
                    if (genMips) {
                        mips = ImageIO::BuildMipChain(tj.img.pixels.data(), tj.img.width, tj.img.height, 4);
                    } else {
                        MipLevel l0{};
                        l0.width = tj.img.width;
                        l0.height = tj.img.height;
                        l0.pixels = tj.img.pixels;
                        mips.push_back(std::move(l0));
                    }
                    const UINT mipCount = static_cast<UINT>(std::max<size_t>(1, mips.size()));

                    const bool reusedSlot = !freeSrvSlots.empty();
                    const uint32_t slot = reusedSlot ? freeSrvSlots.back() : nextTextureSlot;
                    D3D12_RESOURCE_DESC td{};
                    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                    td.Width = tj.img.width;
                    td.Height = tj.img.height;
                    td.DepthOrArraySize = 1;
                    td.MipLevels = static_cast<UINT16>(mipCount);
                    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    td.SampleDesc.Count = 1;

                    GpuTexture tex;
                    const auto dh = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
                    HRESULT hr = device->CreateCommittedResource(&dh, D3D12_HEAP_FLAG_NONE, &td,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&tex.resource));
                    if (FAILED(hr)) {
                        Logger::Instance().Error("Create texture failed: " + HrToHex(hr));
                        failedTexturePaths[tj.path] = true;
                        ++finishedCount;
                        continue;
                    }

                    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fps(mipCount);
                    std::vector<UINT> rows(mipCount);
                    std::vector<UINT64> rowSz(mipCount);
                    UINT64 total = 0;
                    device->GetCopyableFootprints(&td, 0, mipCount, 0, fps.data(), rows.data(), rowSz.data(), &total);

                    ComPtr<ID3D12Resource> texStaging;
                    const auto uh = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
                    const auto sd = MakeBufferDesc(total);
                    hr = device->CreateCommittedResource(&uh, D3D12_HEAP_FLAG_NONE, &sd,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&texStaging));
                    if (FAILED(hr)) {
                        Logger::Instance().Error("Create tex staging failed: " + HrToHex(hr));
                        failedTexturePaths[tj.path] = true;
                        ++finishedCount;
                        continue;
                    }

                    uint8_t* mapped = nullptr;
                    D3D12_RANGE rr{0, 0};
                    if (FAILED(texStaging->Map(0, &rr, reinterpret_cast<void**>(&mapped)))) {
                        Logger::Instance().Error("Map tex staging failed.");
                        failedTexturePaths[tj.path] = true;
                        ++finishedCount;
                        continue;
                    }
                    for (UINT m = 0; m < mipCount; ++m) {
                        const auto& lvl = mips[m];
                        const size_t srcPitch = static_cast<size_t>(lvl.width) * 4;
                        for (uint32_t y = 0; y < lvl.height; ++y) {
                            std::memcpy(mapped + fps[m].Offset + static_cast<size_t>(y) * fps[m].Footprint.RowPitch,
                                        lvl.pixels.data() + static_cast<size_t>(y) * srcPitch, srcPitch);
                        }
                    }
                    texStaging->Unmap(0, nullptr);

                    for (UINT m = 0; m < mipCount; ++m) {
                        D3D12_TEXTURE_COPY_LOCATION dst{tex.resource.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
                        dst.SubresourceIndex = m;
                        D3D12_TEXTURE_COPY_LOCATION src{texStaging.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, fps[m]};
                        commandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                    }
                    auto b = MakeTransition(tex.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
                    commandList->ResourceBarrier(1, &b);
                    staging.push_back(std::move(texStaging));

                    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    srv.Texture2D.MipLevels = mipCount;
                    device->CreateShaderResourceView(tex.resource.Get(), &srv, SrvCpuHandle(slot));
                    tex.srvSlot = slot;
                    if (reusedSlot) freeSrvSlots.pop_back();
                    else ++nextTextureSlot;
                    uploadedTex.push_back({std::move(tj.path), std::move(tex), reusedSlot});
                }

                commandList->Close();
                ID3D12CommandList* lists[]{commandList.Get()};
                commandQueue->ExecuteCommandLists(1, lists);
                WaitForGpu();

                for (auto& pm : uploadedMeshes) {
                    customMeshCache.emplace(std::move(pm.path), std::move(pm.gpu));
                    ++finishedCount;
                }
                for (auto& pt : uploadedTex) {
                    textureCache.emplace(std::move(pt.path), std::move(pt.tex));
                    ++finishedCount;
                }
                stats.loadedCustomMeshes = static_cast<uint32_t>(customMeshCache.size());
                stats.loadedTextures = static_cast<uint32_t>(textureCache.size());
            } else {
                // Re-queue on unexpected reset failure.
                std::lock_guard<std::mutex> lk(assetMutex);
                for (auto& mj : validMeshes) {
                    queuedMeshPaths.insert(mj.path);
                    readyMeshJobs.push_front(std::move(mj));
                }
                for (auto& tj : validTextures) {
                    queuedTexPaths.insert(tj.path);
                    readyTexJobs.push_front(std::move(tj));
                }
            }
        }

        if (finishedCount > 0) {
            streamCompleted.fetch_add(finishedCount);
            const uint32_t prev = streamPending.fetch_sub(finishedCount);
            if (prev <= finishedCount) {
                streamPending.store(0);
                streamCompleted.store(0);
                streamTotal.store(0);
            }
        }
    }

    bool CreatePipelines(std::string& outError, const DX12Renderer::InitProgressCallback& progressCb = {}) {
        // Compile (or load from <project_root>\Compiled\ShaderCache or %LOCALAPPDATA%\<game>\ShaderCache) in parallel.
        const auto& jobs = GetShaderJobs();
        constexpr size_t kShaderCount = kShaderJobCount;

        std::array<ComPtr<ID3DBlob>, kShaderCount> blobs;
        std::array<std::string, kShaderCount> errors;
        std::atomic<uint32_t> doneCount{0};
        std::atomic<uint32_t> cacheHits{0};
        std::mutex progressMutex;
        std::vector<std::future<bool>> futures;
        futures.reserve(kShaderCount);
        for (size_t i = 0; i < kShaderCount; ++i) {
            futures.push_back(std::async(std::launch::async, [&, i]() -> bool {
                bool fromCache = false;
                const bool ok = CompileShader(jobs[i].src, jobs[i].entry, jobs[i].target, blobs[i], errors[i], &fromCache);
                if (fromCache) cacheHits.fetch_add(1);
                const uint32_t d = doneCount.fetch_add(1) + 1;
                if (progressCb) {
                    const float p = 0.22f + (static_cast<float>(d) / static_cast<float>(kShaderCount)) * 0.63f;
                    std::lock_guard<std::mutex> lock(progressMutex);
                    progressCb(p, "");
                }
                return ok;
            }));
        }
        bool allOk = true;
        for (size_t i = 0; i < kShaderCount; ++i) {
            if (!futures[i].get() && allOk) {
                allOk = false;
                outError = errors[i];
            }
        }
        if (!allOk) return false;
        const auto cacheDirU8 = GetShaderCacheDir().u8string();
        const std::string cacheDirStr(reinterpret_cast<const char*>(cacheDirU8.data()), cacheDirU8.size());
        Logger::Instance().Info("DX12 shaders ready (" + std::to_string(cacheHits.load()) + "/" +
            std::to_string(kShaderCount) + " cached) [" + cacheDirStr + "]");

        ComPtr<ID3DBlob>& shVS   = blobs[0];
        ComPtr<ID3DBlob>& meshVS = blobs[1];
        ComPtr<ID3DBlob>& meshPS = blobs[2];
        ComPtr<ID3DBlob>& lineVS = blobs[3];
        ComPtr<ID3DBlob>& linePS = blobs[4];
        ComPtr<ID3DBlob>& igVS   = blobs[5];
        ComPtr<ID3DBlob>& igPS   = blobs[6];
        ComPtr<ID3DBlob>& fsVS   = blobs[7];
        ComPtr<ID3DBlob>& postPS = blobs[8];
        ComPtr<ID3DBlob>& skyVS  = blobs[9];
        ComPtr<ID3DBlob>& skyPS  = blobs[10];
        ComPtr<ID3DBlob>& ptVS   = blobs[11];
        ComPtr<ID3DBlob>& ptPS   = blobs[12];
        ComPtr<ID3DBlob>& rnVS   = blobs[13];
        ComPtr<ID3DBlob>& rnPS   = blobs[14];
        ComPtr<ID3DBlob>& grVS   = blobs[15];
        ComPtr<ID3DBlob>& grPS   = blobs[16];
        ComPtr<ID3DBlob>& hudVS  = blobs[17];
        ComPtr<ID3DBlob>& hudPS  = blobs[18];
        ComPtr<ID3DBlob>& spVS   = blobs[19];
        ComPtr<ID3DBlob>& spPS   = blobs[20];

        // --- Mesh Root Signature (b0, b1, t0..t5) ---
        D3D12_DESCRIPTOR_RANGE srvRanges[6]{};
        for (UINT i = 0; i < 6; ++i) {
            srvRanges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRanges[i].NumDescriptors = 1;
            srvRanges[i].BaseShaderRegister = i;
        }
        D3D12_ROOT_PARAMETER params[8]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[1].Descriptor.ShaderRegister = 1;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        for (UINT i = 0; i < 6; ++i) {
            params[2 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2 + i].DescriptorTable.NumDescriptorRanges = 1;
            params[2 + i].DescriptorTable.pDescriptorRanges = &srvRanges[i];
            params[2 + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        }

        D3D12_STATIC_SAMPLER_DESC samplers[3]{};
        // s0: linear wrap
        samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[0].AddressU = samplers[0].AddressV = samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
        samplers[0].ShaderRegister = 0;
        samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        // s1: shadow comparison PCF
        samplers[1].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        samplers[1].AddressU = samplers[1].AddressV = samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
        samplers[1].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
        samplers[1].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        samplers[1].ShaderRegister = 1;
        samplers[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        // s2: linear clamp
        samplers[2] = samplers[0];
        samplers[2].AddressU = samplers[2].AddressV = samplers[2].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[2].ShaderRegister = 2;

        D3D12_ROOT_SIGNATURE_DESC meshRootDesc{};
        meshRootDesc.NumParameters = 8;
        meshRootDesc.pParameters = params;
        meshRootDesc.NumStaticSamplers = 3;
        meshRootDesc.pStaticSamplers = samplers;
        meshRootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        ComPtr<ID3DBlob> sigBlob, errBlob;
        HRESULT hr = D3D12SerializeRootSignature(&meshRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize mesh root sig failed: " + HrToHex(hr); return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&meshRootSignature));
        if (FAILED(hr)) { outError = "Create mesh root sig failed: " + HrToHex(hr); return false; }

        const D3D12_INPUT_ELEMENT_DESC meshLayout[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };

        D3D12_RASTERIZER_DESC rast{};
        rast.FillMode = D3D12_FILL_MODE_SOLID;
        rast.CullMode = D3D12_CULL_MODE_BACK;
        rast.DepthClipEnable = TRUE;

        D3D12_BLEND_DESC opaque{};
        opaque.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        opaque.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        D3D12_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        depth.DepthFunc = D3D12_COMPARISON_FUNC_LESS;

        // Shadow PSO (depth-only, back-face culled with slope-scaled bias to eliminate shadow acne/flicker)
        D3D12_RASTERIZER_DESC shRast = rast;
        shRast.DepthBias = 400;
        shRast.SlopeScaledDepthBias = 1.8f;
        shRast.DepthBiasClamp = 0.05f;
        shRast.CullMode = D3D12_CULL_MODE_BACK;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC shDesc{};
        shDesc.pRootSignature = meshRootSignature.Get();
        shDesc.VS = {shVS->GetBufferPointer(), shVS->GetBufferSize()};
        shDesc.BlendState = opaque;
        shDesc.SampleMask = UINT_MAX;
        shDesc.RasterizerState = shRast;
        shDesc.DepthStencilState = depth;
        shDesc.InputLayout = {meshLayout, _countof(meshLayout)};
        shDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        shDesc.NumRenderTargets = 0;
        shDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        shDesc.SampleDesc.Count = 1;
        hr = device->CreateGraphicsPipelineState(&shDesc, IID_PPV_ARGS(&shadowPso));
        if (FAILED(hr)) { outError = "Create shadow PSO failed: " + HrToHex(hr); return false; }

        // Main HDR PBR PSO (MRT: HDR color + motion vectors when 1x, or HDR color with MSAA)
        D3D12_GRAPHICS_PIPELINE_STATE_DESC mp{};
        mp.pRootSignature = meshRootSignature.Get();
        mp.VS = {meshVS->GetBufferPointer(), meshVS->GetBufferSize()};
        mp.PS = {meshPS->GetBufferPointer(), meshPS->GetBufferSize()};
        mp.BlendState = opaque;
        mp.SampleMask = UINT_MAX;
        mp.RasterizerState = rast;
        mp.DepthStencilState = depth;
        mp.InputLayout = {meshLayout, _countof(meshLayout)};
        mp.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        mp.NumRenderTargets = (msaaActive > 1) ? 1 : 2;
        mp.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        mp.RTVFormats[1] = (msaaActive > 1) ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R16G16_FLOAT;
        mp.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        mp.SampleDesc.Count = msaaActive;
        hr = device->CreateGraphicsPipelineState(&mp, IID_PPV_ARGS(&meshPsoMain));
        if (FAILED(hr)) { outError = "Create main mesh PSO failed: " + HrToHex(hr); return false; }

        // Wireframe PSO (UE5-style Viewport View Mode)
        D3D12_GRAPHICS_PIPELINE_STATE_DESC wp = mp;
        wp.RasterizerState.FillMode = D3D12_FILL_MODE_WIREFRAME;
        wp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        hr = device->CreateGraphicsPipelineState(&wp, IID_PPV_ARGS(&meshPsoWireframe));
        if (FAILED(hr)) { outError = "Create wireframe mesh PSO failed: " + HrToHex(hr); return false; }

        // Planar reflection PSO (1x, CullNone because mirrored winding flips)
        D3D12_GRAPHICS_PIPELINE_STATE_DESC rp = mp;
        rp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        rp.NumRenderTargets = 1;
        rp.RTVFormats[1] = DXGI_FORMAT_UNKNOWN;
        rp.SampleDesc.Count = 1;
        hr = device->CreateGraphicsPipelineState(&rp, IID_PPV_ARGS(&meshPsoRefl));
        if (FAILED(hr)) { outError = "Create reflection PSO failed: " + HrToHex(hr); return false; }

        // Line PSO
        const D3D12_INPUT_ELEMENT_DESC lineLayout[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR",    0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC lp = mp;
        lp.VS = {lineVS->GetBufferPointer(), lineVS->GetBufferSize()};
        lp.PS = {linePS->GetBufferPointer(), linePS->GetBufferSize()};
        lp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        lp.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        lp.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        lp.InputLayout = {lineLayout, _countof(lineLayout)};
        lp.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        hr = device->CreateGraphicsPipelineState(&lp, IID_PPV_ARGS(&linePso));
        if (FAILED(hr)) { outError = "Create line PSO failed: " + HrToHex(hr); return false; }

        // Infinite neutral anti-aliased ground grid PSO (no RGB axis lines, no finite boundary)
        D3D12_GRAPHICS_PIPELINE_STATE_DESC gp = mp;
        gp.VS = {igVS->GetBufferPointer(), igVS->GetBufferSize()};
        gp.PS = {igPS->GetBufferPointer(), igPS->GetBufferSize()};
        gp.InputLayout = {nullptr, 0};
        gp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        gp.DepthStencilState.DepthEnable = TRUE;
        gp.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        gp.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        gp.BlendState.IndependentBlendEnable = TRUE;
        gp.BlendState.RenderTarget[0] = {
            TRUE, FALSE,
            D3D12_BLEND_SRC_ALPHA, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD,
            D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD,
            D3D12_LOGIC_OP_NOOP, D3D12_COLOR_WRITE_ENABLE_ALL
        };
        gp.BlendState.RenderTarget[1].BlendEnable = FALSE;
        gp.BlendState.RenderTarget[1].RenderTargetWriteMask = 0;
        hr = device->CreateGraphicsPipelineState(&gp, IID_PPV_ARGS(&infiniteGridPso));
        if (FAILED(hr)) { outError = "Create infinite grid PSO failed: " + HrToHex(hr); return false; }

        // --- Post-process (Bloom + ACES Filmic Compose) root signature & PSOs ---
        D3D12_DESCRIPTOR_RANGE pRanges[2]{};
        pRanges[0] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
        pRanges[1] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
        D3D12_ROOT_PARAMETER pParams[3]{};
        pParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        pParams[0].Descriptor.ShaderRegister = 0;
        pParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        pParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        pParams[1].DescriptorTable = {1, &pRanges[0]};
        pParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        pParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        pParams[2].DescriptorTable = {1, &pRanges[1]};
        pParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC pSampler = samplers[2];
        pSampler.ShaderRegister = 0;
        D3D12_ROOT_SIGNATURE_DESC pRootDesc{3, pParams, 1, &pSampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        sigBlob.Reset();
        hr = D3D12SerializeRootSignature(&pRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize post root sig failed: " + HrToHex(hr); return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&postRootSignature));
        if (FAILED(hr)) { outError = "Create post root sig failed: " + HrToHex(hr); return false; }

        D3D12_DEPTH_STENCIL_DESC noDepth{};
        noDepth.DepthEnable = FALSE;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pp{};
        pp.pRootSignature = postRootSignature.Get();
        pp.VS = {fsVS->GetBufferPointer(), fsVS->GetBufferSize()};
        pp.PS = {postPS->GetBufferPointer(), postPS->GetBufferSize()};
        pp.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pp.SampleMask = UINT_MAX;
        pp.RasterizerState = rast;
        pp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pp.DepthStencilState = noDepth;
        pp.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pp.NumRenderTargets = 1;
        pp.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        pp.SampleDesc.Count = 1;
        hr = device->CreateGraphicsPipelineState(&pp, IID_PPV_ARGS(&postBloomPso));
        if (FAILED(hr)) { outError = "Create bloom PSO failed: " + HrToHex(hr); return false; }

        pp.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        hr = device->CreateGraphicsPipelineState(&pp, IID_PPV_ARGS(&postComposePso));
        if (FAILED(hr)) { outError = "Create compose PSO failed: " + HrToHex(hr); return false; }

        // --- Procedural Sky root signature & PSOs ---
        D3D12_ROOT_PARAMETER skyParam{};
        skyParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        skyParam.Descriptor.ShaderRegister = 0;
        skyParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC skyRootDesc{1, &skyParam, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        sigBlob.Reset();
        hr = D3D12SerializeRootSignature(&skyRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize sky root sig failed: " + HrToHex(hr); return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&skyRootSignature));
        if (FAILED(hr)) { outError = "Create sky root sig failed: " + HrToHex(hr); return false; }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC sp{};
        sp.pRootSignature = skyRootSignature.Get();
        sp.VS = {skyVS->GetBufferPointer(), skyVS->GetBufferSize()};
        sp.PS = {skyPS->GetBufferPointer(), skyPS->GetBufferSize()};
        sp.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        sp.SampleMask = UINT_MAX;
        sp.RasterizerState = rast;
        sp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        sp.DepthStencilState = noDepth;
        sp.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        sp.NumRenderTargets = 1;
        sp.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        sp.SampleDesc.Count = 1;
        hr = device->CreateGraphicsPipelineState(&sp, IID_PPV_ARGS(&skyPsoRefl));
        if (FAILED(hr)) { outError = "Create sky reflection PSO failed: " + HrToHex(hr); return false; }

        sp.SampleDesc.Count = msaaActive;
        hr = device->CreateGraphicsPipelineState(&sp, IID_PPV_ARGS(&skyPsoMain));
        if (FAILED(hr)) { outError = "Create sky main PSO failed: " + HrToHex(hr); return false; }

        // --- Billboard Particle root signature & PSOs (alpha smoke/spray + additive nitro/fire) ---
        D3D12_ROOT_PARAMETER ptParam{};
        ptParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        ptParam.Descriptor.ShaderRegister = 0;
        ptParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC ptRootDesc{1, &ptParam, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        sigBlob.Reset();
        hr = D3D12SerializeRootSignature(&ptRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize particle root sig failed: " + HrToHex(hr); return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&particleRootSignature));
        if (FAILED(hr)) { outError = "Create particle root sig failed: " + HrToHex(hr); return false; }

        const D3D12_INPUT_ELEMENT_DESC ptLayout[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,          0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_DEPTH_STENCIL_DESC ptDepth{};
        ptDepth.DepthEnable = TRUE;
        ptDepth.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        ptDepth.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

        D3D12_BLEND_DESC ptAlphaBlend{};
        ptAlphaBlend.RenderTarget[0].BlendEnable = TRUE;
        ptAlphaBlend.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
        ptAlphaBlend.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        ptAlphaBlend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
        ptAlphaBlend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
        ptAlphaBlend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        ptAlphaBlend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
        ptAlphaBlend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        ptAlphaBlend.RenderTarget[1].RenderTargetWriteMask = 0;

        D3D12_BLEND_DESC ptAddBlend = ptAlphaBlend;
        ptAddBlend.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
        ptAddBlend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC ptp = mp;
        ptp.pRootSignature = particleRootSignature.Get();
        ptp.VS = {ptVS->GetBufferPointer(), ptVS->GetBufferSize()};
        ptp.PS = {ptPS->GetBufferPointer(), ptPS->GetBufferSize()};
        ptp.InputLayout = {ptLayout, _countof(ptLayout)};
        ptp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        ptp.DepthStencilState = ptDepth;
        ptp.BlendState = ptAlphaBlend;
        hr = device->CreateGraphicsPipelineState(&ptp, IID_PPV_ARGS(&particleAlphaPso));
        if (FAILED(hr)) { outError = "Create particle alpha PSO failed: " + HrToHex(hr); return false; }

        ptp.BlendState = ptAddBlend;
        hr = device->CreateGraphicsPipelineState(&ptp, IID_PPV_ARGS(&particleAddPso));
        if (FAILED(hr)) { outError = "Create particle additive PSO failed: " + HrToHex(hr); return false; }

        // --- Falling Rain Streak root signature & PSO (camera-wrapped 3D line-list) ---
        D3D12_ROOT_PARAMETER rnParam{};
        rnParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        rnParam.Descriptor.ShaderRegister = 0;
        rnParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC rnRootDesc{1, &rnParam, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        sigBlob.Reset();
        hr = D3D12SerializeRootSignature(&rnRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize rain root sig failed: " + HrToHex(hr); return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&rainRootSignature));
        if (FAILED(hr)) { outError = "Create rain root sig failed: " + HrToHex(hr); return false; }

        const D3D12_INPUT_ELEMENT_DESC rnLayout[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32_FLOAT,       0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC rnp = ptp;
        rnp.pRootSignature = rainRootSignature.Get();
        rnp.VS = {rnVS->GetBufferPointer(), rnVS->GetBufferSize()};
        rnp.PS = {rnPS->GetBufferPointer(), rnPS->GetBufferSize()};
        rnp.InputLayout = {rnLayout, _countof(rnLayout)};
        rnp.BlendState = ptAlphaBlend;
        rnp.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        hr = device->CreateGraphicsPipelineState(&rnp, IID_PPV_ARGS(&rainPso));
        if (FAILED(hr)) { outError = "Create rain PSO failed: " + HrToHex(hr); return false; }

        // --- Dynamic Swaying & Trampled Grass root signature & PSO ---
        D3D12_DESCRIPTOR_RANGE grRanges[2]{};
        grRanges[0] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
        grRanges[1] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
        D3D12_ROOT_PARAMETER grParams[3]{};
        grParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        grParams[0].Descriptor.ShaderRegister = 0;
        grParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        grParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        grParams[1].DescriptorTable = {1, &grRanges[0]};
        grParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        grParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        grParams[2].DescriptorTable = {1, &grRanges[1]};
        grParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_STATIC_SAMPLER_DESC grSampler = pSampler;
        grSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC grRootDesc{3, grParams, 1, &grSampler, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        sigBlob.Reset();
        hr = D3D12SerializeRootSignature(&grRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize grass root sig failed: " + HrToHex(hr); return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&grassRootSignature));
        if (FAILED(hr)) { outError = "Create grass root sig failed: " + HrToHex(hr); return false; }

        const D3D12_INPUT_ELEMENT_DESC grLayout[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR",    0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC grp = mp;
        grp.pRootSignature = grassRootSignature.Get();
        grp.VS = {grVS->GetBufferPointer(), grVS->GetBufferSize()};
        grp.PS = {grPS->GetBufferPointer(), grPS->GetBufferSize()};
        grp.InputLayout = {grLayout, _countof(grLayout)};
        grp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        hr = device->CreateGraphicsPipelineState(&grp, IID_PPV_ARGS(&grassPso));
        if (FAILED(hr)) { outError = "Create grass PSO failed: " + HrToHex(hr); return false; }

        // --- HUD root signature & PSO ---
        D3D12_ROOT_PARAMETER hudParam{};
        hudParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        hudParam.DescriptorTable = {1, &srvRanges[0]};
        hudParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC hudRootDesc{1, &hudParam, 1, &pSampler, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        sigBlob.Reset();
        hr = D3D12SerializeRootSignature(&hudRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize HUD root sig failed: " + HrToHex(hr); return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&hudRootSignature));
        if (FAILED(hr)) { outError = "Create HUD root sig failed: " + HrToHex(hr); return false; }

        const D3D12_INPUT_ELEMENT_DESC hudLayout[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,          0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_BLEND_DESC alphaBlend{};
        alphaBlend.RenderTarget[0].BlendEnable = TRUE;
        alphaBlend.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
        alphaBlend.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        alphaBlend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
        alphaBlend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
        alphaBlend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        alphaBlend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
        alphaBlend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC hp = pp;
        hp.pRootSignature = hudRootSignature.Get();
        hp.VS = {hudVS->GetBufferPointer(), hudVS->GetBufferSize()};
        hp.PS = {hudPS->GetBufferPointer(), hudPS->GetBufferSize()};
        hp.BlendState = alphaBlend;
        hp.InputLayout = {hudLayout, _countof(hudLayout)};
        hr = device->CreateGraphicsPipelineState(&hp, IID_PPV_ARGS(&hudPso));
        if (FAILED(hr)) { outError = "Create HUD PSO failed: " + HrToHex(hr); return false; }

        // --- Paper 2D / Flipbook Sprite root signature & PSO ---
        D3D12_DESCRIPTOR_RANGE spSrvRange{};
        spSrvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        spSrvRange.NumDescriptors = 1;
        spSrvRange.BaseShaderRegister = 0;
        D3D12_ROOT_PARAMETER spParams[2]{};
        spParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        spParams[0].Descriptor.ShaderRegister = 0;
        spParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        spParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        spParams[1].DescriptorTable = {1, &spSrvRange};
        spParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC spSamp{};
        spSamp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        spSamp.AddressU = spSamp.AddressV = spSamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        spSamp.ShaderRegister = 0;
        spSamp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC spRootDesc{2, spParams, 1, &spSamp, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        sigBlob.Reset();
        hr = D3D12SerializeRootSignature(&spRootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) { outError = "Serialize sprite root sig failed."; return false; }
        hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&spriteRootSignature));
        if (FAILED(hr)) { outError = "Create sprite root sig failed: " + HrToHex(hr); return false; }
        D3D12_INPUT_ELEMENT_DESC spLayout[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC spp = mp;
        spp.pRootSignature = spriteRootSignature.Get();
        spp.VS = {spVS->GetBufferPointer(), spVS->GetBufferSize()};
        spp.PS = {spPS->GetBufferPointer(), spPS->GetBufferSize()};
        spp.InputLayout = {spLayout, _countof(spLayout)};
        spp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        spp.DepthStencilState = ptDepth;
        spp.BlendState = ptAlphaBlend;
        hr = device->CreateGraphicsPipelineState(&spp, IID_PPV_ARGS(&spritePso));
        if (FAILED(hr)) { outError = "Create sprite PSO failed: " + HrToHex(hr); return false; }

        if (progressCb) progressCb(1.0f, "Compiling Shaders...");
        Logger::Instance().Info("DX12 PBR, Soft Shadow, Planar Reflection, Bloom, ACES, and HUD shaders compiled.");
        return true;
    }

    bool CreateStaticGeometry(std::string& outError) {
        if (FAILED(commandAllocators[0]->Reset()) || FAILED(commandList->Reset(commandAllocators[0].Get(), nullptr))) {
            outError = "Reset cmd list for static geometry failed."; return false;
        }
        std::vector<ComPtr<ID3D12Resource>> staging;
        const PrimitiveType types[6]{
            PrimitiveType::Cube, PrimitiveType::Sphere, PrimitiveType::Pyramid,
            PrimitiveType::Plane, PrimitiveType::Capsule, PrimitiveType::Cylinder
        };
        for (size_t i = 0; i < 6; ++i) {
            const MeshData data = MeshGenerator::CreatePrimitive(types[i]);
            GpuMesh& gpu = primitiveMeshes[i];
            const UINT64 vbSize = data.vertices.size() * sizeof(MeshVertex);
            const UINT64 ibSize = data.indices.size() * sizeof(uint32_t);
            if (!UploadToDefaultBuffer(data.vertices.data(), vbSize, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, gpu.vertexBuffer, staging, outError) ||
                !UploadToDefaultBuffer(data.indices.data(), ibSize, D3D12_RESOURCE_STATE_INDEX_BUFFER, gpu.indexBuffer, staging, outError)) {
                return false;
            }
            gpu.vbv = {gpu.vertexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(vbSize), sizeof(MeshVertex)};
            gpu.ibv = {gpu.indexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(ibSize), DXGI_FORMAT_R32_UINT};
            gpu.indexCount = static_cast<uint32_t>(data.indices.size());
        }

        const auto gridVerts = MeshGenerator::CreateWorldGrid(16, 1.0f);
        const UINT64 gridSize = gridVerts.size() * sizeof(LineVertex);
        if (!UploadToDefaultBuffer(gridVerts.data(), gridSize, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, gridBuffer.vertexBuffer, staging, outError)) return false;
        gridBuffer.vbv = {gridBuffer.vertexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(gridSize), sizeof(LineVertex)};
        gridBuffer.vertexCount = static_cast<uint32_t>(gridVerts.size());

        const auto boundsVerts = MeshGenerator::CreateUnitBoundsLines({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 1.0f});
        const UINT64 boundsSize = boundsVerts.size() * sizeof(LineVertex);
        if (!UploadToDefaultBuffer(boundsVerts.data(), boundsSize, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, boundsBuffer.vertexBuffer, staging, outError)) return false;
        boundsBuffer.vbv = {boundsBuffer.vertexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(boundsSize), sizeof(LineVertex)};
        boundsBuffer.vertexCount = static_cast<uint32_t>(boundsVerts.size());

        {
            const MeshData camData = MeshGenerator::CreateCameraModel();
            const UINT64 vbSize = camData.vertices.size() * sizeof(MeshVertex);
            const UINT64 ibSize = camData.indices.size() * sizeof(uint32_t);
            if (!UploadToDefaultBuffer(camData.vertices.data(), vbSize, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, cameraIconMesh.vertexBuffer, staging, outError) ||
                !UploadToDefaultBuffer(camData.indices.data(), ibSize, D3D12_RESOURCE_STATE_INDEX_BUFFER, cameraIconMesh.indexBuffer, staging, outError)) {
                return false;
            }
            cameraIconMesh.vbv = {cameraIconMesh.vertexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(vbSize), sizeof(MeshVertex)};
            cameraIconMesh.ibv = {cameraIconMesh.indexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(ibSize), DXGI_FORMAT_R32_UINT};
            cameraIconMesh.indexCount = static_cast<uint32_t>(camData.indices.size());
            cameraIconMesh.boundsMin = camData.boundsMin;
            cameraIconMesh.boundsMax = camData.boundsMax;
        }

        commandList->Close();
        ID3D12CommandList* lists[]{commandList.Get()};
        commandQueue->ExecuteCommandLists(1, lists);
        WaitForGpu();
        return true;
    }

    // Screen-space HUD helpers
    void AppendHudRect(std::vector<HudVertex>& verts, float x0, float y0, float x1, float y1,
                       float r, float g, float b, float a) const {
        const float w = static_cast<float>(stats.viewportWidth);
        const float h = static_cast<float>(stats.viewportHeight);
        const float nx0 = (x0 / w) * 2.0f - 1.0f, ny0 = 1.0f - (y0 / h) * 2.0f;
        const float nx1 = (x1 / w) * 2.0f - 1.0f, ny1 = 1.0f - (y1 / h) * 2.0f;
        verts.push_back({nx0, ny0, 0, 0, r, g, b, a, 0});
        verts.push_back({nx1, ny0, 0, 0, r, g, b, a, 0});
        verts.push_back({nx1, ny1, 0, 0, r, g, b, a, 0});
        verts.push_back({nx0, ny0, 0, 0, r, g, b, a, 0});
        verts.push_back({nx1, ny1, 0, 0, r, g, b, a, 0});
        verts.push_back({nx0, ny1, 0, 0, r, g, b, a, 0});
    }

    void AppendHudThickLine(std::vector<HudVertex>& verts, float x0, float y0, float x1, float y1,
                            float halfThickness, float r, float g, float b, float a) const {
        const float dx = x1 - x0, dy = y1 - y0;
        const float len = std::hypot(dx, dy);
        if (len < 0.001f) return;
        const float px = (-dy / len) * halfThickness, py = (dx / len) * halfThickness;
        const float w = static_cast<float>(stats.viewportWidth), h = static_cast<float>(stats.viewportHeight);
        auto n = [w, h](float x, float y) { return std::pair<float, float>{(x / w) * 2.0f - 1.0f, 1.0f - (y / h) * 2.0f}; };
        const auto p0 = n(x0 + px, y0 + py), p1 = n(x1 + px, y1 + py), p2 = n(x1 - px, y1 - py), p3 = n(x0 - px, y0 - py);
        verts.push_back({p0.first, p0.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p1.first, p1.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p2.first, p2.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p0.first, p0.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p2.first, p2.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p3.first, p3.second, 0, 0, r, g, b, a, 0});
    }

    void AppendHudDisc(std::vector<HudVertex>& verts, float cx, float cy, float radius, int segs,
                       float r, float g, float b, float a) const {
        const float w = static_cast<float>(stats.viewportWidth), h = static_cast<float>(stats.viewportHeight);
        const float ncx = (cx / w) * 2.0f - 1.0f, ncy = 1.0f - (cy / h) * 2.0f;
        constexpr float kTwoPi = 6.28318530718f;
        for (int i = 0; i < segs; ++i) {
            const float a0 = (static_cast<float>(i) / segs) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / segs) * kTwoPi;
            verts.push_back({ncx, ncy, 0, 0, r, g, b, a, 0});
            verts.push_back({((cx + std::cos(a0) * radius) / w) * 2.0f - 1.0f, 1.0f - ((cy + std::sin(a0) * radius) / h) * 2.0f, 0, 0, r, g, b, a, 0});
            verts.push_back({((cx + std::cos(a1) * radius) / w) * 2.0f - 1.0f, 1.0f - ((cy + std::sin(a1) * radius) / h) * 2.0f, 0, 0, r, g, b, a, 0});
        }
    }

    void AppendHudTriangle(std::vector<HudVertex>& verts, float x0, float y0, float x1, float y1, float x2, float y2,
                           float r, float g, float b, float a) const {
        const float w = static_cast<float>(stats.viewportWidth), h = static_cast<float>(stats.viewportHeight);
        verts.push_back({(x0 / w) * 2.0f - 1.0f, 1.0f - (y0 / h) * 2.0f, 0, 0, r, g, b, a, 0});
        verts.push_back({(x1 / w) * 2.0f - 1.0f, 1.0f - (y1 / h) * 2.0f, 0, 0, r, g, b, a, 0});
        verts.push_back({(x2 / w) * 2.0f - 1.0f, 1.0f - (y2 / h) * 2.0f, 0, 0, r, g, b, a, 0});
    }

    float HudFontUnitScale() const {
        return 16.0f / static_cast<float>(std::max(1u, fontAtlas.PixelHeight()));
    }

    void AppendHudText(std::vector<HudVertex>& verts, const std::string& text,
                       float startX, float baselineY, float r, float g, float b, float a) const {
        AppendHudTextScaled(verts, text, startX, baselineY - fontAtlas.Ascent() * 0.36f * HudFontUnitScale(), 1.0f, 0, r, g, b, a);
    }

    void AppendHudTextScaled(std::vector<HudVertex>& verts, const std::string& text,
                             float x, float y, float scale, int align, float r, float g, float b, float a) const {
        if (!fontReady || text.empty() || scale <= 0.01f) return;
        const float w = static_cast<float>(stats.viewportWidth), h = static_cast<float>(stats.viewportHeight);
        const float effScale = scale * HudFontUnitScale();
        const float textW = fontAtlas.MeasureTextWidth(text) * effScale;
        float penX = x;
        if (align == 1) penX -= textW * 0.5f;
        else if (align == 2) penX -= textW;
        const float baselineY = y + fontAtlas.Ascent() * 0.36f * effScale;
        const bool snapPx = (effScale <= 1.05f);
        for (char32_t cp : FontAtlas::DecodeUtf8(text)) {
            const GlyphMetric* gm = fontAtlas.FindGlyph(cp);
            if (!gm) continue;
            if (gm->width > 0 && gm->height > 0 && verts.size() + 6 <= kMaxHudVertices) {
                float x0 = penX + static_cast<float>(gm->bearingX) * effScale;
                float y0 = baselineY - static_cast<float>(gm->bearingY) * effScale;
                if (snapPx) {
                    x0 = std::round(x0);
                    y0 = std::round(y0);
                }
                const float gw = static_cast<float>(gm->width) * effScale;
                const float gh = static_cast<float>(gm->height) * effScale;
                const float nx0 = (x0 / w) * 2.0f - 1.0f, ny0 = 1.0f - (y0 / h) * 2.0f;
                const float nx1 = ((x0 + gw) / w) * 2.0f - 1.0f, ny1 = 1.0f - ((y0 + gh) / h) * 2.0f;
                verts.push_back({nx0, ny0, gm->u0, gm->v0, r, g, b, a, 1});
                verts.push_back({nx1, ny0, gm->u1, gm->v0, r, g, b, a, 1});
                verts.push_back({nx1, ny1, gm->u1, gm->v1, r, g, b, a, 1});
                verts.push_back({nx0, ny0, gm->u0, gm->v0, r, g, b, a, 1});
                verts.push_back({nx1, ny1, gm->u1, gm->v1, r, g, b, a, 1});
                verts.push_back({nx0, ny1, gm->u0, gm->v1, r, g, b, a, 1});
            }
            penX += gm->advanceX * effScale;
        }
    }

    void AppendHudSkewRect(std::vector<HudVertex>& verts, float x, float y, float rw, float rh, float skewPx,
                           float r, float g, float b, float a) const {
        if (verts.size() + 6 > kMaxHudVertices) return;
        const float w = static_cast<float>(stats.viewportWidth), h = static_cast<float>(stats.viewportHeight);
        auto n = [w, h](float px, float py) { return std::pair<float, float>{(px / w) * 2.0f - 1.0f, 1.0f - (py / h) * 2.0f}; };
        const auto p0 = n(x + skewPx, y);
        const auto p1 = n(x + rw + skewPx, y);
        const auto p2 = n(x + rw, y + rh);
        const auto p3 = n(x, y + rh);
        verts.push_back({p0.first, p0.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p1.first, p1.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p2.first, p2.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p0.first, p0.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p2.first, p2.second, 0, 0, r, g, b, a, 0});
        verts.push_back({p3.first, p3.second, 0, 0, r, g, b, a, 0});
    }

    void AppendHudArc(std::vector<HudVertex>& verts, float cx, float cy, float radius,
                      float startDeg, float endDeg, float thickness, int segs,
                      float r, float g, float b, float a) const {
        const int nSeg = std::clamp(segs, 4, 72);
        const float halfT = std::max(0.5f, thickness * 0.5f);
        const float a0r = startDeg * kDegToRad;
        const float a1r = endDeg * kDegToRad;
        for (int i = 0; i < nSeg; ++i) {
            if (verts.size() + 6 > kMaxHudVertices) break;
            const float t0 = a0r + (a1r - a0r) * (static_cast<float>(i) / nSeg);
            const float t1 = a0r + (a1r - a0r) * (static_cast<float>(i + 1) / nSeg);
            AppendHudThickLine(verts, cx + std::cos(t0) * radius, cy + std::sin(t0) * radius,
                               cx + std::cos(t1) * radius, cy + std::sin(t1) * radius, halfT, r, g, b, a);
        }
    }

    void AppendAxisGizmoOverlay(std::vector<HudVertex>& verts, const Camera& camera) const {
        if (stats.viewportWidth < 120 || stats.viewportHeight < 120) return;
        const float cx = static_cast<float>(stats.viewportWidth) - 60.0f, cy = 60.0f, axisLen = 30.0f;
        AppendHudDisc(verts, cx, cy, 46.0f, 28, 0.07f, 0.08f, 0.11f, 0.68f);
        const auto right = camera.GetRight(), up = camera.GetUp(), fwd = camera.GetForward();
        auto dot3 = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        struct AxisDraw { const char* label; std::array<float, 3> dir; float r, g, b; float depth; bool pos; };
        std::array<AxisDraw, 6> axes{{
            {"X", {1,0,0}, 0.92f, 0.30f, 0.30f, 0, true}, {"Y", {0,1,0}, 0.34f, 0.82f, 0.42f, 0, true},
            {"Z", {0,0,1}, 0.32f, 0.58f, 0.98f, 0, true}, {"", {-1,0,0}, 0.52f, 0.22f, 0.22f, 0, false},
            {"", {0,-1,0}, 0.24f, 0.46f, 0.28f, 0, false}, {"", {0,0,-1}, 0.22f, 0.34f, 0.56f, 0, false}
        }};
        for (auto& a : axes) a.depth = dot3(a.dir, fwd);
        std::sort(axes.begin(), axes.end(), [](const AxisDraw& a, const AxisDraw& b) { return a.depth > b.depth; });
        for (const auto& a : axes) {
            const float ex = cx + dot3(a.dir, right) * axisLen, ey = cy - dot3(a.dir, up) * axisLen;
            if (a.pos) {
                AppendHudThickLine(verts, cx, cy, ex, ey, 1.6f, a.r, a.g, a.b, 0.96f);
                AppendHudDisc(verts, ex, ey, 8.5f, 16, a.r, a.g, a.b, 0.98f);
                if (fontReady) AppendHudText(verts, a.label, ex - fontAtlas.MeasureTextWidth(a.label) * HudFontUnitScale() * 0.5f, ey + fontAtlas.Ascent() * HudFontUnitScale() * 0.38f, 0.05f, 0.06f, 0.08f, 1.0f);
            } else {
                AppendHudThickLine(verts, cx, cy, ex, ey, 1.1f, a.r, a.g, a.b, 0.55f);
                AppendHudDisc(verts, ex, ey, 3.8f, 12, a.r, a.g, a.b, 0.65f);
            }
        }
        AppendHudDisc(verts, cx, cy, 3.0f, 12, 0.85f, 0.88f, 0.94f, 0.95f);
    }

    void AppendEntityTransformGizmoAt(std::vector<HudVertex>& verts, const Camera& camera, const std::array<float, 3>& origin,
                                      GizmoMode mode, GizmoAxis highlightedAxis) const {
        const float vw = static_cast<float>(stats.viewportWidth), vh = static_cast<float>(stats.viewportHeight);
        const float worldRadius = TransformGizmo::ComputeWorldRadius(camera, origin);
        auto axisCol = [highlightedAxis](GizmoAxis a, float& r, float& g, float& b) {
            if (a == highlightedAxis) { r = 1.0f; g = 0.88f; b = 0.22f; return; }
            if (a == GizmoAxis::X) { r = 0.94f; g = 0.28f; b = 0.28f; }
            else if (a == GizmoAxis::Y) { r = 0.30f; g = 0.85f; b = 0.42f; }
            else { r = 0.30f; g = 0.58f; b = 0.98f; }
        };
        const GizmoAxis axes[3]{GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z};
        if (mode == GizmoMode::Translate || mode == GizmoMode::Scale) {
            float ox = 0, oy = 0;
            if (!TransformGizmo::ProjectToScreen(camera, origin, vw, vh, ox, oy)) return;
            for (GizmoAxis axis : axes) {
                const auto d = TransformGizmo::AxisDirection(axis);
                float tx = 0, ty = 0;
                if (!TransformGizmo::ProjectToScreen(camera, {origin[0] + d[0] * worldRadius, origin[1] + d[1] * worldRadius, origin[2] + d[2] * worldRadius}, vw, vh, tx, ty)) continue;
                const float dx = tx - ox, dy = ty - oy, len = std::hypot(dx, dy);
                if (len < 3.0f) continue;
                const float ux = dx / len, uy = dy / len, px = -uy, py = ux;
                float r, g, b; axisCol(axis, r, g, b);
                const float sh = (axis == highlightedAxis) ? 2.4f : 1.75f;
                if (mode == GizmoMode::Translate) {
                    const float sx = tx - ux * 14.0f, sy = ty - uy * 14.0f;
                    AppendHudThickLine(verts, ox, oy, sx, sy, sh, r, g, b, 0.96f);
                    AppendHudTriangle(verts, tx, ty, sx + px * 5.5f, sy + py * 5.5f, sx - px * 5.5f, sy - py * 5.5f, r, g, b, 1.0f);
                } else {
                    const float hh = (axis == highlightedAxis) ? 6.5f : 5.2f;
                    AppendHudThickLine(verts, ox, oy, tx - ux * hh, ty - uy * hh, sh, r, g, b, 0.96f);
                    AppendHudRect(verts, tx - hh, ty - hh, tx + hh, ty + hh, r, g, b, 1.0f);
                }
            }
            AppendHudDisc(verts, ox, oy, 4.5f, 14, 0.95f, 0.96f, 0.98f, 0.98f);
            return;
        }
        constexpr int kSeg = 48; constexpr float kTwoPi = 6.28318530718f;
        for (GizmoAxis axis : axes) {
            std::array<float, 3> u{}, v{};
            if (axis == GizmoAxis::X) { u = {0,1,0}; v = {0,0,1}; }
            else if (axis == GizmoAxis::Y) { u = {1,0,0}; v = {0,0,1}; }
            else { u = {1,0,0}; v = {0,1,0}; }
            float r, g, b; axisCol(axis, r, g, b);
            const float ht = (axis == highlightedAxis) ? 2.6f : 1.7f;
            for (int i = 0; i < kSeg; ++i) {
                const float a0 = (static_cast<float>(i) / kSeg) * kTwoPi, a1 = (static_cast<float>(i + 1) / kSeg) * kTwoPi;
                float x0, y0, x1, y1;
                if (!TransformGizmo::ProjectToScreen(camera, {origin[0] + (u[0]*std::cos(a0)+v[0]*std::sin(a0))*worldRadius, origin[1] + (u[1]*std::cos(a0)+v[1]*std::sin(a0))*worldRadius, origin[2] + (u[2]*std::cos(a0)+v[2]*std::sin(a0))*worldRadius}, vw, vh, x0, y0) ||
                    !TransformGizmo::ProjectToScreen(camera, {origin[0] + (u[0]*std::cos(a1)+v[0]*std::sin(a1))*worldRadius, origin[1] + (u[1]*std::cos(a1)+v[1]*std::sin(a1))*worldRadius, origin[2] + (u[2]*std::cos(a1)+v[2]*std::sin(a1))*worldRadius}, vw, vh, x1, y1)) continue;
                AppendHudThickLine(verts, x0, y0, x1, y1, ht, r, g, b, 0.94f);
            }
        }
    }

    bool ReadBackBufferToRgba(ID3D12Resource* backBuffer, ImageRGBA& outImg) {
        const D3D12_RESOURCE_DESC desc = backBuffer->GetDesc();
        const uint32_t w = static_cast<uint32_t>(desc.Width), h = static_cast<uint32_t>(desc.Height);
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{}; UINT rows = 0; UINT64 rowSz = 0, total = 0;
        device->GetCopyableFootprints(&desc, 0, 1, 0, &fp, &rows, &rowSz, &total);

        ComPtr<ID3D12Resource> readback;
        const auto rh = MakeHeapProps(D3D12_HEAP_TYPE_READBACK);
        const auto rd = MakeBufferDesc(total);
        if (FAILED(device->CreateCommittedResource(&rh, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)))) return false;

        auto toSrc = MakeTransition(backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        commandList->ResourceBarrier(1, &toSrc);
        D3D12_TEXTURE_COPY_LOCATION dst{readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, fp};
        D3D12_TEXTURE_COPY_LOCATION src{backBuffer, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
        commandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        auto toPres = MakeTransition(backBuffer, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
        commandList->ResourceBarrier(1, &toPres);
        if (FAILED(commandList->Close())) return false;
        ID3D12CommandList* lists[]{commandList.Get()};
        commandQueue->ExecuteCommandLists(1, lists);
        WaitForGpu();

        uint8_t* mapped = nullptr; D3D12_RANGE rr{0, static_cast<SIZE_T>(total)};
        if (FAILED(readback->Map(0, &rr, reinterpret_cast<void**>(&mapped)))) return false;
        outImg.width = w; outImg.height = h; outImg.pixels.resize(static_cast<size_t>(w) * h * 4);
        for (uint32_t y = 0; y < h; ++y) {
            std::memcpy(outImg.pixels.data() + static_cast<size_t>(y) * w * 4,
                        mapped + fp.Offset + static_cast<size_t>(y) * fp.Footprint.RowPitch, static_cast<size_t>(w) * 4);
        }
        readback->Unmap(0, nullptr);
        return true;
    }

    bool SaveBackBufferToPng(ID3D12Resource* backBuffer, const std::string& path) {
        ImageRGBA img;
        if (!ReadBackBufferToRgba(backBuffer, img)) return false;
        std::string err;
        if (!ImageIO::SaveAuto(path, img.width, img.height, img.pixels.data(), err)) { Logger::Instance().Error("Screenshot save failed: " + err); return false; }
        Logger::Instance().Info("Screenshot saved via libpng: " + path);
        return true;
    }

    void ReleaseAll() {
        StopAssetWorkers();
        WaitForDlssInit();
        WaitForGpu();
        dlss.Shutdown(device.Get());
        rayTracing.Shutdown();
        if (frameCbBuffer) { frameCbBuffer->Unmap(0, nullptr); frameCbMapped = nullptr; }
        if (objectCbBuffer) { objectCbBuffer->Unmap(0, nullptr); objectCbMapped = nullptr; }
        if (lineCbBuffer) { lineCbBuffer->Unmap(0, nullptr); lineCbMapped = nullptr; }
        if (debugLineVbBuffer) { debugLineVbBuffer->Unmap(0, nullptr); debugLineVbMapped = nullptr; }
        if (postCbBuffer) { postCbBuffer->Unmap(0, nullptr); postCbMapped = nullptr; }
        if (skyCbBuffer) { skyCbBuffer->Unmap(0, nullptr); skyCbMapped = nullptr; }
        if (particleCbBuffer) { particleCbBuffer->Unmap(0, nullptr); particleCbMapped = nullptr; }
        if (particleVbBuffer) { particleVbBuffer->Unmap(0, nullptr); particleVbMapped = nullptr; }
        if (spriteVbBuffer) { spriteVbBuffer->Unmap(0, nullptr); spriteVbMapped = nullptr; }
        if (rainCbBuffer) { rainCbBuffer->Unmap(0, nullptr); rainCbMapped = nullptr; }
        if (grassCbBuffer) { grassCbBuffer->Unmap(0, nullptr); grassCbMapped = nullptr; }
        if (hudVbBuffer) { hudVbBuffer->Unmap(0, nullptr); hudVbMapped = nullptr; }
        for (auto& [id, dm] : deformedMeshes) {
            (void)id;
            if (dm.gpu.vertexBuffer && dm.vbMapped) { dm.gpu.vertexBuffer->Unmap(0, nullptr); dm.vbMapped = nullptr; }
        }
        deformedMeshes.clear();
        frameCbBuffer.Reset(); objectCbBuffer.Reset(); lineCbBuffer.Reset(); debugLineVbBuffer.Reset(); postCbBuffer.Reset(); skyCbBuffer.Reset();
        particleCbBuffer.Reset(); particleVbBuffer.Reset(); spriteVbBuffer.Reset(); parci.Clear();
        rainCbBuffer.Reset(); rainVbBuffer.Reset(); grassCbBuffer.Reset(); grassVbBuffer.Reset();
        mirrorColor.Reset(); mirrorDepth.Reset(); gameHudCmds.clear();
        hudVbBuffer.Reset();
        textureCache.clear(); failedTexturePaths.clear(); customMeshCache.clear(); failedMeshPaths.clear();
        whiteTexture.resource.Reset(); flatNormalTexture.resource.Reset(); fontTexture.resource.Reset();
        fontReady = false; nextTextureSlot = kSrvFirstUserTextureSlot;
        for (auto& m : primitiveMeshes) { m.vertexBuffer.Reset(); m.indexBuffer.Reset(); }
        cameraIconMesh.vertexBuffer.Reset(); cameraIconMesh.indexBuffer.Reset();
        gridBuffer.vertexBuffer.Reset(); boundsBuffer.vertexBuffer.Reset();
        shadowDepth.Reset();
        hudPso.Reset(); hudRootSignature.Reset();
        spritePso.Reset(); spriteRootSignature.Reset();
        postBloomPso.Reset(); postComposePso.Reset(); postRootSignature.Reset();
        skyPsoMain.Reset(); skyPsoRefl.Reset(); skyRootSignature.Reset();
        particleAlphaPso.Reset(); particleAddPso.Reset(); particleRootSignature.Reset();
        rainPso.Reset(); rainRootSignature.Reset();
        grassPso.Reset(); grassRootSignature.Reset();
        shadowPso.Reset(); meshPsoMain.Reset(); meshPsoWireframe.Reset(); meshPsoRefl.Reset(); linePso.Reset(); infiniteGridPso.Reset(); meshRootSignature.Reset();
        ReleaseViewportTargets();
        commandList.Reset();
        for (auto& a : commandAllocators) a.Reset();
        fence.Reset();
        if (fenceEvent) { CloseHandle(fenceEvent); fenceEvent = nullptr; }
        srvHeap.Reset(); dsvHeap.Reset(); auxRtvHeap.Reset(); rtvHeap.Reset();
        swapChain.Reset(); commandQueue.Reset(); device.Reset(); factory.Reset();
        freeSrvSlots.clear();
        prevEntityWorlds.clear();
        initialized = false; hasLastFrame = false; hasPrevViewProj = false;
    }
};

DX12Renderer::DX12Renderer() : impl_(std::make_unique<Impl>()) {}
DX12Renderer::~DX12Renderer() { Shutdown(); }

void DX12Renderer::SetShaderCacheDir(const std::string& dirPath) {
    std::lock_guard<std::mutex> lock(gShaderCacheMutex);
    gShaderCacheCustomDir = dirPath;
}

std::string DX12Renderer::GetShaderCacheDirPath() {
    const auto u8 = GetShaderCacheDir().u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

void DX12Renderer::SetShaderCacheAppName(const std::string& appName) {
    std::lock_guard<std::mutex> lock(gShaderCacheMutex);
    gShaderCacheCustomDir.clear();
    gShaderCacheAppName = SanitizeAppFolderName(appName);
}

bool DX12Renderer::HasAllCachedShaders() {
    const UINT flags = DefaultShaderCompileFlags();
    const auto& jobs = GetShaderJobs();
    std::error_code ec;
    for (const auto& j : jobs) {
        const auto p = ShaderCacheFilePath(j.src, j.entry, j.target, flags);
        if (!std::filesystem::exists(p, ec) || std::filesystem::file_size(p, ec) < 32) {
            return false;
        }
    }
    return true;
}

bool DX12Renderer::InitializeDeviceAndPipelines(std::string& outError, const InitProgressCallback& progressCb) {
    impl_->ReleaseAll();

    UINT flags = 0;
#if defined(_DEBUG)
    ComPtr<ID3D12Debug> dbg;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)))) { dbg->EnableDebugLayer(); flags |= DXGI_CREATE_FACTORY_DEBUG; }
#endif
    HRESULT hr = CreateDXGIFactory2(flags, IID_PPV_ARGS(&impl_->factory));
    if (FAILED(hr)) { outError = "CreateDXGIFactory2 failed: " + HrToHex(hr); return false; }

    ComPtr<IDXGIAdapter1> adapter;
    D3D_FEATURE_LEVEL chosen = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL cands[]{D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_0};
    for (UINT idx = 0;; ++idx) {
        ComPtr<IDXGIAdapter1> a;
        if (impl_->factory->EnumAdapterByGpuPreference(idx, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(a->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        for (D3D_FEATURE_LEVEL fl : cands) {
            if (SUCCEEDED(D3D12CreateDevice(a.Get(), fl, __uuidof(ID3D12Device), nullptr))) {
                adapter = a; chosen = fl;
                impl_->stats.adapterName = WideToUtf8(desc.Description);
                impl_->stats.backendName = "DirectX 12";
                impl_->stats.dedicatedVramMB = static_cast<uint32_t>(desc.DedicatedVideoMemory / (1024ull * 1024ull));
                impl_->stats.featureLevel = FeatureLevelName(fl);
                break;
            }
        }
        if (adapter) break;
    }
    if (!adapter) { outError = "No hardware DX12 adapter found."; return false; }

    hr = D3D12CreateDevice(adapter.Get(), chosen, IID_PPV_ARGS(&impl_->device));
    if (FAILED(hr)) { outError = "D3D12CreateDevice failed: " + HrToHex(hr); return false; }
    Logger::Instance().Info("DX12 device created: " + impl_->stats.adapterName + " (" + std::to_string(impl_->stats.dedicatedVramMB) + " MB VRAM, Feature Level " + impl_->stats.featureLevel + ")");
    if (progressCb) progressCb(0.10f, "");

    // Run NVIDIA DLSS NGX initialization asynchronously in the background so startup never blocks 2-3s on NGX.
    // Joined cleanly before SetDlssMode(!Off) and before ReleaseAll() destroys the D3D12 device.
    impl_->StartAsyncDlssInit();

    // Probe and initialize real hardware DXR 1.1 Inline Ray Tracing (RayQuery)
    {
        std::string rtErr;
#if defined(PI_HAS_DXC_DXIL) && PI_HAS_DXC_DXIL
        const bool rtOk = impl_->rayTracing.Initialize(
            impl_->device.Get(),
            DX12Bytecode::kRayTracingCS, DX12Bytecode::kRayTracingCSSize,
            kFullscreenVsSource, std::strlen(kFullscreenVsSource),
            kRtCompositePsSource, std::strlen(kRtCompositePsSource),
            rtErr);
#else
        const bool rtOk = impl_->rayTracing.Initialize(
            impl_->device.Get(), nullptr, 0,
            kFullscreenVsSource, std::strlen(kFullscreenVsSource),
            kRtCompositePsSource, std::strlen(kRtCompositePsSource),
            rtErr);
#endif
        impl_->stats.dxrSupported = impl_->rayTracing.IsSupported();
        if (!rtOk) {
            Logger::Instance().Info("DXR 1.1 unavailable: " + rtErr);
        }
    }

    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(impl_->device->CreateCommandQueue(&qd, IID_PPV_ARGS(&impl_->commandQueue)))) { outError = "CreateCommandQueue failed."; return false; }

    auto mkHeap = [&](D3D12_DESCRIPTOR_HEAP_TYPE t, UINT n, D3D12_DESCRIPTOR_HEAP_FLAGS f, ComPtr<ID3D12DescriptorHeap>& out) {
        D3D12_DESCRIPTOR_HEAP_DESC d{t, n, f, 0};
        return SUCCEEDED(impl_->device->CreateDescriptorHeap(&d, IID_PPV_ARGS(&out)));
    };
    if (!mkHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kFrameCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, impl_->rtvHeap) ||
        !mkHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kAuxRtvCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, impl_->auxRtvHeap) ||
        !mkHeap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kDsvCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, impl_->dsvHeap) ||
        !mkHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kMaxSrvSlots, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, impl_->srvHeap)) {
        outError = "Failed to create DX12 descriptor heaps."; return false;
    }
    impl_->rtvDescriptorSize = impl_->device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    impl_->dsvDescriptorSize = impl_->device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    impl_->srvDescriptorSize = impl_->device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    for (uint32_t i = 0; i < kFrameCount; ++i) {
        if (FAILED(impl_->device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&impl_->commandAllocators[i])))) {
            outError = "CreateCommandAllocator failed."; return false;
        }
    }
    if (FAILED(impl_->device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, impl_->commandAllocators[0].Get(), nullptr, IID_PPV_ARGS(&impl_->commandList)))) {
        outError = "CreateCommandList failed."; return false;
    }
    impl_->commandList->Close();

    if (FAILED(impl_->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&impl_->fence)))) { outError = "CreateFence failed."; return false; }
    impl_->fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (progressCb) progressCb(0.20f, "");

    // Choose MSAA & compile/load all DX12 shaders in parallel (+ DXBC disk cache) BEFORE swap chain creation.
    impl_->ChooseMsaa(impl_->msaaRequested);
    return impl_->CreatePipelines(outError, progressCb);
}

bool DX12Renderer::AttachSwapChainAndFinalize(void* nativeHwnd, uint32_t width, uint32_t height, std::string& outError) {
    if (!nativeHwnd || !impl_->factory || !impl_->commandQueue) {
        outError = "Invalid HWND or DX12 device not initialized.";
        return false;
    }
    impl_->hwnd = static_cast<HWND>(nativeHwnd);
    width = std::max(width, 1u);
    height = std::max(height, 1u);

    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = width; scd.Height = height; scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1; scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = kFrameCount; scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> sc1;
    const HRESULT hr = impl_->factory->CreateSwapChainForHwnd(impl_->commandQueue.Get(), impl_->hwnd, &scd, nullptr, nullptr, &sc1);
    if (FAILED(hr) || FAILED(sc1.As(&impl_->swapChain))) { outError = "CreateSwapChain failed: " + HrToHex(hr); return false; }
    impl_->factory->MakeWindowAssociation(impl_->hwnd, DXGI_MWA_NO_ALT_ENTER);
    impl_->frameIndex = impl_->swapChain->GetCurrentBackBufferIndex();

    if (!impl_->CreateBackBufferAndTargets(width, height, outError) ||
        !impl_->CreateStaticGeometry(outError)) return false;

    const uint8_t white[4]{255, 255, 255, 255};
    const uint8_t flatNorm[4]{128, 128, 255, 255};
    if (!impl_->UploadTexture2D(white, 1, 1, 4, DXGI_FORMAT_R8G8B8A8_UNORM, kSrvWhiteSlot, impl_->whiteTexture, outError) ||
        !impl_->UploadTexture2D(flatNorm, 1, 1, 4, DXGI_FORMAT_R8G8B8A8_UNORM, kSrvFlatNormalSlot, impl_->flatNormalTexture, outError)) return false;

    std::string fontErr;
    if (impl_->fontAtlas.BuildDefault(40, fontErr)) {
        if (impl_->UploadTexture2D(impl_->fontAtlas.Pixels().data(), impl_->fontAtlas.AtlasWidth(), impl_->fontAtlas.AtlasHeight(),
                1, DXGI_FORMAT_R8_UNORM, kSrvFontAtlasSlot, impl_->fontTexture, fontErr)) {
            impl_->fontReady = true;
        }
    }

    if (!impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kFrameCbStride) * 3u * kFrameCount, impl_->frameCbBuffer, &impl_->frameCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kObjectCbStride) * impl_->objectCbSlotsPerFrame * kFrameCount * 2, impl_->objectCbBuffer, &impl_->objectCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kLineCbStride) * 3u * kFrameCount, impl_->lineCbBuffer, &impl_->lineCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(kMaxDebugLineVertices) * sizeof(LineVertex) * kFrameCount, impl_->debugLineVbBuffer, &impl_->debugLineVbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kPostCbStride) * 5u * kFrameCount, impl_->postCbBuffer, &impl_->postCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kSkyCbStride) * 3u * kFrameCount, impl_->skyCbBuffer, &impl_->skyCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kParticleCbStride) * kFrameCount * 2u, impl_->particleCbBuffer, &impl_->particleCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(ParciEngine::kMaxVertices) * sizeof(ParciVertex) * kFrameCount, impl_->particleVbBuffer, &impl_->particleVbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kMaxSpriteVerts) * sizeof(Impl::SpriteVertex) * kFrameCount, impl_->spriteVbBuffer, &impl_->spriteVbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kRainCbStride) * kFrameCount, impl_->rainCbBuffer, &impl_->rainCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(Impl::kGrassCbStride) * kFrameCount, impl_->grassCbBuffer, &impl_->grassCbMapped, outError) ||
        !impl_->CreateUploadBuffer(static_cast<UINT64>(kMaxHudVertices) * sizeof(HudVertex) * kFrameCount, impl_->hudVbBuffer, &impl_->hudVbMapped, outError)) {
        return false;
    }

    // Build two-ring 60,000-blade camera-wrapped swaying/trampled grass VB (90m dense + 280m far field)
    {
        auto hRand = [](uint32_t x, uint32_t y) -> float {
            uint32_t h = (x * 374761393u) ^ (y * 668265263u);
            h = (h ^ (h >> 13)) * 1274126177u;
            return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
        };
        std::vector<GrassVertex> gv;
        gv.reserve(kGrassVertexCount);
        constexpr uint32_t kNearGrassCount = 18000;
        for (uint32_t i = 0; i < kGrassBladeCount; ++i) {
            const bool isFar = (i >= kNearGrassCount);
            const float span = isFar ? 280.0f : 90.0f;
            const float rx = hRand(i, 401u) * span;
            const float rz = hRand(i, 402u) * span;
            const float bh = isFar ? (0.36f + hRand(i, 403u) * 0.42f) : (0.32f + hRand(i, 403u) * 0.36f);
            const float bw = isFar ? (0.075f + hRand(i, 404u) * 0.050f) : (0.055f + hRand(i, 404u) * 0.040f);
            const float dry = hRand(i, 405u);
            const float br = 0.11f + dry * 0.10f;
            const float bg = 0.30f + dry * 0.14f;
            const float bb = 0.05f + dry * 0.04f;
            const float tr = 0.36f + dry * 0.22f;
            const float tg = 0.62f + dry * 0.14f;
            const float tb = 0.14f + dry * 0.06f;
            gv.push_back({rx, span, rz, -bw, 0.0f, 0.0f, br, bg, bb});
            gv.push_back({rx, span, rz,  bw, 0.0f, 0.0f, br, bg, bb});
            gv.push_back({rx, span, rz, 0.0f, bh,  1.0f, tr, tg, tb});
        }
        uint8_t* mapped = nullptr;
        if (!impl_->CreateUploadBuffer(gv.size() * sizeof(GrassVertex), impl_->grassVbBuffer, &mapped, outError)) return false;
        std::memcpy(mapped, gv.data(), gv.size() * sizeof(GrassVertex));
        impl_->grassVbBuffer->Unmap(0, nullptr);
        impl_->grassVbv = {impl_->grassVbBuffer->GetGPUVirtualAddress(), static_cast<UINT>(gv.size() * sizeof(GrassVertex)), sizeof(GrassVertex)};
    }

    // Build static 5,000-streak camera-wrapped rain drop buffer
    {
        auto hRand = [](uint32_t x, uint32_t y) -> float {
            uint32_t h = (x * 374761393u) ^ (y * 668265263u);
            h = (h ^ (h >> 13)) * 1274126177u;
            return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
        };
        std::vector<RainVertex> rainVerts(kRainVertexCount);
        for (uint32_t i = 0; i < kRainDropCount; ++i) {
            const float rx = hRand(i, 201u) * 90.0f;
            const float ry = hRand(i, 202u) * 40.0f;
            const float rz = hRand(i, 203u) * 90.0f;
            rainVerts[i * 2 + 0] = {rx, ry, rz, 0.0f};
            rainVerts[i * 2 + 1] = {rx, ry, rz, 1.0f};
        }
        uint8_t* mapped = nullptr;
        if (!impl_->CreateUploadBuffer(rainVerts.size() * sizeof(RainVertex), impl_->rainVbBuffer, &mapped, outError)) {
            return false;
        }
        std::memcpy(mapped, rainVerts.data(), rainVerts.size() * sizeof(RainVertex));
        impl_->rainVbBuffer->Unmap(0, nullptr);
        impl_->rainVbv = {impl_->rainVbBuffer->GetGPUVirtualAddress(), static_cast<UINT>(rainVerts.size() * sizeof(RainVertex)), sizeof(RainVertex)};
    }

    impl_->initialized = true;
    Logger::Instance().Info("DX12 Anti-Aliasing: " + (impl_->msaaActive > 1 ? (std::to_string(impl_->msaaActive) + "x MSAA") : std::string("Off")));
    Logger::Instance().Info("Pi Engine DX12 renderer initialized (" + std::to_string(width) + "x" + std::to_string(height) + ").");
    return true;
}

bool DX12Renderer::Initialize(void* nativeHwnd, uint32_t width, uint32_t height, std::string& outError,
                              const InitProgressCallback& progressCb) {
    if (!InitializeDeviceAndPipelines(outError, progressCb)) return false;
    return AttachSwapChainAndFinalize(nativeHwnd, width, height, outError);
}

void DX12Renderer::Resize(uint32_t width, uint32_t height) {
    if (!impl_->initialized || width == 0 || height == 0) return;
    const float desiredPct = impl_->IsDlssActive()
        ? 100.0f
        : std::clamp(ConsoleVars::Instance().GetFloat("r.screenpercentage", 100.0f), 50.0f, 100.0f);
    if (width == impl_->stats.viewportWidth && height == impl_->stats.viewportHeight &&
        std::fabs(impl_->appliedScreenPct - desiredPct) <= 0.5f) {
        return;
    }
    impl_->WaitForGpu();
    impl_->dlss.ReleaseFeature();
    impl_->ReleaseViewportTargets();
    if (FAILED(impl_->swapChain->ResizeBuffers(kFrameCount, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, 0))) return;
    impl_->frameIndex = impl_->swapChain->GetCurrentBackBufferIndex();
    std::string err;
    if (!impl_->CreateBackBufferAndTargets(width, height, err)) Logger::Instance().Error(err);
}

void DX12Renderer::RequestScreenshot(const std::string& pngPath) {
    impl_->pendingScreenshotPath = pngPath;
}

bool DX12Renderer::SetMsaaSamples(uint32_t requestedSamples) {
    impl_->msaaRequested = requestedSamples;
    if (!impl_->initialized || impl_->IsDlssActive()) return true;
    impl_->WaitForGpu();
    impl_->shadowPso.Reset(); impl_->meshPsoMain.Reset(); impl_->meshPsoWireframe.Reset(); impl_->meshPsoRefl.Reset(); impl_->linePso.Reset(); impl_->infiniteGridPso.Reset();
    impl_->postBloomPso.Reset(); impl_->postComposePso.Reset(); impl_->hudPso.Reset();
    impl_->skyPsoMain.Reset(); impl_->skyPsoRefl.Reset(); impl_->skyRootSignature.Reset();
    impl_->particleAlphaPso.Reset(); impl_->particleAddPso.Reset(); impl_->particleRootSignature.Reset();
    impl_->spritePso.Reset(); impl_->spriteRootSignature.Reset();
    impl_->rainPso.Reset(); impl_->rainRootSignature.Reset();
    impl_->grassPso.Reset(); impl_->grassRootSignature.Reset();
    impl_->meshRootSignature.Reset(); impl_->postRootSignature.Reset(); impl_->hudRootSignature.Reset();
    impl_->ReleaseViewportTargets();
    std::string err;
    if (!impl_->CreateBackBufferAndTargets(impl_->stats.viewportWidth, impl_->stats.viewportHeight, err) ||
        !impl_->CreatePipelines(err)) {
        Logger::Instance().Error("MSAA switch failed: " + err);
        return false;
    }
    if (impl_->msaaActive < requestedSamples && impl_->msaaActive > 0) {
        Logger::Instance().Warn("DX12 Anti-Aliasing: requested " + std::to_string(requestedSamples) +
            "x MSAA -> active " + std::to_string(impl_->msaaActive) + "x MSAA (GPU hardware max " +
            std::to_string(impl_->maxSupportedMsaa) + "x).");
    } else {
        Logger::Instance().Info("DX12 Anti-Aliasing switched to " + (impl_->msaaActive > 1 ? (std::to_string(impl_->msaaActive) + "x MSAA") : std::string("Off")));
    }
    return true;
}

uint32_t DX12Renderer::GetMsaaSamples() const { return impl_->msaaActive; }
uint32_t DX12Renderer::GetMaxSupportedMsaaSamples() const {
    return impl_->device ? impl_->ProbeMaxMsaa() : impl_->maxSupportedMsaa;
}

bool DX12Renderer::SetDlssMode(DlssMode mode) {
    if (mode != DlssMode::Off) {
        impl_->WaitForDlssInit();
        if (!impl_->dlssSupportedAtomic.load()) {
            Logger::Instance().Warn("DLSS cannot be enabled: " + impl_->stats.dlssStatus);
            return false;
        }
    }
    impl_->dlssMode = mode;
    if (!impl_->initialized) return true;
    impl_->WaitForGpu();
    impl_->dlss.ReleaseFeature();
    impl_->shadowPso.Reset(); impl_->meshPsoMain.Reset(); impl_->meshPsoWireframe.Reset(); impl_->meshPsoRefl.Reset(); impl_->linePso.Reset(); impl_->infiniteGridPso.Reset();
    impl_->postBloomPso.Reset(); impl_->postComposePso.Reset(); impl_->hudPso.Reset();
    impl_->skyPsoMain.Reset(); impl_->skyPsoRefl.Reset(); impl_->skyRootSignature.Reset();
    impl_->particleAlphaPso.Reset(); impl_->particleAddPso.Reset(); impl_->particleRootSignature.Reset();
    impl_->spritePso.Reset(); impl_->spriteRootSignature.Reset();
    impl_->rainPso.Reset(); impl_->rainRootSignature.Reset();
    impl_->grassPso.Reset(); impl_->grassRootSignature.Reset();
    impl_->meshRootSignature.Reset(); impl_->postRootSignature.Reset(); impl_->hudRootSignature.Reset();
    impl_->ReleaseViewportTargets();
    std::string err;
    if (!impl_->CreateBackBufferAndTargets(impl_->stats.viewportWidth, impl_->stats.viewportHeight, err) ||
        !impl_->CreatePipelines(err)) {
        Logger::Instance().Error("DLSS switch failed: " + err);
        return false;
    }
    Logger::Instance().Info(std::string("DLSS mode set to: ") + DlssModeName(mode) +
        " (" + std::to_string(impl_->renderWidth) + "x" + std::to_string(impl_->renderHeight) +
        " -> " + std::to_string(impl_->stats.viewportWidth) + "x" + std::to_string(impl_->stats.viewportHeight) + ")");
    return true;
}

DlssMode DX12Renderer::GetDlssMode() const { return impl_->IsDlssActive() ? impl_->dlssMode : DlssMode::Off; }
bool DX12Renderer::IsDlssSupported() const { return impl_->dlssSupportedAtomic.load(); }

bool DX12Renderer::RenderFrame(const Scene& scene, const Camera& camera, uint32_t selectedEntityId, const RenderOptions& options) {
    if (!impl_->initialized || !impl_->renderTargets[0] || !impl_->hdrColor || !impl_->meshPsoMain) return false;
    if (impl_->dlssInitDone.load() && impl_->stats.dlssSupported != impl_->dlssSupportedAtomic.load()) {
        impl_->stats.dlssSupported = impl_->dlssSupportedAtomic.load();
        std::lock_guard<std::mutex> lk(impl_->dlssStatusMutex);
        impl_->stats.dlssStatus = impl_->dlssStatusPending;
    }
    if (!impl_->IsDlssActive()) {
        const float desiredPct = std::clamp(ConsoleVars::Instance().GetFloat("r.screenpercentage", 100.0f), 50.0f, 100.0f);
        if (std::fabs(impl_->appliedScreenPct - desiredPct) > 0.5f &&
            impl_->stats.viewportWidth > 0 && impl_->stats.viewportHeight > 0) {
            Resize(impl_->stats.viewportWidth, impl_->stats.viewportHeight);
        }
    }
    const uint32_t outW = impl_->stats.viewportWidth, outH = impl_->stats.viewportHeight;
    const uint32_t renW = impl_->renderWidth, renH = impl_->renderHeight;
    if (outW == 0 || outH == 0 || renW == 0 || renH == 0) return false;

    // Drain up to 8 decoded meshes & 8 textures in ONE batched GPU submit per frame (non-blocking Editor streaming).
    if (impl_->asyncAssetStreaming) {
        impl_->DrainReadyAssetsBatch(8, 8, 6.0);
    }

    // Preload any newly referenced textures (albedo, normal, roughness, AO) & custom meshes.
    struct EntityTexSlots { uint32_t albedo, normal, rough, ao; bool hasAlbedo, hasNormal, hasRough, hasAo; };
    std::unordered_map<uint32_t, EntityTexSlots> entityTexMap;
    std::unordered_map<uint32_t, const GpuMesh*> entityMeshMap;
    std::unordered_map<uint32_t, uint32_t> spriteTexMap;

    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id)) continue;
        EntityTexSlots ts{kSrvWhiteSlot, kSrvFlatNormalSlot, kSrvWhiteSlot, kSrvWhiteSlot, false, false, false, false};
        ts.albedo = impl_->TryResolveTextureSlot(e.material.texturePath, kSrvWhiteSlot, ts.hasAlbedo);
        ts.normal = impl_->TryResolveTextureSlot(e.material.normalMapPath, kSrvFlatNormalSlot, ts.hasNormal);
        ts.rough  = impl_->TryResolveTextureSlot(e.material.roughnessMapPath, kSrvWhiteSlot, ts.hasRough);
        ts.ao     = impl_->TryResolveTextureSlot(e.material.aoMapPath, kSrvWhiteSlot, ts.hasAo);
        entityTexMap[e.id] = ts;
        if (e.sprite.enabled && !e.sprite.texturePath.empty()) {
            bool hasSp = false;
            spriteTexMap[e.id] = impl_->TryResolveTextureSlot(e.sprite.texturePath, kSrvWhiteSlot, hasSp);
        }
        if (e.primitive == PrimitiveType::CustomMesh) {
            if (const GpuMesh* gm = impl_->TryResolveCustomMesh(e.meshPath)) entityMeshMap[e.id] = gm;
        }
    }

    bool grassMaskHasTex = false;
    const uint32_t grassMaskSlot = impl_->grassMaskPath.empty()
        ? kSrvWhiteSlot
        : impl_->TryResolveTextureSlot(impl_->grassMaskPath, kSrvWhiteSlot, grassMaskHasTex);
    bool grassHeightHasTex = false;
    const uint32_t grassHeightSlot = impl_->grassHeightmapPath.empty()
        ? kSrvWhiteSlot
        : impl_->TryResolveTextureSlot(impl_->grassHeightmapPath, kSrvWhiteSlot, grassHeightHasTex);
    if (!impl_->asyncAssetStreaming &&
        !impl_->grassHeightmapPath.empty() && !grassHeightHasTex &&
        impl_->warnedGrassHeightmapPath != impl_->grassHeightmapPath) {
        impl_->warnedGrassHeightmapPath = impl_->grassHeightmapPath;
        Logger::Instance().Warn("Grass heightmap failed to resolve: " + impl_->grassHeightmapPath);
    }

    const uint32_t fi = impl_->frameIndex;
    if (!impl_->WaitForFrame(fi)) return false;

    const auto now = std::chrono::steady_clock::now();
    float deltaMs = 16.6f;
    if (impl_->hasLastFrame) {
        deltaMs = std::chrono::duration<float, std::milli>(now - impl_->lastFrameTime).count();
        impl_->smoothedFrameMs = (impl_->smoothedFrameMs <= 0.0f) ? deltaMs : (impl_->smoothedFrameMs * 0.9f + deltaMs * 0.1f);
        impl_->stats.frameTimeMs = impl_->smoothedFrameMs;
        impl_->stats.fps = (impl_->smoothedFrameMs > 0.001f) ? (1000.0f / impl_->smoothedFrameMs) : 0.0f;
    }
    impl_->lastFrameTime = now;
    impl_->hasLastFrame = true;
    impl_->skyTimeSec += std::clamp(deltaMs * 0.001f, 0.0005f, 0.05f);
    if (impl_->skyTimeSec > 36000.0f) impl_->skyTimeSec -= 36000.0f;

    auto& alloc = impl_->commandAllocators[fi];
    auto& cmd = impl_->commandList;
    if (FAILED(alloc->Reset()) || FAILED(cmd->Reset(alloc.Get(), nullptr))) return false;

    const bool dlssActive = impl_->IsDlssActive();
    const bool useMsaa = (!dlssActive && impl_->msaaActive > 1 && impl_->hdrMsaaColor);
    const LightingSettings& lighting = scene.Lighting();

    // Ensure DLSS feature exists when active.
    bool dlssReadyThisFrame = false;
    if (dlssActive) {
        std::string dlssErr;
        dlssReadyThisFrame = impl_->dlss.EnsureFeature(cmd.Get(), renW, renH, outW, outH, impl_->dlssMode, dlssErr);
    }

    // Halton sub-pixel jitter (only when DLSS active).
    float jitterX = 0.0f, jitterY = 0.0f;
    if (dlssReadyThisFrame) {
        const uint32_t idx = (impl_->jitterIndex++ % 16u) + 1u;
        jitterX = Halton(idx, 2) - 0.5f;
        jitterY = Halton(idx, 3) - 0.5f;
    }

    // Build camera, sun shadow, and mirrored planar reflection matrices.
    const auto camPos = camera.GetPosition();
    const auto camTgt = camera.GetTarget();
    const auto view = DirectX::XMMatrixLookAtLH(
        DirectX::XMVectorSet(camPos[0], camPos[1], camPos[2], 1.0f),
        DirectX::XMVectorSet(camTgt[0], camTgt[1], camTgt[2], 1.0f),
        DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    auto proj = DirectX::XMMatrixPerspectiveFovLH(
        camera.GetFovDeg() * kDegToRad,
        static_cast<float>(outW) / static_cast<float>(outH),
        camera.GetNearPlane(), camera.GetFarPlane());
    const auto unjitteredVP = view * proj;

    if (dlssReadyThisFrame) {
        DirectX::XMFLOAT4X4 pm{};
        DirectX::XMStoreFloat4x4(&pm, proj);
        pm._31 += (2.0f * jitterX) / static_cast<float>(renW);
        pm._32 -= (2.0f * jitterY) / static_cast<float>(renH);
        proj = DirectX::XMLoadFloat4x4(&pm);
    }
    const auto viewProj = view * proj;
    const auto prevVP = impl_->hasPrevViewProj ? DirectX::XMLoadFloat4x4(&impl_->prevViewProj) : unjitteredVP;

    // Collect real scene Light entities (no Directional Light entity => no sun & no directional shadow!).
    bool hasDirLight = false;
    bool dirCastShadows = false;
    DirectX::XMFLOAT3 sunDir{0.4f, 0.8f, -0.4f};
    std::array<float, 3> sunColorSrgb{1.0f, 0.96f, 0.90f};
    float sunIntensity = 0.0f;

    std::array<DirectX::XMFLOAT4, 8> localPosRange{};
    std::array<DirectX::XMFLOAT4, 8> localColInt{};
    std::array<DirectX::XMFLOAT4, 8> localDirCone{};
    uint32_t localLightCount = 0;

    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id) || !e.light.enabled) continue;
        const TransformComponent lwt = GetEntityWorldTransform(scene, e);
        if (e.light.type == LightType::Directional && !hasDirLight) {
            hasDirLight = true;
            sunColorSrgb = e.light.color;
            sunIntensity = std::max(0.0f, e.light.intensity);
            dirCastShadows = e.light.castShadows;
            const auto R = DirectX::XMMatrixRotationRollPitchYaw(
                lwt.rotationDeg[0] * kDegToRad,
                lwt.rotationDeg[1] * kDegToRad,
                0.0f);
            // Direction FROM scene toward light = negative forward vector
            const auto toLight = DirectX::XMVector3Normalize(
                DirectX::XMVector3TransformNormal(DirectX::XMVectorSet(0.0f, 0.0f, -1.0f, 0.0f), R));
            DirectX::XMStoreFloat3(&sunDir, toLight);
            if (sunDir.y < 0.05f) {
                const float el = lwt.rotationDeg[0] * kDegToRad;
                const float az = lwt.rotationDeg[1] * kDegToRad;
                sunDir = {std::cos(el) * std::sin(az), std::max(0.08f, std::sin(el)), -std::cos(el) * std::cos(az)};
            }
        } else if ((e.light.type == LightType::Point || e.light.type == LightType::Spot) && localLightCount < 8) {
            const DirectX::XMFLOAT3 lc = SrgbToLinear(e.light.color);
            localPosRange[localLightCount] = {lwt.position[0], lwt.position[1], lwt.position[2], std::max(0.5f, e.light.range)};
            localColInt[localLightCount] = {lc.x, lc.y, lc.z, std::max(0.0f, e.light.intensity)};
            if (e.light.type == LightType::Spot) {
                const auto R = DirectX::XMMatrixRotationRollPitchYaw(
                    lwt.rotationDeg[0] * kDegToRad,
                    lwt.rotationDeg[1] * kDegToRad,
                    lwt.rotationDeg[2] * kDegToRad);
                const auto d = DirectX::XMVector3Normalize(
                    DirectX::XMVector3TransformNormal(DirectX::XMVectorSet(0.0f, -1.0f, 0.0f, 0.0f), R));
                DirectX::XMFLOAT3 df{}; DirectX::XMStoreFloat3(&df, d);
                localDirCone[localLightCount] = {df.x, df.y, df.z, std::cos(std::clamp(e.light.spotAngleDeg, 5.0f, 85.0f) * kDegToRad)};
            } else {
                localDirCone[localLightCount] = {0.0f, -1.0f, 0.0f, 2.0f}; // Point light marker
            }
            ++localLightCount;
        }
    }

    const auto& cvars = ConsoleVars::Instance();
    const bool activeShadows = hasDirLight && dirCastShadows && sunIntensity > 0.001f && lighting.shadowsEnabled && impl_->techEnabled[4] && cvars.GetBool("r.shadows", true);
    const float ssrScale = std::clamp(cvars.GetFloat("r.planarMix", 1.0f), 0.0f, 1.0f);
    const bool activeRefl = lighting.planarReflectionEnabled && impl_->techEnabled[6] && ssrScale > 0.001f;
    const bool activeBloom = lighting.bloomEnabled && impl_->techEnabled[7] && cvars.GetBool("r.bloom", true);
    const bool activeAces = lighting.acesEnabled && impl_->techEnabled[8];
    const bool activeClouds = lighting.cloudsEnabled && cvars.GetBool("r.clouds", true);
    const bool activeSsao = lighting.ssaoEnabled && cvars.GetBool("r.ssao", true);

    const float shadowSize = std::max(8.0f, lighting.shadowOrthoSize);
    const float shadowRange = std::max(65.0f, shadowSize * 2.6f);
    const float texelWorld = shadowSize / static_cast<float>(kShadowMapSize);
    const float focusX = std::round(camTgt[0] / texelWorld) * texelWorld;
    const float focusY = 0.0f;
    const float focusZ = std::round(camTgt[2] / texelWorld) * texelWorld;
    const DirectX::XMVECTOR shadowUp = (std::fabs(sunDir.y) > 0.99f)
        ? DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f)
        : DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    const auto lightView = DirectX::XMMatrixLookAtLH(
        DirectX::XMVectorSet(focusX + sunDir.x * (shadowRange * 0.45f), focusY + sunDir.y * (shadowRange * 0.45f), focusZ + sunDir.z * (shadowRange * 0.45f), 1.0f),
        DirectX::XMVectorSet(focusX, focusY, focusZ, 1.0f),
        shadowUp);
    const auto lightProj = DirectX::XMMatrixOrthographicLH(shadowSize, shadowSize, 0.5f, shadowRange * 1.35f);
    const auto lightVP = lightView * lightProj;

    // Determine active planar reflection plane Y from the primary reflective entity
    float reflPlaneY = 0.0f;
    float bestReflScore = -1.0f;
    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id) || !e.material.planarReflective || e.material.reflectivity <= 0.001f) continue;
        const TransformComponent wtf = GetEntityWorldTransform(scene, e);
        const float area = std::fabs(wtf.scale[0] * wtf.scale[2]);
        const float dx = wtf.position[0] - camPos[0];
        const float dz = wtf.position[2] - camPos[2];
        const float dist = std::sqrt(dx * dx + dz * dz);
        const float score = area / (1.0f + dist * 0.02f);
        if (score > bestReflScore) {
            bestReflScore = score;
            reflPlaneY = wtf.position[1];
        }
    }

    // Mirrored reflection camera across y = reflPlaneY plane
    const auto reflView = DirectX::XMMatrixLookAtLH(
        DirectX::XMVectorSet(camPos[0], 2.0f * reflPlaneY - camPos[1], camPos[2], 1.0f),
        DirectX::XMVectorSet(camTgt[0], 2.0f * reflPlaneY - camTgt[1], camTgt[2], 1.0f),
        DirectX::XMVectorSet(0.0f, -1.0f, 0.0f, 0.0f));
    const auto reflProj = DirectX::XMMatrixPerspectiveFovLH(
        camera.GetFovDeg() * kDegToRad,
        static_cast<float>(outW) / static_cast<float>(outH),
        camera.GetNearPlane(), camera.GetFarPlane());
    const auto reflVP = reflView * reflProj;

    const DirectX::XMFLOAT3 sunColLin = SrgbToLinear(sunColorSrgb);
    const DirectX::XMFLOAT3 bgDryLin = SrgbToLinear(lighting.backgroundColor);
    const float rainAmt = std::clamp(impl_->rainIntensity, 0.0f, 1.0f);
    const DirectX::XMFLOAT3 bgLin{
        bgDryLin.x + (0.041f - bgDryLin.x) * rainAmt,
        bgDryLin.y + (0.052f - bgDryLin.y) * rainAmt,
        bgDryLin.z + (0.078f - bgDryLin.z) * rainAmt
    };
    const float activeSunInt = sunIntensity * (1.0f - 0.65f * rainAmt);
    const float activeFog = std::max(0.0f, lighting.fogDensity) * (1.0f + 1.8f * rainAmt);
    const float nightAmt = TimeOfDay::ComputeEffectiveNightFactor(lighting);

    auto writeFrameCb = [&](uint32_t cbIdx, const DirectX::XMMATRIX& vpMat, float isReflPass) {
        FrameConstants fcb{};
        DirectX::XMStoreFloat4x4(&fcb.viewProj, vpMat);
        DirectX::XMStoreFloat4x4(&fcb.prevViewProj, prevVP);
        DirectX::XMStoreFloat4x4(&fcb.lightViewProj, lightVP);
        DirectX::XMStoreFloat4x4(&fcb.reflectionViewProj, reflVP);
        fcb.cameraPos = {camPos[0], camPos[1], camPos[2], impl_->skyTimeSec};
        fcb.sunDirAndIntensity = {sunDir.x, sunDir.y, sunDir.z, activeSunInt};
        fcb.sunColorAndAmbient = {sunColLin.x, sunColLin.y, sunColLin.z, lighting.ambientIntensity};
        fcb.backgroundColor = {bgLin.x, bgLin.y, bgLin.z, reflPlaneY};
        fcb.shadowParams = {activeShadows ? 1.0f : 0.0f, lighting.shadowStrength, 1.0f / static_cast<float>(kShadowMapSize), isReflPass};
        fcb.postParams = {activeBloom ? 1.0f : 0.0f, lighting.bloomThreshold, lighting.bloomIntensity, activeAces ? 1.0f : 0.0f};
        const float jNdcX = (cbIdx == 0 && dlssReadyThisFrame) ? ((2.0f * jitterX) / static_cast<float>(renW)) : 0.0f;
        const float jNdcY = (cbIdx == 0 && dlssReadyThisFrame) ? ((-2.0f * jitterY) / static_cast<float>(renH)) : 0.0f;
        fcb.renderParams = {lighting.exposure, activeRefl ? 1.0f : 0.0f, jNdcX, jNdcY};
        fcb.lightMeta = {
            static_cast<float>(localLightCount),
            activeFog,
            activeSsao ? lighting.ssaoIntensity : 0.0f,
            std::max(0.15f, lighting.ssaoRadius)
        };
        fcb.lightPosRange = localPosRange;
        fcb.lightColorInt = localColInt;
        fcb.lightDirCone = localDirCone;
        const uint64_t off = (static_cast<uint64_t>(fi) * 3u + cbIdx) * Impl::kFrameCbStride;
        std::memcpy(impl_->frameCbMapped + off, &fcb, sizeof(fcb));
        return impl_->frameCbBuffer->GetGPUVirtualAddress() + off;
    };

    const D3D12_GPU_VIRTUAL_ADDRESS mainFrameCb = writeFrameCb(0, viewProj, 0.0f);
    const D3D12_GPU_VIRTUAL_ADDRESS reflFrameCb = writeFrameCb(1, reflVP, 1.0f);

    // Optional Edit-mode live Camera Preview PiP (bottom-right 16:9 sub-rect when a camera entity is selected)
    bool hasCamPreview = false;
    std::array<float, 3> previewEye{0.0f, 1.5f, 0.0f};
    std::array<float, 3> previewTgt{0.0f, 1.5f, 10.0f};
    float previewRectX = 0.0f, previewRectY = 0.0f, previewRectW = 0.0f, previewRectH = 0.0f;
    std::string previewLabel;
    if (options.showEditorIcons && !impl_->mirrorView.enabled) {
        for (const Entity& e : scene.Entities()) {
            if (e.id == selectedEntityId && e.visible && e.camera.enabled) {
                Camera pcam;
                if (pcam.UpdateFromComponent(scene, e, 0.016f)) {
                    previewEye = pcam.GetPosition();
                    previewTgt = pcam.GetTarget();
                    previewRectW = std::min(288.0f, static_cast<float>(outW) * 0.30f);
                    previewRectH = previewRectW * (9.0f / 16.0f);
                    previewRectX = static_cast<float>(outW) - previewRectW - 18.0f;
                    previewRectY = static_cast<float>(outH) - previewRectH - 18.0f;
                    previewLabel = e.name;
                    hasCamPreview = true;
                }
                break;
            }
        }
    }

    const bool runSubViewPass = (impl_->mirrorView.enabled || hasCamPreview) && impl_->mirrorColor && impl_->mirrorDepth;
    const bool subViewFlip = impl_->mirrorView.enabled;
    const std::array<float, 3> subViewEye = impl_->mirrorView.enabled ? impl_->mirrorView.eyePos : previewEye;
    const std::array<float, 3> subViewTgt = impl_->mirrorView.enabled ? impl_->mirrorView.targetPos : previewTgt;
    float subViewFov = 38.0f;
    if (!impl_->mirrorView.enabled && hasCamPreview) {
        for (const Entity& e : scene.Entities()) {
            if (e.id == selectedEntityId) { subViewFov = std::clamp(e.camera.fovDeg, 20.0f, 120.0f); break; }
        }
    }
    const float subViewAspect = impl_->mirrorView.enabled
        ? (static_cast<float>(kMirrorWidth) / static_cast<float>(kMirrorHeight))
        : (16.0f / 9.0f);

    DirectX::XMMATRIX mirrorVP = unjitteredVP;
    D3D12_GPU_VIRTUAL_ADDRESS mirrorFrameCb = mainFrameCb;
    if (runSubViewPass) {
        const auto mView = DirectX::XMMatrixLookAtLH(
            DirectX::XMVectorSet(subViewEye[0], subViewEye[1], subViewEye[2], 1.0f),
            DirectX::XMVectorSet(subViewTgt[0], subViewTgt[1], subViewTgt[2], 1.0f),
            DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
        const auto mProj = DirectX::XMMatrixPerspectiveFovLH(
            subViewFov * kDegToRad, subViewAspect, 0.25f, std::max(1200.0f, camera.GetFarPlane()));
        mirrorVP = mView * mProj;
        mirrorFrameCb = writeFrameCb(2, mirrorVP, 0.0f);
    }

    ID3D12DescriptorHeap* heaps[]{impl_->srvHeap.Get()};
    cmd->SetDescriptorHeaps(1, heaps);

    // Populate Object CBs once per visible entity.
    const uint64_t objFrameBase = static_cast<uint64_t>(fi) * impl_->objectCbSlotsPerFrame * Impl::kObjectCbStride;
    const D3D12_GPU_VIRTUAL_ADDRESS objBaseGpu = impl_->objectCbBuffer->GetGPUVirtualAddress() + objFrameBase;

    struct DrawItem {
        const Entity* entity;
        const GpuMesh* mesh;
        EntityTexSlots tex;
        D3D12_GPU_VIRTUAL_ADDRESS cbAddr;
        std::array<float, 3> sphereCenter;
        float sphereRadius;
        bool inMainFrustum;
        bool isEditorIcon = false;
    };
    std::vector<DrawItem> draws;
    const Entity* selectedEntity = nullptr;
    uint32_t objSlot = 0;
    uint32_t visibleCount = 0;
    uint32_t culledCount = 0;

    const Frustum mainFrustum = Frustum::FromViewProj(unjitteredVP);

    for (const Entity& entity : scene.Entities()) {
        if (entity.id == selectedEntityId) selectedEntity = &entity;
        if (!scene.IsWorldVisible(entity.id) || entity.primitive == PrimitiveType::Empty) continue;
        const GpuMesh* meshPtr = nullptr;
        if (entity.primitive == PrimitiveType::CustomMesh) {
            auto defIt = impl_->deformedMeshes.find(entity.id);
            if (defIt != impl_->deformedMeshes.end()) {
                meshPtr = &defIt->second.gpu;
            } else {
                meshPtr = entityMeshMap.count(entity.id) ? entityMeshMap[entity.id] : nullptr;
            }
        } else if (entity.primitive == PrimitiveType::Capsule) {
            meshPtr = &impl_->primitiveMeshes[4];
        } else if (entity.primitive == PrimitiveType::Cylinder) {
            meshPtr = &impl_->primitiveMeshes[5];
        } else {
            meshPtr = &impl_->primitiveMeshes[std::min(static_cast<uint32_t>(entity.primitive), 3u)];
        }
        if (!meshPtr) continue;

        const auto world = GetEntityWorldMatrix(scene, entity);
        const TransformComponent worldTf = GetEntityWorldTransform(scene, entity);
        DirectX::XMVECTOR det{};
        const auto invW = DirectX::XMMatrixInverse(&det, world);
        const auto nMat = (std::fabs(DirectX::XMVectorGetX(det)) > 1e-8f) ? DirectX::XMMatrixTranspose(invW) : DirectX::XMMatrixIdentity();
        auto prevIt = impl_->prevEntityWorlds.find(entity.id);
        const auto prevW = (prevIt != impl_->prevEntityWorlds.end()) ? DirectX::XMLoadFloat4x4(&prevIt->second) : world;

        const EntityTexSlots ts = entityTexMap[entity.id];
        const DirectX::XMFLOAT3 albedoLin = SrgbToLinear(entity.material.baseColor);
        const DirectX::XMFLOAT3 emLin = SrgbToLinear(entity.material.emissiveColor);
        const DirectX::XMFLOAT3 sssLin = SrgbToLinear(entity.material.sssColor);

        ObjectConstants ocb{};
        DirectX::XMStoreFloat4x4(&ocb.world, world);
        DirectX::XMStoreFloat4x4(&ocb.normalMatrix, nMat);
        DirectX::XMStoreFloat4x4(&ocb.prevWorld, prevW);
        ocb.baseColorAndRoughness = {albedoLin.x, albedoLin.y, albedoLin.z, entity.material.roughness};
        ocb.materialParams = {entity.material.metallic, (entity.id == selectedEntityId) ? 1.0f : 0.0f,
            (ts.hasAlbedo && impl_->techEnabled[0]) ? 1.0f : 0.0f, (ts.hasNormal && impl_->techEnabled[1]) ? 1.0f : 0.0f};
        ocb.materialFlags2 = {(ts.hasRough && impl_->techEnabled[2]) ? 1.0f : 0.0f, (ts.hasAo && impl_->techEnabled[3]) ? 1.0f : 0.0f,
            impl_->techEnabled[0] ? entity.material.noiseStrength : 0.0f, entity.material.noiseScale};
        ocb.emissiveAndInt = {emLin.x, emLin.y, emLin.z, entity.material.emissiveIntensity};
        ocb.sssColorAndStr = {sssLin.x, sssLin.y, sssLin.z, impl_->techEnabled[5] ? entity.material.sssStrength : 0.0f};
        ocb.reflectParams = {(entity.material.planarReflective && activeRefl) ? 1.0f : 0.0f, entity.material.reflectivity * ssrScale, dlssReadyThisFrame ? 1.0f : 0.0f, static_cast<float>(options.viewMode)};
        ocb.waterParams = {entity.material.isWater ? 1.0f : 0.0f, entity.material.waveSpeed, entity.material.waveScale, entity.material.waveStrength};

        std::array<float, 3> scCenter{};
        float scRadius = 1.0f;
        ComputeEntityBoundingSphere(entity, worldTf, meshPtr, scCenter, scRadius);
        const bool inMain = !options.frustumCulling || mainFrustum.IntersectsSphere(scCenter, scRadius);
        if (inMain) ++visibleCount;
        else ++culledCount;

        if (objSlot >= impl_->objectCbSlotsPerFrame) break;
        const uint64_t off = static_cast<uint64_t>(objSlot++) * Impl::kObjectCbStride;
        std::memcpy(impl_->objectCbMapped + objFrameBase + off, &ocb, sizeof(ocb));
        draws.push_back({&entity, meshPtr, ts, objBaseGpu + off, scCenter, scRadius, inMain, false});

        DirectX::XMFLOAT4X4 curStore{};
        DirectX::XMStoreFloat4x4(&curStore, world);
        impl_->prevEntityWorlds[entity.id] = curStore;
    }

    // Real 3D metallic blue cinema camera icon meshes in Edit mode (never cast shadows or appear in Play/preview!)
    if (options.showEditorIcons && impl_->cameraIconMesh.indexCount > 0) {
        const EntityTexSlots whiteTex{kSrvWhiteSlot, kSrvFlatNormalSlot, kSrvWhiteSlot, kSrvWhiteSlot, false, false, false, false};
        for (const Entity& entity : scene.Entities()) {
            if (!scene.IsWorldVisible(entity.id) || entity.primitive != PrimitiveType::Empty) continue;
            if (!entity.camera.enabled && entity.name.find("Camera") == std::string::npos) continue;
            if (objSlot >= impl_->objectCbSlotsPerFrame) break;

            const TransformComponent wtf = GetEntityWorldTransform(scene, entity);
            TransformComponent iconTf{};
            iconTf.position = wtf.position;
            iconTf.rotationDeg = wtf.rotationDeg;
            iconTf.scale = {1.0f, 1.0f, 1.0f};
            const auto world = BuildEntityWorldMatrix(iconTf);
            DirectX::XMVECTOR det{};
            const auto invW = DirectX::XMMatrixInverse(&det, world);
            const auto nMat = (std::fabs(DirectX::XMVectorGetX(det)) > 1e-8f) ? DirectX::XMMatrixTranspose(invW) : DirectX::XMMatrixIdentity();

            const bool isSel = (entity.id == selectedEntityId);
            const bool isMainCam = entity.camera.enabled && entity.camera.isMain;
            const std::array<float, 3> camColSrgb = isMainCam
                ? std::array<float, 3>{0.14f, 0.48f, 0.96f}
                : std::array<float, 3>{0.20f, 0.39f, 0.72f};
            const DirectX::XMFLOAT3 albedoLin = SrgbToLinear(camColSrgb);

            ObjectConstants ocb{};
            DirectX::XMStoreFloat4x4(&ocb.world, world);
            DirectX::XMStoreFloat4x4(&ocb.normalMatrix, nMat);
            DirectX::XMStoreFloat4x4(&ocb.prevWorld, world);
            ocb.baseColorAndRoughness = {albedoLin.x, albedoLin.y, albedoLin.z, 0.28f};
            ocb.materialParams = {0.42f, isSel ? 1.0f : 0.0f, 0.0f, 0.0f};
            ocb.emissiveAndInt = {0.06f, 0.24f, 0.65f, isSel ? 0.55f : (isMainCam ? 0.22f : 0.05f)};
            const uint64_t off = static_cast<uint64_t>(objSlot++) * Impl::kObjectCbStride;
            std::memcpy(impl_->objectCbMapped + objFrameBase + off, &ocb, sizeof(ocb));
            const bool inMain = !options.frustumCulling || mainFrustum.IntersectsSphere(wtf.position, 1.2f);
            draws.push_back({&entity, &impl_->cameraIconMesh, whiteTex, objBaseGpu + off, wtf.position, 1.2f, inMain, true});
        }
    }

    uint32_t drawCalls = 0, triangles = 0;
    // State-sorted draw batching: minimize redundant VB/IB and SRV descriptor table rebinds
    std::stable_sort(draws.begin(), draws.end(), [](const DrawItem& a, const DrawItem& b) {
        if (a.mesh != b.mesh) return a.mesh < b.mesh;
        if (a.tex.albedo != b.tex.albedo) return a.tex.albedo < b.tex.albedo;
        if (a.tex.normal != b.tex.normal) return a.tex.normal < b.tex.normal;
        if (a.tex.rough != b.tex.rough) return a.tex.rough < b.tex.rough;
        return a.tex.ao < b.tex.ao;
    });
    cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // =========================================================================
    // PASS 1: Soft Directional Shadow Map (2048x2048 depth-only)
    // =========================================================================
    if (activeShadows) {
        if (impl_->shadowState != D3D12_RESOURCE_STATE_DEPTH_WRITE) {
            auto b = MakeTransition(impl_->shadowDepth.Get(), impl_->shadowState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            cmd->ResourceBarrier(1, &b);
            impl_->shadowState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        }
        const auto shDsv = impl_->DsvHandle(kDsvShadow);
        cmd->OMSetRenderTargets(0, nullptr, FALSE, &shDsv);
        cmd->ClearDepthStencilView(shDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        D3D12_VIEWPORT svp{0, 0, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize), 0, 1};
        D3D12_RECT ssc{0, 0, static_cast<LONG>(kShadowMapSize), static_cast<LONG>(kShadowMapSize)};
        cmd->RSSetViewports(1, &svp); cmd->RSSetScissorRects(1, &ssc);
        cmd->SetGraphicsRootConstantBufferView(0, mainFrameCb);
        cmd->SetPipelineState(impl_->shadowPso.Get());
        const GpuMesh* lastShMesh = nullptr;
        for (const auto& d : draws) {
            if (d.entity->primitive == PrimitiveType::Plane || d.isEditorIcon) continue;
            cmd->SetGraphicsRootConstantBufferView(1, d.cbAddr);
            if (d.mesh != lastShMesh) {
                cmd->IASetVertexBuffers(0, 1, &d.mesh->vbv);
                cmd->IASetIndexBuffer(&d.mesh->ibv);
                lastShMesh = d.mesh;
            }
            cmd->DrawIndexedInstanced(d.mesh->indexCount, 1, 0, 0, 0);
        }
        auto b = MakeTransition(impl_->shadowDepth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &b);
        impl_->shadowState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    // =========================================================================
    // PASS 2: Planar Reflection Pass (half-res mirrored across y = 0)
    // =========================================================================
    const uint32_t hw = std::max(1u, outW / 2), hh = std::max(1u, outH / 2);
    const bool anyPlanar = std::any_of(draws.begin(), draws.end(), [](const DrawItem& d) { return d.entity->material.planarReflective && d.entity->material.reflectivity > 0.001f; });
    if (lighting.planarReflectionEnabled && anyPlanar) {
        if (impl_->reflColorState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
            auto b = MakeTransition(impl_->reflectionColor.Get(), impl_->reflColorState, D3D12_RESOURCE_STATE_RENDER_TARGET);
            cmd->ResourceBarrier(1, &b);
            impl_->reflColorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }
        const auto rRtv = impl_->AuxRtvHandle(kAuxRtvReflection);
        const auto rDsv = impl_->DsvHandle(kDsvReflection);
        cmd->OMSetRenderTargets(1, &rRtv, FALSE, &rDsv);
        const float rc[4]{bgLin.x, bgLin.y, bgLin.z, 1.0f};
        cmd->ClearRenderTargetView(rRtv, rc, 0, nullptr);
        cmd->ClearDepthStencilView(rDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        D3D12_VIEWPORT rvp{0, 0, static_cast<float>(outW), static_cast<float>(outH), 0, 1};
        D3D12_RECT rsc{0, 0, static_cast<LONG>(outW), static_cast<LONG>(outH)};
        cmd->RSSetViewports(1, &rvp); cmd->RSSetScissorRects(1, &rsc);
        if (lighting.skyEnabled && impl_->skyPsoRefl) {
            DirectX::XMVECTOR det{};
            SkyConstants scb{};
            DirectX::XMStoreFloat4x4(&scb.invViewProj, DirectX::XMMatrixInverse(&det, reflVP));
            scb.sunDirAndIntensity = {sunDir.x, sunDir.y, sunDir.z, sunIntensity};
            scb.horizonAndFog = {bgLin.x, bgLin.y, bgLin.z, activeFog};
            scb.sunColor = {sunColLin.x, sunColLin.y, sunColLin.z, rainAmt};
            scb.cloudParams0 = {lighting.cloudCoverage, lighting.cloudDensity, lighting.cloudAltitude, impl_->skyTimeSec};
            scb.cloudParams1 = {lighting.cloudWindSpeed, activeClouds ? 1.0f : 0.0f, lighting.skyEnabled ? 1.0f : 0.0f, 0.0f};
            scb.cameraPos = {camPos[0], 2.0f * reflPlaneY - camPos[1], camPos[2], nightAmt};
            const uint64_t soff = (static_cast<uint64_t>(fi) * 3u + 1u) * Impl::kSkyCbStride;
            std::memcpy(impl_->skyCbMapped + soff, &scb, sizeof(scb));
            cmd->SetGraphicsRootSignature(impl_->skyRootSignature.Get());
            cmd->SetPipelineState(impl_->skyPsoRefl.Get());
            cmd->SetGraphicsRootConstantBufferView(0, impl_->skyCbBuffer->GetGPUVirtualAddress() + soff);
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmd->DrawInstanced(3, 1, 0, 0);
            cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
        }
        cmd->SetGraphicsRootConstantBufferView(0, reflFrameCb);
        cmd->SetPipelineState(impl_->meshPsoRefl.Get());
        cmd->SetGraphicsRootDescriptorTable(6, impl_->SrvGpuHandle(kSrvShadowMapSlot));
        cmd->SetGraphicsRootDescriptorTable(7, impl_->SrvGpuHandle(kSrvWhiteSlot));
        const GpuMesh* lastReflMesh = nullptr;
        uint32_t lastRAlbedo = UINT32_MAX, lastRNormal = UINT32_MAX, lastRRough = UINT32_MAX, lastRAo = UINT32_MAX;
        for (const auto& d : draws) {
            if (d.entity->material.planarReflective || d.isEditorIcon) continue;
            cmd->SetGraphicsRootConstantBufferView(1, d.cbAddr);
            if (d.tex.albedo != lastRAlbedo) { cmd->SetGraphicsRootDescriptorTable(2, impl_->SrvGpuHandle(d.tex.albedo)); lastRAlbedo = d.tex.albedo; }
            if (d.tex.normal != lastRNormal) { cmd->SetGraphicsRootDescriptorTable(3, impl_->SrvGpuHandle(d.tex.normal)); lastRNormal = d.tex.normal; }
            if (d.tex.rough != lastRRough)   { cmd->SetGraphicsRootDescriptorTable(4, impl_->SrvGpuHandle(d.tex.rough));  lastRRough = d.tex.rough; }
            if (d.tex.ao != lastRAo)         { cmd->SetGraphicsRootDescriptorTable(5, impl_->SrvGpuHandle(d.tex.ao));     lastRAo = d.tex.ao; }
            if (d.mesh != lastReflMesh) {
                cmd->IASetVertexBuffers(0, 1, &d.mesh->vbv);
                cmd->IASetIndexBuffer(&d.mesh->ibv);
                lastReflMesh = d.mesh;
            }
            cmd->DrawIndexedInstanced(d.mesh->indexCount, 1, 0, 0, 0);
        }
        auto b = MakeTransition(impl_->reflectionColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &b);
        impl_->reflColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    // PASS 2B: Optional Live Sub-View Pass (Play Rear-View Mirror OR Edit-Mode Selected Camera Preview PiP)
    if (runSubViewPass) {
        if (impl_->mirrorColorState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
            auto b = MakeTransition(impl_->mirrorColor.Get(), impl_->mirrorColorState, D3D12_RESOURCE_STATE_RENDER_TARGET);
            cmd->ResourceBarrier(1, &b);
            impl_->mirrorColorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }
        const auto mRtv = impl_->AuxRtvHandle(kAuxRtvMirror);
        const auto mDsv = impl_->DsvHandle(kDsvMirror);
        const float mc[4]{bgLin.x, bgLin.y, bgLin.z, 1.0f};
        cmd->OMSetRenderTargets(1, &mRtv, FALSE, &mDsv);
        cmd->ClearRenderTargetView(mRtv, mc, 0, nullptr);
        cmd->ClearDepthStencilView(mDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        D3D12_VIEWPORT mvp{0, 0, static_cast<float>(kMirrorWidth), static_cast<float>(kMirrorHeight), 0, 1};
        D3D12_RECT msc{0, 0, static_cast<LONG>(kMirrorWidth), static_cast<LONG>(kMirrorHeight)};
        cmd->RSSetViewports(1, &mvp); cmd->RSSetScissorRects(1, &msc);
        if (lighting.skyEnabled && impl_->skyPsoRefl) {
            DirectX::XMVECTOR det{};
            SkyConstants scb{};
            DirectX::XMStoreFloat4x4(&scb.invViewProj, DirectX::XMMatrixInverse(&det, mirrorVP));
            scb.sunDirAndIntensity = {sunDir.x, sunDir.y, sunDir.z, activeSunInt};
            scb.horizonAndFog = {bgLin.x, bgLin.y, bgLin.z, activeFog};
            scb.sunColor = {sunColLin.x, sunColLin.y, sunColLin.z, rainAmt};
            scb.cloudParams0 = {lighting.cloudCoverage, lighting.cloudDensity, lighting.cloudAltitude, impl_->skyTimeSec};
            scb.cloudParams1 = {lighting.cloudWindSpeed, activeClouds ? 1.0f : 0.0f, lighting.skyEnabled ? 1.0f : 0.0f, 0.0f};
            scb.cameraPos = {subViewEye[0], subViewEye[1], subViewEye[2], nightAmt};
            const uint64_t soff = (static_cast<uint64_t>(fi) * 3u + 2u) * Impl::kSkyCbStride;
            std::memcpy(impl_->skyCbMapped + soff, &scb, sizeof(scb));
            cmd->SetGraphicsRootSignature(impl_->skyRootSignature.Get());
            cmd->SetPipelineState(impl_->skyPsoRefl.Get());
            cmd->SetGraphicsRootConstantBufferView(0, impl_->skyCbBuffer->GetGPUVirtualAddress() + soff);
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmd->DrawInstanced(3, 1, 0, 0);
            cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
        }
        cmd->SetGraphicsRootConstantBufferView(0, mirrorFrameCb);
        cmd->SetPipelineState(impl_->meshPsoRefl.Get());
        cmd->SetGraphicsRootDescriptorTable(6, impl_->SrvGpuHandle(kSrvShadowMapSlot));
        cmd->SetGraphicsRootDescriptorTable(7, impl_->SrvGpuHandle(kSrvWhiteSlot));
        const GpuMesh* lastSubMesh = nullptr;
        uint32_t lastSAlbedo = UINT32_MAX, lastSNormal = UINT32_MAX, lastSRough = UINT32_MAX, lastSAo = UINT32_MAX;
        for (const auto& d : draws) {
            if (d.isEditorIcon) continue;
            if (impl_->mirrorView.enabled && !impl_->mirrorView.excludeNames.empty()) {
                bool excluded = false;
                for (const std::string& pat : impl_->mirrorView.excludeNames) {
                    if (!pat.empty() && d.entity->name.find(pat) != std::string::npos) {
                        excluded = true;
                        break;
                    }
                }
                if (excluded) continue;
            }
            cmd->SetGraphicsRootConstantBufferView(1, d.cbAddr);
            if (d.tex.albedo != lastSAlbedo) { cmd->SetGraphicsRootDescriptorTable(2, impl_->SrvGpuHandle(d.tex.albedo)); lastSAlbedo = d.tex.albedo; }
            if (d.tex.normal != lastSNormal) { cmd->SetGraphicsRootDescriptorTable(3, impl_->SrvGpuHandle(d.tex.normal)); lastSNormal = d.tex.normal; }
            if (d.tex.rough != lastSRough)   { cmd->SetGraphicsRootDescriptorTable(4, impl_->SrvGpuHandle(d.tex.rough));  lastSRough = d.tex.rough; }
            if (d.tex.ao != lastSAo)         { cmd->SetGraphicsRootDescriptorTable(5, impl_->SrvGpuHandle(d.tex.ao));     lastSAo = d.tex.ao; }
            if (d.mesh != lastSubMesh) {
                cmd->IASetVertexBuffers(0, 1, &d.mesh->vbv);
                cmd->IASetIndexBuffer(&d.mesh->ibv);
                lastSubMesh = d.mesh;
            }
            cmd->DrawIndexedInstanced(d.mesh->indexCount, 1, 0, 0, 0);
        }
        auto b = MakeTransition(impl_->mirrorColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &b);
        impl_->mirrorColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    // =========================================================================
    // PASS 3: Main HDR PBR Pass (MSAA when DLSS Off, or MRT HDR+Motion for DLSS)
    // =========================================================================
    const auto sceneDsv = impl_->DsvHandle(kDsvScene);
    if (impl_->sceneDepthState != D3D12_RESOURCE_STATE_DEPTH_WRITE) {
        auto b = MakeTransition(impl_->sceneDepth.Get(), impl_->sceneDepthState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        cmd->ResourceBarrier(1, &b);
        impl_->sceneDepthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    }

    const float clearHdr[4]{bgLin.x, bgLin.y, bgLin.z, 1.0f};
    if (useMsaa) {
        if (impl_->hdrMsaaState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
            auto b = MakeTransition(impl_->hdrMsaaColor.Get(), impl_->hdrMsaaState, D3D12_RESOURCE_STATE_RENDER_TARGET);
            cmd->ResourceBarrier(1, &b);
            impl_->hdrMsaaState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }
        const auto mRtv = impl_->AuxRtvHandle(kAuxRtvHdrMsaa);
        cmd->OMSetRenderTargets(1, &mRtv, FALSE, &sceneDsv);
        cmd->ClearRenderTargetView(mRtv, clearHdr, 0, nullptr);
    } else {
        std::vector<D3D12_RESOURCE_BARRIER> bs;
        if (impl_->hdrColorState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
            bs.push_back(MakeTransition(impl_->hdrColor.Get(), impl_->hdrColorState, D3D12_RESOURCE_STATE_RENDER_TARGET));
            impl_->hdrColorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }
        if (impl_->motionState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
            bs.push_back(MakeTransition(impl_->motionVectors.Get(), impl_->motionState, D3D12_RESOURCE_STATE_RENDER_TARGET));
            impl_->motionState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }
        if (!bs.empty()) cmd->ResourceBarrier(static_cast<UINT>(bs.size()), bs.data());
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2]{impl_->AuxRtvHandle(kAuxRtvHdr), impl_->AuxRtvHandle(kAuxRtvMotion)};
        cmd->OMSetRenderTargets(2, rtvs, FALSE, &sceneDsv);
        cmd->ClearRenderTargetView(rtvs[0], clearHdr, 0, nullptr);
        const float zeroMv[4]{0, 0, 0, 0};
        cmd->ClearRenderTargetView(rtvs[1], zeroMv, 0, nullptr);
    }
    cmd->ClearDepthStencilView(sceneDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    D3D12_VIEWPORT vp{0, 0, static_cast<float>(renW), static_cast<float>(renH), 0, 1};
    D3D12_RECT sc{0, 0, static_cast<LONG>(renW), static_cast<LONG>(renH)};
    cmd->RSSetViewports(1, &vp); cmd->RSSetScissorRects(1, &sc);
    if (lighting.skyEnabled && impl_->skyPsoMain) {
        DirectX::XMVECTOR det{};
        SkyConstants scb{};
        DirectX::XMStoreFloat4x4(&scb.invViewProj, DirectX::XMMatrixInverse(&det, unjitteredVP));
        scb.sunDirAndIntensity = {sunDir.x, sunDir.y, sunDir.z, sunIntensity};
        scb.horizonAndFog = {bgLin.x, bgLin.y, bgLin.z, activeFog};
        scb.sunColor = {sunColLin.x, sunColLin.y, sunColLin.z, rainAmt};
        scb.cloudParams0 = {lighting.cloudCoverage, lighting.cloudDensity, lighting.cloudAltitude, impl_->skyTimeSec};
        scb.cloudParams1 = {lighting.cloudWindSpeed, activeClouds ? 1.0f : 0.0f, lighting.skyEnabled ? 1.0f : 0.0f, 1.0f};
        scb.cameraPos = {camPos[0], camPos[1], camPos[2], nightAmt};
        const uint64_t soff = (static_cast<uint64_t>(fi) * 3u) * Impl::kSkyCbStride;
        std::memcpy(impl_->skyCbMapped + soff, &scb, sizeof(scb));
        cmd->SetGraphicsRootSignature(impl_->skyRootSignature.Get());
        cmd->SetPipelineState(impl_->skyPsoMain.Get());
        cmd->SetGraphicsRootConstantBufferView(0, impl_->skyCbBuffer->GetGPUVirtualAddress() + soff);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(3, 1, 0, 0);
        cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
    }
    cmd->SetGraphicsRootConstantBufferView(0, mainFrameCb);
    cmd->SetPipelineState((options.viewMode == ViewportViewMode::Wireframe && impl_->meshPsoWireframe)
        ? impl_->meshPsoWireframe.Get()
        : impl_->meshPsoMain.Get());
    cmd->SetGraphicsRootDescriptorTable(6, impl_->SrvGpuHandle(kSrvShadowMapSlot));
    cmd->SetGraphicsRootDescriptorTable(7, impl_->SrvGpuHandle(kSrvReflectionSlot));

    const GpuMesh* lastMainMesh = nullptr;
    uint32_t lastMAlbedo = UINT32_MAX, lastMNormal = UINT32_MAX, lastMRough = UINT32_MAX, lastMAo = UINT32_MAX;
    for (const auto& d : draws) {
        if (!d.inMainFrustum) continue;
        cmd->SetGraphicsRootConstantBufferView(1, d.cbAddr);
        if (d.tex.albedo != lastMAlbedo) { cmd->SetGraphicsRootDescriptorTable(2, impl_->SrvGpuHandle(d.tex.albedo)); lastMAlbedo = d.tex.albedo; }
        if (d.tex.normal != lastMNormal) { cmd->SetGraphicsRootDescriptorTable(3, impl_->SrvGpuHandle(d.tex.normal)); lastMNormal = d.tex.normal; }
        if (d.tex.rough != lastMRough)   { cmd->SetGraphicsRootDescriptorTable(4, impl_->SrvGpuHandle(d.tex.rough));  lastMRough = d.tex.rough; }
        if (d.tex.ao != lastMAo)         { cmd->SetGraphicsRootDescriptorTable(5, impl_->SrvGpuHandle(d.tex.ao));     lastMAo = d.tex.ao; }
        if (d.mesh != lastMainMesh) {
            cmd->IASetVertexBuffers(0, 1, &d.mesh->vbv);
            cmd->IASetIndexBuffer(&d.mesh->ibv);
            lastMainMesh = d.mesh;
        }
        cmd->DrawIndexedInstanced(d.mesh->indexCount, 1, 0, 0, 0);
        ++drawCalls;
        triangles += d.mesh->indexCount / 3;
    }

    // Infinite anti-aliased neutral ground grid (no RGB axis lines, no finite boundary)
    if (options.showGrid && impl_->infiniteGridPso) {
        cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
        cmd->SetGraphicsRootConstantBufferView(0, mainFrameCb);
        cmd->SetPipelineState(impl_->infiniteGridPso.Get());
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(6, 1, 0, 0);
        ++drawCalls;
    }

    // Selection bounds wireframe (Edit mode only — hidden in Play mode!)
    if (options.showEditorIcons && options.showSelectionBounds && selectedEntity && scene.IsWorldVisible(selectedEntity->id) && selectedEntity->primitive != PrimitiveType::Empty) {
        cmd->SetPipelineState(impl_->linePso.Get());
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
        const uint64_t lOff = static_cast<uint64_t>(fi) * 3u * Impl::kLineCbStride;
        const D3D12_GPU_VIRTUAL_ADDRESS lGpu = impl_->lineCbBuffer->GetGPUVirtualAddress() + lOff;
        {
            std::array<float, 3> bmin{-0.5f,-0.5f,-0.5f}, bmax{0.5f,0.5f,0.5f};
            if (selectedEntity->primitive == PrimitiveType::Plane) { bmin = {-0.5f,-0.03f,-0.5f}; bmax = {0.5f,0.03f,0.5f}; }
            else if (selectedEntity->primitive == PrimitiveType::CustomMesh && entityMeshMap.count(selectedEntity->id)) {
                bmin = entityMeshMap[selectedEntity->id]->boundsMin; bmax = entityMeshMap[selectedEntity->id]->boundsMax;
            }
            const auto bLocal = DirectX::XMMatrixScaling((bmax[0]-bmin[0])*1.02f, (bmax[1]-bmin[1])*1.02f, (bmax[2]-bmin[2])*1.02f) *
                DirectX::XMMatrixTranslation(0.5f*(bmin[0]+bmax[0]), 0.5f*(bmin[1]+bmax[1]), 0.5f*(bmin[2]+bmax[2]));
            LineConstants bcb{}; DirectX::XMStoreFloat4x4(&bcb.world, bLocal * GetEntityWorldMatrix(scene, *selectedEntity)); bcb.tintColor = {1.0f, 0.72f, 0.22f, 1.0f};
            std::memcpy(impl_->lineCbMapped + lOff + Impl::kLineCbStride, &bcb, sizeof(bcb));
            cmd->SetGraphicsRootConstantBufferView(1, lGpu + Impl::kLineCbStride);
            cmd->IASetVertexBuffers(0, 1, &impl_->boundsBuffer.vbv);
            cmd->DrawInstanced(impl_->boundsBuffer.vertexCount, 1, 0, 0);
            ++drawCalls;
        }
    }

    // Physics Debug Collider + Selected Light Range / Spot Cone + Spatial Audio Attenuation + Spline Path Wireframes
    const bool drawLightAudioGizmo = options.showEditorIcons && selectedEntity && scene.IsWorldVisible(selectedEntity->id) &&
        (selectedEntity->light.enabled || (selectedEntity->audio.enabled && selectedEntity->audio.spatial));
    bool hasAnySpline = false;
    if (options.showEditorIcons) {
        for (const Entity& se : scene.Entities()) {
            if (se.visible && se.spline.enabled && se.spline.points.size() >= 2) { hasAnySpline = true; break; }
        }
    }
    const bool hasNavPath = options.showEditorIcons && impl_->debugNavPath.size() >= 2;
    const bool hasCamPath = options.showEditorIcons && (impl_->camPathCurve.size() >= 2 || !impl_->camPathKeyframes.empty());
    const bool hasAiDebug = options.showAiDebug;
    if ((options.showPhysicsColliders || drawLightAudioGizmo || hasAnySpline || hasNavPath || hasCamPath || hasAiDebug) && impl_->debugLineVbBuffer && impl_->debugLineVbMapped) {
        std::vector<LineVertex> colVerts;
        colVerts.reserve(2048);
        auto pushSeg = [&](const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b, const std::array<float, 3>& col) {
            if (colVerts.size() + 2 > kMaxDebugLineVertices) return;
            colVerts.push_back({{a.x, a.y, a.z}, col});
            colVerts.push_back({{b.x, b.y, b.z}, col});
        };
        auto xformPt = [](const DirectX::XMMATRIX& M, float x, float y, float z) {
            DirectX::XMFLOAT3 out{};
            DirectX::XMStoreFloat3(&out, DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(x, y, z, 1.0f), M));
            return out;
        };
        auto addBox = [&](const DirectX::XMMATRIX& M, const std::array<float, 3>& mn, const std::array<float, 3>& mx, const std::array<float, 3>& col) {
            const DirectX::XMFLOAT3 c[8]{
                xformPt(M, mn[0], mn[1], mn[2]), xformPt(M, mx[0], mn[1], mn[2]),
                xformPt(M, mx[0], mx[1], mn[2]), xformPt(M, mn[0], mx[1], mn[2]),
                xformPt(M, mn[0], mn[1], mx[2]), xformPt(M, mx[0], mn[1], mx[2]),
                xformPt(M, mx[0], mx[1], mx[2]), xformPt(M, mn[0], mx[1], mx[2])
            };
            const int e[12][2]{{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};
            for (const auto& pair : e) pushSeg(c[pair[0]], c[pair[1]], col);
        };
        auto addCircle = [&](const DirectX::XMMATRIX& M, int axis, float r, float yOff, int segs, const std::array<float, 3>& col) {
            constexpr float kTwoPi = 6.28318530718f;
            for (int i = 0; i < segs; ++i) {
                const float a0 = (static_cast<float>(i) / segs) * kTwoPi;
                const float a1 = (static_cast<float>(i + 1) / segs) * kTwoPi;
                DirectX::XMFLOAT3 p0{}, p1{};
                if (axis == 0) { p0 = xformPt(M, 0.0f, std::cos(a0) * r + yOff, std::sin(a0) * r); p1 = xformPt(M, 0.0f, std::cos(a1) * r + yOff, std::sin(a1) * r); }
                else if (axis == 1) { p0 = xformPt(M, std::cos(a0) * r, yOff, std::sin(a0) * r); p1 = xformPt(M, std::cos(a1) * r, yOff, std::sin(a1) * r); }
                else { p0 = xformPt(M, std::cos(a0) * r, std::sin(a0) * r + yOff, 0.0f); p1 = xformPt(M, std::cos(a1) * r, std::sin(a1) * r + yOff, 0.0f); }
                pushSeg(p0, p1, col);
            }
        };

        if (options.showPhysicsColliders) for (const Entity& e : scene.Entities()) {
            if (!scene.IsWorldVisible(e.id)) continue;
            if (!e.physics.enabled && !e.character.enabled && !e.vehicle.enabled) continue;

            std::array<float, 3> col{0.25f, 0.96f, 0.42f}; // Dynamic = green
            if (e.vehicle.enabled) col = {1.0f, 0.55f, 0.15f};
            else if (e.physics.isSensor) col = {1.0f, 0.25f, 0.85f};
            else if (e.physics.motionType == PhysicsMotionType::Static) col = {0.20f, 0.85f, 0.95f};
            else if (e.physics.motionType == PhysicsMotionType::Kinematic) col = {1.0f, 0.82f, 0.20f};

            const auto W = GetEntityWorldMatrix(scene, e);
            if (e.character.enabled) {
                const float r = std::max(0.05f, e.character.radius);
                const float capHalfH = std::max(r, e.character.height * 0.5f - r);
                const auto wt = GetEntityWorldTransform(scene, e);
                const auto Tw = DirectX::XMMatrixTranslation(wt.position[0], wt.position[1], wt.position[2]);
                addCircle(Tw, 1, r,  capHalfH, 16, col);
                addCircle(Tw, 1, r, -capHalfH, 16, col);
                pushSeg(xformPt(Tw,  r, -capHalfH, 0), xformPt(Tw,  r, capHalfH, 0), col);
                pushSeg(xformPt(Tw, -r, -capHalfH, 0), xformPt(Tw, -r, capHalfH, 0), col);
                pushSeg(xformPt(Tw, 0, -capHalfH,  r), xformPt(Tw, 0, capHalfH,  r), col);
                pushSeg(xformPt(Tw, 0, -capHalfH, -r), xformPt(Tw, 0, capHalfH, -r), col);
                continue;
            }

            PhysicsShapeType st = e.physics.shapeType;
            if (st == PhysicsShapeType::Auto) {
                if (e.primitive == PrimitiveType::Sphere) st = PhysicsShapeType::Sphere;
                else if (e.primitive == PrimitiveType::Capsule) st = PhysicsShapeType::Capsule;
                else if (e.primitive == PrimitiveType::Cylinder) st = PhysicsShapeType::Cylinder;
                else if (e.primitive == PrimitiveType::Plane) st = PhysicsShapeType::Plane;
                else st = PhysicsShapeType::Box;
            }

            if (st == PhysicsShapeType::Sphere) {
                addCircle(W, 0, 0.505f, 0.0f, 20, col);
                addCircle(W, 1, 0.505f, 0.0f, 20, col);
                addCircle(W, 2, 0.505f, 0.0f, 20, col);
            } else if (st == PhysicsShapeType::Capsule || st == PhysicsShapeType::Cylinder || st == PhysicsShapeType::TaperedCylinder) {
                addCircle(W, 1, 0.505f,  0.505f, 16, col);
                addCircle(W, 1, 0.505f, -0.505f, 16, col);
                pushSeg(xformPt(W,  0.505f, -0.505f, 0), xformPt(W,  0.505f, 0.505f, 0), col);
                pushSeg(xformPt(W, -0.505f, -0.505f, 0), xformPt(W, -0.505f, 0.505f, 0), col);
                pushSeg(xformPt(W, 0, -0.505f,  0.505f), xformPt(W, 0, 0.505f,  0.505f), col);
                pushSeg(xformPt(W, 0, -0.505f, -0.505f), xformPt(W, 0, 0.505f, -0.505f), col);
            } else if (st == PhysicsShapeType::Plane) {
                pushSeg(xformPt(W, -0.5f, 0.02f, -0.5f), xformPt(W,  0.5f, 0.02f, -0.5f), col);
                pushSeg(xformPt(W,  0.5f, 0.02f, -0.5f), xformPt(W,  0.5f, 0.02f,  0.5f), col);
                pushSeg(xformPt(W,  0.5f, 0.02f,  0.5f), xformPt(W, -0.5f, 0.02f,  0.5f), col);
                pushSeg(xformPt(W, -0.5f, 0.02f,  0.5f), xformPt(W, -0.5f, 0.02f, -0.5f), col);
                pushSeg(xformPt(W, -0.5f, 0.02f, -0.5f), xformPt(W,  0.5f, 0.02f,  0.5f), col);
                pushSeg(xformPt(W,  0.5f, 0.02f, -0.5f), xformPt(W, -0.5f, 0.02f,  0.5f), col);
            } else {
                std::array<float, 3> mn{-0.505f, -0.505f, -0.505f}, mx{0.505f, 0.505f, 0.505f};
                if (e.primitive == PrimitiveType::CustomMesh && entityMeshMap.count(e.id)) {
                    mn = entityMeshMap[e.id]->boundsMin;
                    mx = entityMeshMap[e.id]->boundsMax;
                }
                addBox(W, mn, mx, col);
            }
        }

        if (drawLightAudioGizmo) {
            const TransformComponent wt = GetEntityWorldTransform(scene, *selectedEntity);
            const auto Tw = DirectX::XMMatrixTranslation(wt.position[0], wt.position[1], wt.position[2]);
            if (selectedEntity->light.enabled) {
                const auto& lc = selectedEntity->light.color;
                const float range = std::max(0.5f, selectedEntity->light.range);
                if (selectedEntity->light.type == LightType::Point) {
                    addCircle(Tw, 0, range, 0.0f, 24, lc);
                    addCircle(Tw, 1, range, 0.0f, 24, lc);
                    addCircle(Tw, 2, range, 0.0f, 24, lc);
                } else if (selectedEntity->light.type == LightType::Spot) {
                    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
                        wt.rotationDeg[0] * kDegToRad,
                        wt.rotationDeg[1] * kDegToRad,
                        wt.rotationDeg[2] * kDegToRad);
                    const auto RW = R * Tw;
                    const float coneR = range * std::tan(std::clamp(selectedEntity->light.spotAngleDeg, 5.0f, 80.0f) * kDegToRad);
                    const DirectX::XMFLOAT3 apex = xformPt(RW, 0.0f, 0.0f, 0.0f);
                    addCircle(RW, 1, coneR, -range, 24, lc);
                    pushSeg(apex, xformPt(RW,  coneR, -range, 0.0f), lc);
                    pushSeg(apex, xformPt(RW, -coneR, -range, 0.0f), lc);
                    pushSeg(apex, xformPt(RW, 0.0f, -range,  coneR), lc);
                    pushSeg(apex, xformPt(RW, 0.0f, -range, -coneR), lc);
                }
            }
            if (selectedEntity->audio.enabled && selectedEntity->audio.spatial) {
                const float minD = std::max(0.1f, selectedEntity->audio.minDistance);
                const float maxD = std::max(minD + 0.1f, selectedEntity->audio.maxDistance);
                const std::array<float, 3> cMin{0.20f, 0.90f, 1.00f};
                const std::array<float, 3> cMax{0.28f, 0.48f, 0.85f};
                addCircle(Tw, 0, minD, 0.0f, 20, cMin);
                addCircle(Tw, 1, minD, 0.0f, 20, cMin);
                addCircle(Tw, 2, minD, 0.0f, 20, cMin);
                addCircle(Tw, 0, maxD, 0.0f, 24, cMax);
                addCircle(Tw, 1, maxD, 0.0f, 24, cMax);
                addCircle(Tw, 2, maxD, 0.0f, 24, cMax);
            }
        }

        // Catmull-Rom Spline path curves + golden control-point diamonds (Edit mode)
        if (options.showEditorIcons && hasAnySpline) {
            for (const Entity& se : scene.Entities()) {
                if (!se.visible || !se.spline.enabled || se.spline.points.size() < 2) continue;
                const bool isSel = (se.id == selectedEntityId);
                const std::array<float, 3> curveCol = isSel
                    ? std::array<float, 3>{0.22f, 0.74f, 0.97f}
                    : std::array<float, 3>{0.13f, 0.50f, 0.63f};
                const auto poly = SplineEvaluator::SamplePolyline(se.spline, 10);
                for (size_t pi = 1; pi < poly.size(); ++pi) {
                    pushSeg({poly[pi - 1][0], poly[pi - 1][1], poly[pi - 1][2]},
                            {poly[pi][0],     poly[pi][1],     poly[pi][2]}, curveCol);
                }
                const float baseR = isSel ? 0.28f : 0.16f;
                for (size_t pi = 0; pi < se.spline.points.size(); ++pi) {
                    const auto& pt = se.spline.points[pi];
                    const bool isSelPt = isSel && (static_cast<int>(pi) == options.selectedSplinePointIndex);
                    const float r = isSelPt ? 0.44f : baseR;
                    const std::array<float, 3> ptCol = isSelPt
                        ? std::array<float, 3>{1.0f, 1.0f, 1.0f}
                        : (isSel ? std::array<float, 3>{0.98f, 0.75f, 0.14f}
                                 : std::array<float, 3>{0.72f, 0.58f, 0.20f});
                    const DirectX::XMFLOAT3 px{pt[0] + r, pt[1], pt[2]}, nx{pt[0] - r, pt[1], pt[2]};
                    const DirectX::XMFLOAT3 py{pt[0], pt[1] + r, pt[2]}, ny{pt[0], pt[1] - r, pt[2]};
                    const DirectX::XMFLOAT3 pz{pt[0], pt[1], pt[2] + r}, nz{pt[0], pt[1], pt[2] - r};
                    pushSeg(px, py, ptCol); pushSeg(py, nx, ptCol); pushSeg(nx, ny, ptCol); pushSeg(ny, px, ptCol);
                    pushSeg(pz, py, ptCol); pushSeg(py, nz, ptCol); pushSeg(nz, ny, ptCol); pushSeg(ny, pz, ptCol);
                }
            }
        }

        // Active A* NavGrid debug path (bright emerald raised +0.35m for clear terrain readability)
        if (hasCamPath) {
            const std::array<float, 3> curveCol{0.25f, 0.85f, 1.0f};
            const auto& cp = impl_->camPathCurve;
            for (size_t ci = 1; ci < cp.size(); ++ci) {
                pushSeg({cp[ci - 1][0], cp[ci - 1][1], cp[ci - 1][2]},
                        {cp[ci][0],     cp[ci][1],     cp[ci][2]}, curveCol);
            }
            const std::array<float, 3> kfCol{1.0f, 0.78f, 0.18f};
            const float kr = 0.34f;
            for (const auto& pt : impl_->camPathKeyframes) {
                const DirectX::XMFLOAT3 px{pt[0] + kr, pt[1], pt[2]}, nx{pt[0] - kr, pt[1], pt[2]};
                const DirectX::XMFLOAT3 py{pt[0], pt[1] + kr, pt[2]}, ny{pt[0], pt[1] - kr, pt[2]};
                const DirectX::XMFLOAT3 pz{pt[0], pt[1], pt[2] + kr}, nz{pt[0], pt[1], pt[2] - kr};
                pushSeg(px, py, kfCol); pushSeg(py, nx, kfCol); pushSeg(nx, ny, kfCol); pushSeg(ny, px, kfCol);
                pushSeg(pz, py, kfCol); pushSeg(py, nz, kfCol); pushSeg(nz, ny, kfCol); pushSeg(ny, pz, kfCol);
            }
        }
        if (hasNavPath) {
            const std::array<float, 3> navCol{0.20f, 0.83f, 0.60f};
            const auto& np = impl_->debugNavPath;
            for (size_t ni = 1; ni < np.size(); ++ni) {
                pushSeg({np[ni - 1][0], np[ni - 1][1] + 0.35f, np[ni - 1][2]},
                        {np[ni][0],     np[ni][1] + 0.35f,     np[ni][2]}, navCol);
            }
            const float nr = 0.25f;
            for (const auto& pt : np) {
                const float y = pt[1] + 0.35f;
                const DirectX::XMFLOAT3 px{pt[0] + nr, y, pt[2]}, nx{pt[0] - nr, y, pt[2]};
                const DirectX::XMFLOAT3 py{pt[0], y + nr, pt[2]}, ny{pt[0], y - nr, pt[2]};
                const DirectX::XMFLOAT3 pz{pt[0], y, pt[2] + nr}, nz{pt[0], y, pt[2] - nr};
                pushSeg(px, py, navCol); pushSeg(py, nx, navCol); pushSeg(nx, ny, navCol); pushSeg(ny, px, navCol);
                pushSeg(pz, py, navCol); pushSeg(py, nz, navCol); pushSeg(nz, ny, navCol); pushSeg(ny, pz, navCol);
            }
        }

        // Runtime AI Perception Debug Overlay (toggled with ' apostrophe key)
        if (hasAiDebug) {
            constexpr int kArcSegs = 18;
            constexpr int kCircleSegs = 28;
            auto lookupPerceived = [&](uint32_t oid) -> uint32_t {
                for (const auto& pr : impl_->aiPerceivedPairs) {
                    if (pr.first == oid) return pr.second;
                }
                return 0;
            };
            for (const Entity& e : scene.Entities()) {
                if (!scene.IsWorldVisible(e.id)) continue;
                const TransformComponent wt = GetEntityWorldTransform(scene, e);
                const float ox = wt.position[0], oy = wt.position[1] + 0.25f, oz = wt.position[2];

                if (e.ai.isStimulusSource) {
                    const std::array<float, 3> stimCol{1.0f, 0.85f, 0.25f};
                    for (int s = 0; s < 16; ++s) {
                        const float a0 = (static_cast<float>(s) / 16.0f) * DirectX::XM_2PI;
                        const float a1 = (static_cast<float>(s + 1) / 16.0f) * DirectX::XM_2PI;
                        pushSeg({ox + std::cos(a0) * 1.1f, oy, oz + std::sin(a0) * 1.1f},
                                {ox + std::cos(a1) * 1.1f, oy, oz + std::sin(a1) * 1.1f}, stimCol);
                    }
                }
                if (!e.ai.enabled) continue;

                const uint32_t tgtId = lookupPerceived(e.id);
                const std::array<float, 3> coneCol = (tgtId != 0)
                    ? std::array<float, 3>{1.0f, 0.24f, 0.22f}
                    : std::array<float, 3>{0.22f, 0.92f, 0.42f};
                const float yawRad = wt.rotationDeg[1] * kDegToRad;
                const float halfRad = std::clamp(e.ai.sightHalfAngleDeg, 5.0f, 180.0f) * kDegToRad;
                const float r = std::max(0.5f, e.ai.sightRange);

                DirectX::XMFLOAT3 prev{};
                for (int s = 0; s <= kArcSegs; ++s) {
                    const float t = -1.0f + 2.0f * (static_cast<float>(s) / static_cast<float>(kArcSegs));
                    const float a = yawRad + t * halfRad;
                    const DirectX::XMFLOAT3 pt{ox + std::sin(a) * r, oy, oz + std::cos(a) * r};
                    if (s == 0 || s == kArcSegs) {
                        pushSeg({ox, oy, oz}, pt, coneCol);
                    }
                    if (s > 0) pushSeg(prev, pt, coneCol);
                    prev = pt;
                }

                // Hearing radius circle (cyan)
                if (e.ai.hearingRange > 0.2f) {
                    const std::array<float, 3> hearCol{0.25f, 0.80f, 1.0f};
                    const float hr = e.ai.hearingRange;
                    for (int s = 0; s < kCircleSegs; ++s) {
                        const float a0 = (static_cast<float>(s) / static_cast<float>(kCircleSegs)) * DirectX::XM_2PI;
                        const float a1 = (static_cast<float>(s + 1) / static_cast<float>(kCircleSegs)) * DirectX::XM_2PI;
                        pushSeg({ox + std::cos(a0) * hr, oy, oz + std::sin(a0) * hr},
                                {ox + std::cos(a1) * hr, oy, oz + std::sin(a1) * hr}, hearCol);
                    }
                }

                if (tgtId != 0 && tgtId != 0xFFFFFFFFu) {
                    if (const Entity* te = scene.FindEntity(tgtId)) {
                        const TransformComponent twt = GetEntityWorldTransform(scene, *te);
                        pushSeg({ox, oy + 0.6f, oz}, {twt.position[0], twt.position[1] + 0.6f, twt.position[2]}, {1.0f, 0.20f, 0.20f});
                    }
                }
            }
            for (const auto& nrRing : impl_->aiNoiseRings) {
                const std::array<float, 3> nCol{1.0f, 0.58f, 0.16f};
                const float nr2 = std::max(0.5f, nrRing[3]);
                for (int s = 0; s < 24; ++s) {
                    const float a0 = (static_cast<float>(s) / 24.0f) * DirectX::XM_2PI;
                    const float a1 = (static_cast<float>(s + 1) / 24.0f) * DirectX::XM_2PI;
                    pushSeg({nrRing[0] + std::cos(a0) * nr2, nrRing[1] + 0.35f, nrRing[2] + std::sin(a0) * nr2},
                            {nrRing[0] + std::cos(a1) * nr2, nrRing[1] + 0.35f, nrRing[2] + std::sin(a1) * nr2}, nCol);
                }
            }
        }

        if (!colVerts.empty()) {
            const uint64_t lOff = static_cast<uint64_t>(fi) * 3u * Impl::kLineCbStride + 2u * Impl::kLineCbStride;
            const D3D12_GPU_VIRTUAL_ADDRESS lGpu = impl_->lineCbBuffer->GetGPUVirtualAddress() + lOff;
            LineConstants dcb{};
            DirectX::XMStoreFloat4x4(&dcb.world, DirectX::XMMatrixIdentity());
            dcb.tintColor = {1.0f, 1.0f, 1.0f, 1.0f};
            std::memcpy(impl_->lineCbMapped + lOff, &dcb, sizeof(dcb));

            const uint64_t vbOff = static_cast<uint64_t>(fi) * kMaxDebugLineVertices * sizeof(LineVertex);
            const UINT byteSz = static_cast<UINT>(colVerts.size() * sizeof(LineVertex));
            std::memcpy(impl_->debugLineVbMapped + vbOff, colVerts.data(), byteSz);
            D3D12_VERTEX_BUFFER_VIEW vbv{impl_->debugLineVbBuffer->GetGPUVirtualAddress() + vbOff, byteSz, sizeof(LineVertex)};

            cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
            cmd->SetPipelineState(impl_->linePso.Get());
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
            cmd->SetGraphicsRootConstantBufferView(0, mainFrameCb);
            cmd->SetGraphicsRootConstantBufferView(1, lGpu);
            cmd->IASetVertexBuffers(0, 1, &vbv);
            cmd->DrawInstanced(static_cast<UINT>(colVerts.size()), 1, 0, 0);
            ++drawCalls;
        }
    }

    // Parci — Real HDR procedural particle engine + volumetric local light halos & star flares
    if (impl_->particleAlphaPso && impl_->particleAddPso) {
        const float dtSec = std::clamp(deltaMs * 0.001f, 0.0005f, 0.05f);
        impl_->parci.Step(scene, dtSec, !options.showEditorIcons);
        bool hasLocalLightHalo = false;
        for (const Entity& le : scene.Entities()) {
            if (scene.IsWorldVisible(le.id) && le.light.enabled &&
                (le.light.type == LightType::Point || le.light.type == LightType::Spot) &&
                le.light.intensity > 0.05f) {
                hasLocalLightHalo = true;
                break;
            }
        }
        if (impl_->parci.ActiveCount() > 0 || hasLocalLightHalo) {
            std::vector<ParciVertex> alphaVerts;
            std::vector<ParciVertex> addVerts;
            if (impl_->parci.ActiveCount() > 0) {
                impl_->parci.BuildRenderBatches(camPos, camTgt, alphaVerts, addVerts);
            }
            if (hasLocalLightHalo) {
                DirectX::XMVECTOR fwd = DirectX::XMVector3Normalize(DirectX::XMVectorSet(
                    camTgt[0] - camPos[0], camTgt[1] - camPos[1], camTgt[2] - camPos[2], 0.0f));
                DirectX::XMVECTOR right = DirectX::XMVector3Normalize(DirectX::XMVector3Cross(
                    DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), fwd));
                if (DirectX::XMVectorGetX(DirectX::XMVector3LengthSq(right)) < 1e-4f) {
                    right = DirectX::XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f);
                }
                DirectX::XMVECTOR up = DirectX::XMVector3Normalize(DirectX::XMVector3Cross(fwd, right));
                DirectX::XMFLOAT3 rV{}, uV{};
                DirectX::XMStoreFloat3(&rV, right);
                DirectX::XMStoreFloat3(&uV, up);
                auto emitQuad = [&](const std::array<float, 3>& p, float rad, float rr, float gg, float bb, float aa, float shapeId) {
                    const float rx = rV.x * rad, ry = rV.y * rad, rz = rV.z * rad;
                    const float ux = uV.x * rad, uy = uV.y * rad, uz = uV.z * rad;
                    const ParciVertex v0{p[0] - rx - ux, p[1] - ry - uy, p[2] - rz - uz, 0.0f, 1.0f, rr, gg, bb, aa, shapeId};
                    const ParciVertex v1{p[0] - rx + ux, p[1] - ry + uy, p[2] - rz + uz, 0.0f, 0.0f, rr, gg, bb, aa, shapeId};
                    const ParciVertex v2{p[0] + rx + ux, p[1] + ry + uy, p[2] + rz + uz, 1.0f, 0.0f, rr, gg, bb, aa, shapeId};
                    const ParciVertex v3{p[0] + rx - ux, p[1] + ry - uy, p[2] + rz - uz, 1.0f, 1.0f, rr, gg, bb, aa, shapeId};
                    addVerts.push_back(v0); addVerts.push_back(v1); addVerts.push_back(v2);
                    addVerts.push_back(v0); addVerts.push_back(v2); addVerts.push_back(v3);
                };
                for (const Entity& le : scene.Entities()) {
                    if (!scene.IsWorldVisible(le.id) || !le.light.enabled ||
                        (le.light.type != LightType::Point && le.light.type != LightType::Spot) ||
                        le.light.intensity <= 0.05f) continue;
                    const auto p = GetEntityWorldTransform(scene, le).position;
                    const float dx = p[0] - camPos[0], dy = p[1] - camPos[1], dz = p[2] - camPos[2];
                    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                    const float nearFade = std::clamp((dist - 0.8f) / 1.2f, 0.0f, 1.0f);
                    if (nearFade <= 0.01f) continue;
                    const DirectX::XMFLOAT3 lc = SrgbToLinear(le.light.color);
                    const float rHalo = std::clamp(le.light.range * 0.14f, 0.45f, 2.8f);
                    const float hScale = std::min(le.light.intensity * 0.28f, 2.2f);
                    emitQuad(p, rHalo, lc.x * hScale, lc.y * hScale, lc.z * hScale, 0.36f * nearFade, 0.0f);
                    const float rFlare = std::clamp(le.light.range * 0.08f, 0.25f, 1.4f);
                    const float fScale = std::min(le.light.intensity * 0.55f, 3.8f);
                    emitQuad(p, rFlare, lc.x * fScale, lc.y * fScale, lc.z * fScale, 0.65f * nearFade, 4.0f);
                }
            }

            ParticleConstants pcb{};
            DirectX::XMStoreFloat4x4(&pcb.viewProj, unjitteredVP);
            // Detect horizontal floor plane (if present) so large billboards fade softly instead of hard-clipping
            bool hasFloor = false;
            float floorY = 0.0f;
            for (const Entity& e : scene.Entities()) {
                if (e.visible && e.primitive == PrimitiveType::Plane && e.transform.scale[0] >= 4.0f && e.transform.scale[2] >= 4.0f) {
                    if (!hasFloor || e.transform.position[1] < floorY) {
                        hasFloor = true;
                        floorY = e.transform.position[1];
                    }
                }
            }
            pcb.softFloor = {floorY, hasFloor ? 1.0f : 0.0f, 0.45f, 0.0f};
            const uint64_t pCbOff = (static_cast<uint64_t>(fi) * 2u) * Impl::kParticleCbStride;
            std::memcpy(impl_->particleCbMapped + pCbOff, &pcb, sizeof(pcb));
            cmd->SetGraphicsRootSignature(impl_->particleRootSignature.Get());
            cmd->SetGraphicsRootConstantBufferView(0, impl_->particleCbBuffer->GetGPUVirtualAddress() + pCbOff);
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            const uint64_t frameBaseVert = static_cast<uint64_t>(fi) * ParciEngine::kMaxVertices;
            uint64_t writtenVerts = 0;
            auto drawBatch = [&](const std::vector<ParciVertex>& verts, ID3D12PipelineState* pso) {
                if (verts.empty() || writtenVerts >= ParciEngine::kMaxVertices) return;
                const uint64_t count = std::min<uint64_t>(verts.size(), ParciEngine::kMaxVertices - writtenVerts);
                const uint64_t byteOff = (frameBaseVert + writtenVerts) * sizeof(ParciVertex);
                std::memcpy(impl_->particleVbMapped + byteOff, verts.data(), static_cast<size_t>(count * sizeof(ParciVertex)));
                D3D12_VERTEX_BUFFER_VIEW vbv{impl_->particleVbBuffer->GetGPUVirtualAddress() + byteOff, static_cast<UINT>(count * sizeof(ParciVertex)), sizeof(ParciVertex)};
                cmd->SetPipelineState(pso);
                cmd->IASetVertexBuffers(0, 1, &vbv);
                cmd->DrawInstanced(static_cast<UINT>(count), 1, 0, 0);
                writtenVerts += count;
                ++drawCalls;
                triangles += static_cast<uint32_t>(count / 3);
            };
            drawBatch(alphaVerts, impl_->particleAlphaPso.Get());
            drawBatch(addVerts, impl_->particleAddPso.Get());
            cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
        }
    }

    // Paper 2D / Flipbook Sprite pass (alpha-blended textured billboard or world quads)
    if (impl_->spritePso && impl_->spriteVbBuffer && impl_->spriteVbMapped) {
        const auto camR = camera.GetRight();
        const auto camU = camera.GetUp();
        const uint64_t frameBase = static_cast<uint64_t>(fi) * Impl::kMaxSpriteVerts;
        uint32_t spVertOffset = 0;
        bool boundSpritePipe = false;
        for (const Entity& e : scene.Entities()) {
            if (!scene.IsWorldVisible(e.id) || !e.sprite.enabled) continue;
            if (spVertOffset + 6u > Impl::kMaxSpriteVerts) break;
            if (!boundSpritePipe) {
                ParticleConstants scb{};
                DirectX::XMStoreFloat4x4(&scb.viewProj, unjitteredVP);
                const uint64_t sCbOff = (static_cast<uint64_t>(fi) * 2u + 1u) * Impl::kParticleCbStride;
                std::memcpy(impl_->particleCbMapped + sCbOff, &scb, sizeof(scb));
                cmd->SetGraphicsRootSignature(impl_->spriteRootSignature.Get());
                cmd->SetPipelineState(impl_->spritePso.Get());
                cmd->SetGraphicsRootConstantBufferView(0, impl_->particleCbBuffer->GetGPUVirtualAddress() + sCbOff);
                cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                boundSpritePipe = true;
            }
            const TransformComponent wt = GetEntityWorldTransform(scene, e);
            const float spHw = std::max(0.05f, e.sprite.width * wt.scale[0] * 0.5f);
            const float spHh = std::max(0.05f, e.sprite.height * wt.scale[1] * 0.5f);
            float rx = spHw, ry = 0.0f, rz = 0.0f;
            float ux = 0.0f, uy = spHh, uz = 0.0f;
            if (e.sprite.billboard) {
                rx = camR[0] * spHw; ry = camR[1] * spHw; rz = camR[2] * spHw;
                ux = camU[0] * spHh; uy = camU[1] * spHh; uz = camU[2] * spHh;
            } else {
                const float yaw = wt.rotationDeg[1] * kDegToRad;
                rx = std::cos(yaw) * spHw; rz = -std::sin(yaw) * spHw;
            }
            const int cols = std::max(1, e.sprite.cols);
            const int rows = std::max(1, e.sprite.rows);
            const int totalFrames = cols * rows;
            const int fIdx = e.sprite.playing
                ? (static_cast<int>(std::max(0.0f, impl_->skyTimeSec * std::max(0.0f, e.sprite.fps))) % totalFrames)
                : ((e.sprite.frame % totalFrames + totalFrames) % totalFrames);
            const int cx = fIdx % cols;
            const int cy = fIdx / cols;
            const float u0 = static_cast<float>(cx) / static_cast<float>(cols);
            const float v0 = static_cast<float>(cy) / static_cast<float>(rows);
            const float u1 = static_cast<float>(cx + 1) / static_cast<float>(cols);
            const float v1 = static_cast<float>(cy + 1) / static_cast<float>(rows);
            const auto& tc = e.sprite.tint;
            const float px = wt.position[0], py = wt.position[1], pz = wt.position[2];
            const Impl::SpriteVertex quad[6]{
                {px - rx - ux, py - ry - uy, pz - rz - uz, u0, v1, tc[0], tc[1], tc[2], tc[3]},
                {px - rx + ux, py - ry + uy, pz - rz + uz, u0, v0, tc[0], tc[1], tc[2], tc[3]},
                {px + rx + ux, py + ry + uy, pz + rz + uz, u1, v0, tc[0], tc[1], tc[2], tc[3]},
                {px - rx - ux, py - ry - uy, pz - rz - uz, u0, v1, tc[0], tc[1], tc[2], tc[3]},
                {px + rx + ux, py + ry + uy, pz + rz + uz, u1, v0, tc[0], tc[1], tc[2], tc[3]},
                {px + rx - ux, py + ry - uy, pz + rz - uz, u1, v1, tc[0], tc[1], tc[2], tc[3]},
            };
            const uint64_t byteOff = (frameBase + spVertOffset) * sizeof(Impl::SpriteVertex);
            std::memcpy(impl_->spriteVbMapped + byteOff, quad, sizeof(quad));
            const auto spIt = spriteTexMap.find(e.id);
            const uint32_t srvSlot = (spIt != spriteTexMap.end()) ? spIt->second : kSrvWhiteSlot;
            cmd->SetGraphicsRootDescriptorTable(1, impl_->SrvGpuHandle(srvSlot));
            D3D12_VERTEX_BUFFER_VIEW vbv{impl_->spriteVbBuffer->GetGPUVirtualAddress() + byteOff, sizeof(quad), sizeof(Impl::SpriteVertex)};
            cmd->IASetVertexBuffers(0, 1, &vbv);
            cmd->DrawInstanced(6, 1, 0, 0);
            spVertOffset += 6u;
            ++drawCalls;
            triangles += 2u;
        }
        if (boundSpritePipe) {
            cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
        }
    }

    // Dynamic swaying & tire-trampled grass pass (1 draw call around camera)
    if (impl_->grassEnabled && impl_->grassPso && impl_->grassVbBuffer) {
        const float dtSec = std::clamp(deltaMs * 0.001f, 0.0005f, 0.05f);
        impl_->rainTimeSec += (rainAmt > 0.02f) ? 0.0f : dtSec;
        if (impl_->rainTimeSec > 1000.0f) impl_->rainTimeSec -= 1000.0f;
        GrassConstants gcb{};
        DirectX::XMStoreFloat4x4(&gcb.viewProj, unjitteredVP);
        gcb.camAndTime = {camPos[0], camPos[1], camPos[2], impl_->rainTimeSec};
        gcb.sunDirAndInt = {sunDir.x, sunDir.y, sunDir.z, activeSunInt};
        gcb.sunColorAndFog = {sunColLin.x, sunColLin.y, sunColLin.z, activeFog};
        uint32_t activeStamps = 0;
        for (GrassStamp& gs : impl_->grassStamps) {
            if (gs.strength > 0.01f) {
                gs.strength = std::max(0.0f, gs.strength - dtSec * 0.12f);
                gcb.stamps[activeStamps] = {gs.x, gs.z, gs.radius, gs.strength};
                gcb.stampDirs[activeStamps] = {gs.dx, gs.dz, 0.0f, 0.0f};
                ++activeStamps;
            }
        }
        bool hasWater = false;
        float waterLevelY = -1e6f;
        for (const Entity& we : scene.Entities()) {
            if (scene.IsWorldVisible(we.id) && we.material.isWater) {
                const TransformComponent wt = scene.ComputeWorldTransform(we.id);
                if (!hasWater || wt.position[1] > waterLevelY) waterLevelY = wt.position[1];
                hasWater = true;
            }
        }
        gcb.fogColor = {bgLin.x, bgLin.y, bgLin.z, static_cast<float>(activeStamps)};
        gcb.maskParams = {impl_->grassMaskHalfExtent, grassMaskHasTex ? 1.0f : 0.0f, waterLevelY, hasWater ? 1.0f : 0.0f};
        gcb.heightParams = {impl_->grassHeightHalfExtent, impl_->grassHeightMinY, impl_->grassHeightMaxY, grassHeightHasTex ? 1.0f : 0.0f};
        const uint64_t gOff = static_cast<uint64_t>(fi) * Impl::kGrassCbStride;
        std::memcpy(impl_->grassCbMapped + gOff, &gcb, sizeof(gcb));
        cmd->SetGraphicsRootSignature(impl_->grassRootSignature.Get());
        cmd->SetPipelineState(impl_->grassPso.Get());
        cmd->SetGraphicsRootConstantBufferView(0, impl_->grassCbBuffer->GetGPUVirtualAddress() + gOff);
        cmd->SetGraphicsRootDescriptorTable(1, impl_->SrvGpuHandle(grassMaskSlot));
        cmd->SetGraphicsRootDescriptorTable(2, impl_->SrvGpuHandle(grassHeightSlot));
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->IASetVertexBuffers(0, 1, &impl_->grassVbv);
        cmd->DrawInstanced(kGrassVertexCount, 1, 0, 0);
        cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
        ++drawCalls;
        triangles += kGrassBladeCount;
    }

    // Dynamic 5,000-streak camera-wrapped rain pass (HDR target)
    if (rainAmt > 0.02f && impl_->rainPso && impl_->rainVbBuffer) {
        impl_->rainTimeSec += std::clamp(deltaMs * 0.001f, 0.0005f, 0.05f);
        if (impl_->rainTimeSec > 1000.0f) impl_->rainTimeSec -= 1000.0f;
        RainConstants rcb{};
        DirectX::XMStoreFloat4x4(&rcb.viewProj, unjitteredVP);
        rcb.camAndTime = {camPos[0], camPos[1], camPos[2], impl_->rainTimeSec};
        rcb.rainParams = {rainAmt, 0.0f, 0.0f, 0.0f};
        const uint64_t rOff = static_cast<uint64_t>(fi) * Impl::kRainCbStride;
        std::memcpy(impl_->rainCbMapped + rOff, &rcb, sizeof(rcb));
        cmd->SetGraphicsRootSignature(impl_->rainRootSignature.Get());
        cmd->SetPipelineState(impl_->rainPso.Get());
        cmd->SetGraphicsRootConstantBufferView(0, impl_->rainCbBuffer->GetGPUVirtualAddress() + rOff);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
        cmd->IASetVertexBuffers(0, 1, &impl_->rainVbv);
        cmd->DrawInstanced(kRainVertexCount, 1, 0, 0);
        cmd->SetGraphicsRootSignature(impl_->meshRootSignature.Get());
        ++drawCalls;
    }

    // Resolve MSAA -> hdrColor when MSAA active
    if (useMsaa) {
        D3D12_RESOURCE_BARRIER bs[2]{
            MakeTransition(impl_->hdrMsaaColor.Get(), impl_->hdrMsaaState, D3D12_RESOURCE_STATE_RESOLVE_SOURCE),
            MakeTransition(impl_->hdrColor.Get(), impl_->hdrColorState, D3D12_RESOURCE_STATE_RESOLVE_DEST)
        };
        cmd->ResourceBarrier(2, bs);
        cmd->ResolveSubresource(impl_->hdrColor.Get(), 0, impl_->hdrMsaaColor.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
        impl_->hdrMsaaState = D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
        auto b = MakeTransition(impl_->hdrColor.Get(), D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &b);
        impl_->hdrColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    // =========================================================================
    // PASS 3.5: Hardware DXR 1.1 Inline Ray Tracing (Shadows + Hemisphere AO)
    // =========================================================================
    bool dxrRanThisFrame = false;
    const bool wantDxr = cvars.GetBool("r.raytracing", true);
    if (!useMsaa && wantDxr && impl_->rayTracing.IsReady() && options.viewMode == ViewportViewMode::Lit) {
        ComPtr<ID3D12GraphicsCommandList4> cmd4;
        if (SUCCEEDED(cmd.As(&cmd4))) {
            std::vector<RtInstanceDesc> rtInstances;
            rtInstances.reserve(draws.size());
            for (const auto& d : draws) {
                if (d.isEditorIcon || !d.entity || !d.mesh || !d.mesh->vertexBuffer || !d.mesh->indexBuffer) continue;
                if (d.entity->material.isWater) continue;
                const uint64_t meshKey = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(d.mesh->vertexBuffer.Get()));
                const uint32_t vCount = static_cast<uint32_t>(d.mesh->vbv.SizeInBytes / sizeof(MeshVertex));
                const bool isDynamicMesh = impl_->deformedMeshes.find(d.entity->id) != impl_->deformedMeshes.end();
                if (!impl_->rayTracing.EnsureBlas(
                        cmd4.Get(), meshKey,
                        d.mesh->vertexBuffer.Get(), vCount, sizeof(MeshVertex),
                        d.mesh->indexBuffer.Get(), d.mesh->indexCount, fi, isDynamicMesh)) {
                    continue;
                }
                RtInstanceDesc inst{};
                inst.meshKey = meshKey;
                DirectX::XMStoreFloat4x4(&inst.world, GetEntityWorldMatrix(scene, *d.entity));
                const DirectX::XMFLOAT3 albedoLin = SrgbToLinear(d.entity->material.baseColor);
                const float refl = std::clamp((1.0f - d.entity->material.roughness) *
                    (0.18f + 0.82f * d.entity->material.metallic), 0.0f, 1.0f);
                inst.colorAndReflectivity = {albedoLin.x, albedoLin.y, albedoLin.z, refl};
                rtInstances.push_back(inst);
            }

            if (!rtInstances.empty()) {
                DirectX::XMVECTOR vpDet{};
                RtDispatchParams rtParams{};
                rtParams.invViewProj = DirectX::XMMatrixInverse(&vpDet, unjitteredVP);
                rtParams.cameraPos = camPos;
                rtParams.sunDir = {sunDir.x, sunDir.y, sunDir.z};
                rtParams.hasDirLight = hasDirLight;
                rtParams.sunShadowStrength = hasDirLight ? cvars.GetFloat("r.rt.shadows", 0.50f) : 0.0f;
                rtParams.aoStrength = activeSsao ? cvars.GetFloat("r.rt.ao", 0.55f) : 0.0f;
                rtParams.aoRadius = 2.5f;
                rtParams.normalBias = 0.04f;
                rtParams.reflectionsEnabled = cvars.GetBool("r.rt.reflections", true);
                rtParams.reflectionStrength = 0.45f;
                rtParams.maxReflectionDist = 180.0f;
                rtParams.temporalWeight = cvars.GetFloat("r.rt.temporal", 0.78f);
                rtParams.width = renW;
                rtParams.height = renH;
                rtParams.frameIndex = fi;

                dxrRanThisFrame = impl_->rayTracing.DispatchAndComposite(
                    cmd4.Get(), rtInstances,
                    impl_->sceneDepth.Get(), impl_->sceneDepthState,
                    impl_->hdrColor.Get(), impl_->hdrColorState,
                    impl_->AuxRtvHandle(kAuxRtvHdr),
                    rtParams);
                // Restore main SRV descriptor heap after DXR compute/composite passes
                cmd->SetDescriptorHeaps(1, heaps);
            }
        }
    }
    impl_->stats.dxrSupported = impl_->rayTracing.IsSupported();
    impl_->stats.dxrActive = dxrRanThisFrame;
    impl_->stats.dxrBlasCount = impl_->rayTracing.BlasCount();
    impl_->stats.dxrTlasInstances = dxrRanThisFrame ? impl_->rayTracing.LastInstanceCount() : 0u;

    // =========================================================================
    // PASS 4: Optional NVIDIA DLSS Super Resolution Evaluate
    // =========================================================================
    uint32_t composeSourceSrv = kSrvHdrColorSlot;
    if (dlssReadyThisFrame) {
        D3D12_RESOURCE_BARRIER bs[4]{
            MakeTransition(impl_->hdrColor.Get(), impl_->hdrColorState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            MakeTransition(impl_->sceneDepth.Get(), impl_->sceneDepthState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            MakeTransition(impl_->motionVectors.Get(), impl_->motionState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            MakeTransition(impl_->dlssOutput.Get(), impl_->dlssOutState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        };
        cmd->ResourceBarrier(4, bs);
        impl_->hdrColorState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        impl_->sceneDepthState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        impl_->motionState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        impl_->dlssOutState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        if (impl_->dlss.Evaluate(cmd.Get(), impl_->hdrColor.Get(), impl_->sceneDepth.Get(),
                impl_->motionVectors.Get(), impl_->dlssOutput.Get(), renW, renH,
                jitterX, jitterY, deltaMs, impl_->resetDlssHistory)) {
            impl_->resetDlssHistory = false;
            composeSourceSrv = kSrvDlssOutputSlot;
        } else {
            // Evaluate failed; restore hdrColor to PIXEL_SHADER_RESOURCE so Bloom/Compose can read it safely.
            auto bHdr = MakeTransition(impl_->hdrColor.Get(), impl_->hdrColorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cmd->ResourceBarrier(1, &bHdr);
            impl_->hdrColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        }
        // DLSS modifies descriptor heap binding; restore our heap & transition output to SRV.
        cmd->SetDescriptorHeaps(1, heaps);
        auto bOut = MakeTransition(impl_->dlssOutput.Get(), impl_->dlssOutState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &bOut);
        impl_->dlssOutState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    } else if (impl_->hdrColorState != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) {
        auto b = MakeTransition(impl_->hdrColor.Get(), impl_->hdrColorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &b);
        impl_->hdrColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    // =========================================================================
    // PASS 5: Emissive Bloom (bright-pass + separable 9-tap Gaussian H/V)
    // =========================================================================
    cmd->SetGraphicsRootSignature(impl_->postRootSignature.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    // Project sun direction for Screen-Space Volumetric Sun Shafts (God Rays)
    float sunUvX = 0.5f, sunUvY = 0.5f, shaftStrength = 0.0f;
    {
        const DirectX::XMVECTOR fwd = DirectX::XMVector3Normalize(DirectX::XMVectorSet(
            camTgt[0] - camPos[0], camTgt[1] - camPos[1], camTgt[2] - camPos[2], 0.0f));
        const DirectX::XMVECTOR sDirV = DirectX::XMVector3Normalize(DirectX::XMVectorSet(sunDir.x, sunDir.y, sunDir.z, 0.0f));
        const float sunFacing = DirectX::XMVectorGetX(DirectX::XMVector3Dot(fwd, sDirV));
        if (hasDirLight && activeBloom && sunFacing > 0.02f && lighting.sunShaftIntensity > 0.001f) {
            const DirectX::XMVECTOR farSun = DirectX::XMVectorSet(
                camPos[0] + sunDir.x * 1000.0f, camPos[1] + sunDir.y * 1000.0f, camPos[2] + sunDir.z * 1000.0f, 1.0f);
            const DirectX::XMVECTOR clip = DirectX::XMVector4Transform(farSun, unjitteredVP);
            DirectX::XMFLOAT4 cf{};
            DirectX::XMStoreFloat4(&cf, clip);
            if (cf.w > 0.01f) {
                sunUvX = (cf.x / cf.w) * 0.5f + 0.5f;
                sunUvY = -(cf.y / cf.w) * 0.5f + 0.5f;
                shaftStrength = lighting.sunShaftIntensity *
                    std::clamp((sunFacing - 0.02f) * 2.2f, 0.0f, 1.0f) *
                    (1.0f - rainAmt * 0.85f);
            }
        }
    }

    auto runPostPass = [&](uint32_t passIdx, float mode, uint32_t srcSrv0, uint32_t srcSrv1) {
        PostConstants pcb{};
        pcb.params0 = {mode, lighting.bloomThreshold, lighting.bloomIntensity, activeAces ? 1.0f : 0.0f};
        pcb.params1 = {lighting.exposure, 1.0f / static_cast<float>(hw), 1.0f / static_cast<float>(hh), activeBloom ? 1.0f : 0.0f};
        pcb.params2 = {impl_->radialBlur, impl_->chromaticAberration, impl_->vignetteStrength, 1.0f};
        pcb.gradeParams = {lighting.colorSaturation, lighting.colorContrast, lighting.colorTemperature, lighting.vignetteIntensity};
        pcb.sunShaftParams = {sunUvX, sunUvY, (mode == 3.0f) ? shaftStrength : 0.0f, 0.94f};
        pcb.postFxExtra = {
            cvars.GetBool("r.fxaa", true) ? 1.0f : 0.0f,
            cvars.GetFloat("r.lensflare", 0.35f),
            cvars.GetBool("r.autoexposure", false) ? 1.0f : 0.0f,
            cvars.GetFloat("r.panini", 0.0f)
        };
        pcb.screenParams = {
            1.0f / static_cast<float>(std::max(1u, outW)),
            1.0f / static_cast<float>(std::max(1u, outH)),
            ssrScale,
            cvars.GetFloat("r.vignette", 0.0f)
        };
        const uint64_t off = (static_cast<uint64_t>(fi) * 5u + passIdx) * Impl::kPostCbStride;
        std::memcpy(impl_->postCbMapped + off, &pcb, sizeof(pcb));
        cmd->SetGraphicsRootConstantBufferView(0, impl_->postCbBuffer->GetGPUVirtualAddress() + off);
        cmd->SetGraphicsRootDescriptorTable(1, impl_->SrvGpuHandle(srcSrv0));
        cmd->SetGraphicsRootDescriptorTable(2, impl_->SrvGpuHandle(srcSrv1));
        cmd->DrawInstanced(3, 1, 0, 0);
    };

    if (activeBloom) {
        D3D12_VIEWPORT bvp{0, 0, static_cast<float>(hw), static_cast<float>(hh), 0, 1};
        D3D12_RECT bsc{0, 0, static_cast<LONG>(hw), static_cast<LONG>(hh)};
        cmd->RSSetViewports(1, &bvp); cmd->RSSetScissorRects(1, &bsc);
        cmd->SetPipelineState(impl_->postBloomPso.Get());

        // Bright-pass -> bloomA
        auto aRT = MakeTransition(impl_->bloomA.Get(), impl_->bloomAState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        cmd->ResourceBarrier(1, &aRT); impl_->bloomAState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        auto aRtv = impl_->AuxRtvHandle(kAuxRtvBloomA);
        cmd->OMSetRenderTargets(1, &aRtv, FALSE, nullptr);
        runPostPass(0, 0.0f, composeSourceSrv, kSrvWhiteSlot);
        auto aSrv = MakeTransition(impl_->bloomA.Get(), impl_->bloomAState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &aSrv); impl_->bloomAState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        // H blur bloomA -> bloomB
        auto bRT = MakeTransition(impl_->bloomB.Get(), impl_->bloomBState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        cmd->ResourceBarrier(1, &bRT); impl_->bloomBState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        auto bRtv = impl_->AuxRtvHandle(kAuxRtvBloomB);
        cmd->OMSetRenderTargets(1, &bRtv, FALSE, nullptr);
        runPostPass(1, 1.0f, kSrvBloomASlot, kSrvWhiteSlot);
        auto bSrv = MakeTransition(impl_->bloomB.Get(), impl_->bloomBState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &bSrv); impl_->bloomBState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        // V blur bloomB -> bloomA
        aRT = MakeTransition(impl_->bloomA.Get(), impl_->bloomAState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        cmd->ResourceBarrier(1, &aRT); impl_->bloomAState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        cmd->OMSetRenderTargets(1, &aRtv, FALSE, nullptr);
        runPostPass(2, 2.0f, kSrvBloomBSlot, kSrvWhiteSlot);
        aSrv = MakeTransition(impl_->bloomA.Get(), impl_->bloomAState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, &aSrv); impl_->bloomAState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    // =========================================================================
    // PASS 6: ACES Filmic Tone Mapping Compose -> BackBuffer
    // =========================================================================
    ID3D12Resource* backBuffer = impl_->renderTargets[fi].Get();
    auto bbRT = MakeTransition(backBuffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->ResourceBarrier(1, &bbRT);
    D3D12_CPU_DESCRIPTOR_HANDLE backRtv = impl_->rtvHeap->GetCPUDescriptorHandleForHeapStart();
    backRtv.ptr += static_cast<SIZE_T>(fi) * impl_->rtvDescriptorSize;
    cmd->OMSetRenderTargets(1, &backRtv, FALSE, nullptr);
    D3D12_VIEWPORT fvp{0, 0, static_cast<float>(outW), static_cast<float>(outH), 0, 1};
    D3D12_RECT fsc{0, 0, static_cast<LONG>(outW), static_cast<LONG>(outH)};
    cmd->RSSetViewports(1, &fvp); cmd->RSSetScissorRects(1, &fsc);
    cmd->SetPipelineState(impl_->postComposePso.Get());
    runPostPass(3, 3.0f, composeSourceSrv, activeBloom ? kSrvBloomASlot : kSrvWhiteSlot);

    // Optional live sub-view blit (horizontally-flipped rear-view mirror OR un-flipped Edit-mode camera preview PiP)
    const float blitX = impl_->mirrorView.enabled ? impl_->mirrorView.rectX : previewRectX;
    const float blitY = impl_->mirrorView.enabled ? impl_->mirrorView.rectY : previewRectY;
    const float blitW = impl_->mirrorView.enabled ? impl_->mirrorView.rectW : previewRectW;
    const float blitH = impl_->mirrorView.enabled ? impl_->mirrorView.rectH : previewRectH;
    if (runSubViewPass && blitW > 8.0f && blitH > 8.0f) {
        PostConstants pcb{};
        pcb.params0 = {4.0f, lighting.bloomThreshold, lighting.bloomIntensity, activeAces ? 1.0f : 0.0f};
        pcb.params1 = {lighting.exposure, 1.0f / static_cast<float>(hw), 1.0f / static_cast<float>(hh), 0.0f};
        pcb.params2 = {0.0f, 0.0f, 0.0f, subViewFlip ? 1.0f : 0.0f};
        const uint64_t off = (static_cast<uint64_t>(fi) * 5u + 4u) * Impl::kPostCbStride;
        std::memcpy(impl_->postCbMapped + off, &pcb, sizeof(pcb));
        D3D12_VIEWPORT mvp{blitX, blitY, blitW, blitH, 0.0f, 1.0f};
        D3D12_RECT msc{
            static_cast<LONG>(std::max(0.0f, blitX)),
            static_cast<LONG>(std::max(0.0f, blitY)),
            static_cast<LONG>(std::min(static_cast<float>(outW), blitX + blitW)),
            static_cast<LONG>(std::min(static_cast<float>(outH), blitY + blitH))
        };
        cmd->RSSetViewports(1, &mvp);
        cmd->RSSetScissorRects(1, &msc);
        cmd->SetGraphicsRootConstantBufferView(0, impl_->postCbBuffer->GetGPUVirtualAddress() + off);
        cmd->SetGraphicsRootDescriptorTable(1, impl_->SrvGpuHandle(kSrvMirrorSlot));
        cmd->SetGraphicsRootDescriptorTable(2, impl_->SrvGpuHandle(kSrvWhiteSlot));
        cmd->DrawInstanced(3, 1, 0, 0);
        cmd->RSSetViewports(1, &fvp);
        cmd->RSSetScissorRects(1, &fsc);
    }

    // =========================================================================
    // PASS 7: Crisp 1x FreeType HUD + Axis Gizmo + Transform Gizmo
    // =========================================================================
    {
        std::vector<HudVertex> hudVerts;
        hudVerts.reserve(2048);
        if (options.showHud && impl_->fontReady) {
            std::vector<std::string> lines;
            lines.push_back(options.hudHeader.empty() ? ("Pi Engine · DX12 " + impl_->stats.featureLevel) : options.hudHeader);
            char perfBuf[96]{};
            std::snprintf(perfBuf, sizeof(perfBuf), "%.1f FPS (%.2f ms) | Draws: %u | Tris: %u", impl_->stats.fps, impl_->stats.frameTimeMs, drawCalls, triangles);
            lines.push_back(perfBuf);
            for (const auto& extra : options.hudLines) if (!extra.empty()) lines.push_back(extra);
            const float uScale = impl_->HudFontUnitScale();
            float maxW = 0; for (const auto& l : lines) maxW = std::max(maxW, impl_->fontAtlas.MeasureTextWidth(l) * uScale);
            const float lineH = static_cast<float>(impl_->fontAtlas.LineHeight()) * uScale;
            const float boxW = maxW + 20.0f, boxH = lineH * lines.size() + 14.0f;
            impl_->AppendHudRect(hudVerts, 12, 12, 12 + boxW, 12 + boxH, 0.07f, 0.08f, 0.10f, 0.72f);
            impl_->AppendHudRect(hudVerts, 12, 12, 14.5f, 12 + boxH, 0.224f, 0.459f, 0.839f, 0.96f);
            float by = 20.0f + impl_->fontAtlas.Ascent() * uScale;
            for (size_t i = 0; i < lines.size(); ++i) {
                impl_->AppendHudText(hudVerts, lines[i], 24.0f, by, i == 0 ? 0.94f : 0.76f, i == 0 ? 0.96f : 0.81f, i == 0 ? 1.0f : 0.89f, 0.98f);
                by += lineH;
            }
        }
        // Render subtle icon markers for Light & Camera entities (Edit mode only).
        if (options.showEditorIcons) {
            for (const Entity& e : scene.Entities()) {
                if (!scene.IsWorldVisible(e.id) || (!e.light.enabled && !e.camera.enabled && e.primitive != PrimitiveType::Empty)) continue;
                const TransformComponent wt = GetEntityWorldTransform(scene, e);
                float sx = 0.0f, sy = 0.0f;
                if (!TransformGizmo::ProjectToScreen(camera, wt.position, static_cast<float>(outW), static_cast<float>(outH), sx, sy)) continue;
                if (e.light.enabled) {
                    const auto& c = e.light.color;
                    impl_->AppendHudDisc(hudVerts, sx, sy, 10.0f, 16, c[0], c[1], c[2], 0.24f);
                    impl_->AppendHudDisc(hudVerts, sx, sy, 5.5f, 14, c[0], c[1], c[2], 0.95f);
                    if (e.light.type == LightType::Directional) {
                        const float el = wt.rotationDeg[0] * kDegToRad;
                        const float az = wt.rotationDeg[1] * kDegToRad;
                        const std::array<float, 3> tip{
                            wt.position[0] - std::cos(el) * std::sin(az) * 1.4f,
                            wt.position[1] - std::sin(el) * 1.4f,
                            wt.position[2] + std::cos(el) * std::cos(az) * 1.4f
                        };
                        float tx = 0.0f, ty = 0.0f;
                        if (TransformGizmo::ProjectToScreen(camera, tip, static_cast<float>(outW), static_cast<float>(outH), tx, ty)) {
                            impl_->AppendHudThickLine(hudVerts, sx, sy, tx, ty, 1.3f, c[0], c[1], c[2], 0.85f);
                        }
                    }
                } else if (e.camera.enabled || e.name.find("Camera") != std::string::npos) {
                    // Draw crisp 3D camera FOV frustum wireframe extending forward from lens
                    const bool isSel = (e.id == selectedEntityId);
                    const bool isMain = e.camera.enabled && e.camera.isMain;
                    const float cr = isSel ? 0.36f : (isMain ? 0.224f : 0.28f);
                    const float cg = isSel ? 0.68f : (isMain ? 0.459f : 0.46f);
                    const float cb = 0.96f;
                    const float ca = isSel ? 0.95f : (isMain ? 0.72f : 0.42f);
                    const float lw = isSel ? 1.8f : 1.15f;

                    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
                        wt.rotationDeg[0] * kDegToRad,
                        wt.rotationDeg[1] * kDegToRad,
                        wt.rotationDeg[2] * kDegToRad);
                    auto xform = [&](float lx, float ly, float lz) {
                        const auto v = DirectX::XMVector3TransformNormal(DirectX::XMVectorSet(lx, ly, lz, 0.0f), R);
                        DirectX::XMFLOAT3 f{};
                        DirectX::XMStoreFloat3(&f, v);
                        return std::array<float, 3>{
                            wt.position[0] + f.x,
                            wt.position[1] + f.y,
                            wt.position[2] + f.z
                        };
                    };
                    const float dist = isSel ? 2.6f : 1.8f;
                    const float fov = std::clamp(e.camera.fovDeg, 20.0f, 120.0f) * kDegToRad;
                    const float halfH = std::tan(fov * 0.5f) * dist;
                    const float halfW = halfH * (16.0f / 9.0f);
                    const float z0 = 0.76f;
                    const float z1 = z0 + dist;
                    const auto apex = xform(0.0f, 0.0f, z0);
                    const auto c0 = xform(-halfW,  halfH, z1);
                    const auto c1 = xform( halfW,  halfH, z1);
                    const auto c2 = xform( halfW, -halfH, z1);
                    const auto c3 = xform(-halfW, -halfH, z1);
                    const auto upTip = xform(0.0f, halfH + dist * 0.20f, z1);
                    auto drawSeg = [&](const std::array<float, 3>& a, const std::array<float, 3>& b) {
                        float ax = 0, ay = 0, bx = 0, by = 0;
                        if (TransformGizmo::ProjectToScreen(camera, a, static_cast<float>(outW), static_cast<float>(outH), ax, ay) &&
                            TransformGizmo::ProjectToScreen(camera, b, static_cast<float>(outW), static_cast<float>(outH), bx, by)) {
                            impl_->AppendHudThickLine(hudVerts, ax, ay, bx, by, lw, cr, cg, cb, ca);
                        }
                    };
                    drawSeg(apex, c0); drawSeg(apex, c1); drawSeg(apex, c2); drawSeg(apex, c3);
                    drawSeg(c0, c1); drawSeg(c1, c2); drawSeg(c2, c3); drawSeg(c3, c0);
                    // Up-direction indicator triangle on top of frustum frame
                    const auto upL = xform(-halfW * 0.28f, halfH, z1);
                    const auto upR = xform( halfW * 0.28f, halfH, z1);
                    drawSeg(upL, upTip); drawSeg(upR, upTip);
                } else if (e.parci.enabled) {
                    // Subtle 4-point star icon marker for Parci particle emitters in Edit mode
                    impl_->AppendHudDisc(hudVerts, sx, sy, 8.0f, 12, 1.0f, 0.62f, 0.16f, 0.28f);
                    impl_->AppendHudThickLine(hudVerts, sx - 7.5f, sy, sx + 7.5f, sy, 1.6f, 1.0f, 0.78f, 0.30f, 0.95f);
                    impl_->AppendHudThickLine(hudVerts, sx, sy - 7.5f, sx, sy + 7.5f, 1.6f, 1.0f, 0.78f, 0.30f, 0.95f);
                } else if (e.id == selectedEntityId) {
                    impl_->AppendHudDisc(hudVerts, sx, sy, 4.0f, 10, 0.85f, 0.88f, 0.95f, 0.90f);
                }
            }
        }

        if (options.showTransformGizmo && selectedEntity && scene.IsWorldVisible(selectedEntity->id)) {
            if (selectedEntity->spline.enabled &&
                options.selectedSplinePointIndex >= 0 &&
                static_cast<size_t>(options.selectedSplinePointIndex) < selectedEntity->spline.points.size()) {
                impl_->AppendEntityTransformGizmoAt(
                    hudVerts, camera,
                    selectedEntity->spline.points[static_cast<size_t>(options.selectedSplinePointIndex)],
                    GizmoMode::Translate, options.highlightedAxis);
            } else {
                const TransformComponent worldTf = GetEntityWorldTransform(scene, *selectedEntity);
                impl_->AppendEntityTransformGizmoAt(hudVerts, camera, worldTf.position, options.gizmoMode, options.highlightedAxis);
            }
        }
        if (hasCamPreview && previewRectW > 8.0f && previewRectH > 8.0f) {
            const float bw = 2.0f;
            const float x0 = previewRectX, y0 = previewRectY, x1 = x0 + previewRectW, y1 = y0 + previewRectH;
            const float barH = 22.0f;
            impl_->AppendHudRect(hudVerts, x0 - bw, y0 - barH - bw, x1 + bw, y0, 0.08f, 0.10f, 0.14f, 0.90f);
            impl_->AppendHudRect(hudVerts, x0 - bw, y0 - barH - bw, x1 + bw, y0 - barH, 0.224f, 0.459f, 0.839f, 0.98f);
            impl_->AppendHudRect(hudVerts, x0 - bw, y1, x1 + bw, y1 + bw, 0.224f, 0.459f, 0.839f, 0.98f);
            impl_->AppendHudRect(hudVerts, x0 - bw, y0 - barH, x0, y1, 0.224f, 0.459f, 0.839f, 0.98f);
            impl_->AppendHudRect(hudVerts, x1, y0 - barH, x1 + bw, y1, 0.224f, 0.459f, 0.839f, 0.98f);
            if (impl_->fontReady) {
                impl_->AppendHudText(hudVerts, previewLabel + "  (Preview)", x0 + 8.0f, y0 - 6.0f, 0.92f, 0.95f, 1.0f, 0.98f);
            }
        }
        if (options.showAxisGizmo) {
            impl_->AppendAxisGizmoOverlay(hudVerts, camera);
        }

        // Engine-native Game UI Canvas elements (serialized in Scene v16, rendered in Editor & PiRuntime.exe)
        for (const Entity& ue : scene.Entities()) {
            if (!scene.IsWorldVisible(ue.id) || !ue.ui.enabled) continue;
            if (options.showEditorIcons && !ue.ui.showInEdit) continue;
            const float px = ue.ui.x * static_cast<float>(outW);
            const float py = ue.ui.y * static_cast<float>(outH);
            const float pw = ue.ui.width * static_cast<float>(outW);
            const float ph = ue.ui.height * static_cast<float>(outH);
            const auto& bg = ue.ui.color;
            const auto& ac = ue.ui.accentColor;
            switch (ue.ui.type) {
            case UiElementType::Panel:
                impl_->AppendHudRect(hudVerts, px, py, px + pw, py + ph, bg[0], bg[1], bg[2], bg[3]);
                impl_->AppendHudRect(hudVerts, px, py, px + 3.0f, py + ph, ac[0], ac[1], ac[2], ac[3]);
                if (!ue.ui.text.empty() && impl_->fontReady) {
                    const float uiScale = std::clamp(ue.ui.fontScale, 0.25f, 6.0f);
                    const float asc = static_cast<float>(impl_->fontAtlas.Ascent()) * impl_->HudFontUnitScale() * uiScale;
                    impl_->AppendHudTextScaled(hudVerts, ue.ui.text, px + 12.0f, py + ph * 0.5f + asc * 0.35f, uiScale, 0, 0.94f, 0.96f, 1.0f, 0.98f);
                }
                break;
            case UiElementType::Label:
                if (!ue.ui.text.empty() && impl_->fontReady) {
                    impl_->AppendHudTextScaled(hudVerts, ue.ui.text, px, py, std::clamp(ue.ui.fontScale, 0.25f, 6.0f), 0, ac[0], ac[1], ac[2], ac[3]);
                }
                break;
            case UiElementType::ProgressBar: {
                const float val = std::clamp(ue.ui.value, 0.0f, 1.0f);
                impl_->AppendHudRect(hudVerts, px, py, px + pw, py + ph, bg[0], bg[1], bg[2], bg[3]);
                if (pw > 4.0f && ph > 4.0f && val > 0.001f) {
                    impl_->AppendHudRect(hudVerts, px + 2.0f, py + 2.0f, px + 2.0f + (pw - 4.0f) * val, py + ph - 2.0f, ac[0], ac[1], ac[2], ac[3]);
                }
                if (!ue.ui.text.empty() && impl_->fontReady) {
                    const float uiScale = std::clamp(ue.ui.fontScale, 0.25f, 6.0f);
                    const float asc = static_cast<float>(impl_->fontAtlas.Ascent()) * impl_->HudFontUnitScale() * uiScale;
                    impl_->AppendHudTextScaled(hudVerts, ue.ui.text, px + pw * 0.5f, py + ph * 0.5f + asc * 0.35f, uiScale, 1, 0.96f, 0.97f, 1.0f, 0.98f);
                }
                break;
            }
            case UiElementType::Crosshair: {
                const float arm = std::max(4.0f, ue.ui.width * static_cast<float>(outH));
                const float gap = std::max(2.0f, arm * 0.45f);
                const float th = std::max(1.0f, ue.ui.height * static_cast<float>(outH));
                impl_->AppendHudThickLine(hudVerts, px - gap - arm, py, px - gap, py, th * 0.5f, ac[0], ac[1], ac[2], ac[3]);
                impl_->AppendHudThickLine(hudVerts, px + gap, py, px + gap + arm, py, th * 0.5f, ac[0], ac[1], ac[2], ac[3]);
                impl_->AppendHudThickLine(hudVerts, px, py - gap - arm, px, py - gap, th * 0.5f, ac[0], ac[1], ac[2], ac[3]);
                impl_->AppendHudThickLine(hudVerts, px, py + gap, px, py + gap + arm, th * 0.5f, ac[0], ac[1], ac[2], ac[3]);
                impl_->AppendHudDisc(hudVerts, px, py, std::max(1.2f, th * 0.7f), 8, ac[0], ac[1], ac[2], ac[3]);
                break;
            }
            }
        }

        // Dynamic script-driven game HUD layer (renders cleanly in Play mode)
        for (const HudDrawCmd& c : impl_->gameHudCmds) {
            switch (c.kind) {
            case HudCmdKind::Rect:
                if (std::fabs(c.p0) > 0.01f) impl_->AppendHudSkewRect(hudVerts, c.x, c.y, c.w, c.h, c.p0, c.r, c.g, c.b, c.a);
                else impl_->AppendHudRect(hudVerts, c.x, c.y, c.x + c.w, c.y + c.h, c.r, c.g, c.b, c.a);
                break;
            case HudCmdKind::Line:
                impl_->AppendHudThickLine(hudVerts, c.x, c.y, c.w, c.h, std::max(0.5f, c.p0 * 0.5f), c.r, c.g, c.b, c.a);
                break;
            case HudCmdKind::Disc:
                impl_->AppendHudDisc(hudVerts, c.x, c.y, c.w, std::clamp(c.segments, 6, 48), c.r, c.g, c.b, c.a);
                break;
            case HudCmdKind::Arc:
                impl_->AppendHudArc(hudVerts, c.x, c.y, c.w, c.p0, c.p1, c.p2, c.segments, c.r, c.g, c.b, c.a);
                break;
            case HudCmdKind::Text:
                impl_->AppendHudTextScaled(hudVerts, c.text, c.x, c.y, c.p0 <= 0.0f ? 1.0f : c.p0, static_cast<int>(c.p1), c.r, c.g, c.b, c.a);
                break;
            }
        }

        if (!hudVerts.empty()) {
            const uint64_t hOff = static_cast<uint64_t>(fi) * kMaxHudVertices * sizeof(HudVertex);
            const size_t copyBytes = std::min(hudVerts.size(), static_cast<size_t>(kMaxHudVertices)) * sizeof(HudVertex);
            std::memcpy(impl_->hudVbMapped + hOff, hudVerts.data(), copyBytes);
            D3D12_VERTEX_BUFFER_VIEW hVbv{impl_->hudVbBuffer->GetGPUVirtualAddress() + hOff, static_cast<UINT>(copyBytes), sizeof(HudVertex)};
            cmd->SetGraphicsRootSignature(impl_->hudRootSignature.Get());
            cmd->SetPipelineState(impl_->hudPso.Get());
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmd->SetGraphicsRootDescriptorTable(0, impl_->SrvGpuHandle(kSrvFontAtlasSlot));
            cmd->IASetVertexBuffers(0, 1, &hVbv);
            cmd->DrawInstanced(static_cast<UINT>(copyBytes / sizeof(HudVertex)), 1, 0, 0);
            ++drawCalls;
        }
    }

    if (impl_->pendingRgbaCapture) {
        ImageRGBA* dstImg = impl_->pendingRgbaCapture;
        impl_->pendingRgbaCapture = nullptr;
        impl_->ReadBackBufferToRgba(backBuffer, *dstImg);
    } else if (!impl_->pendingScreenshotPath.empty()) {
        const std::string outPath = std::move(impl_->pendingScreenshotPath);
        impl_->pendingScreenshotPath.clear();
        impl_->SaveBackBufferToPng(backBuffer, outPath);
    } else {
        auto toPres = MakeTransition(backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        cmd->ResourceBarrier(1, &toPres);
        if (FAILED(cmd->Close())) return false;
        ID3D12CommandList* lists[]{cmd.Get()};
        impl_->commandQueue->ExecuteCommandLists(1, lists);
    }

    if (FAILED(impl_->swapChain->Present(1, 0))) return false;
    const uint64_t fv = impl_->nextFenceValue++;
    impl_->commandQueue->Signal(impl_->fence.Get(), fv);
    impl_->frameFenceValues[fi] = fv;
    impl_->frameIndex = impl_->swapChain->GetCurrentBackBufferIndex();

    DirectX::XMStoreFloat4x4(&impl_->prevViewProj, unjitteredVP);
    impl_->hasPrevViewProj = true;
    impl_->stats.drawCalls = drawCalls;
    impl_->stats.triangles = triangles;
    impl_->stats.visibleEntities = visibleCount;
    impl_->stats.culledEntities = culledCount;
    return true;
}

bool DX12Renderer::RenderLoadingScreen(const std::string& title, const std::string& status,
                                       float progress01, float animTimeSec,
                                       const LoadingScreenStyle& style) {
    if (!impl_->initialized || !impl_->swapChain || !impl_->hudPso || !impl_->hudRootSignature) return false;
    const uint32_t outW = impl_->stats.viewportWidth;
    const uint32_t outH = impl_->stats.viewportHeight;
    if (outW == 0 || outH == 0) return false;

    // Resolve optional custom background image BEFORE resetting the command list (UploadTexture2D waits on GPU).
    bool hasBg = false;
    uint32_t bgSlot = kSrvWhiteSlot;
    if (!style.bgImagePath.empty()) {
        bgSlot = impl_->ResolveTextureSlot(style.bgImagePath, kSrvWhiteSlot, hasBg);
    }

    const uint32_t fi = impl_->frameIndex;
    if (!impl_->WaitForFrame(fi)) return false;

    auto& alloc = impl_->commandAllocators[fi];
    auto& cmd = impl_->commandList;
    if (FAILED(alloc->Reset()) || FAILED(cmd->Reset(alloc.Get(), nullptr))) return false;

    ID3D12Resource* backBuffer = impl_->renderTargets[fi].Get();
    auto bbRT = MakeTransition(backBuffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->ResourceBarrier(1, &bbRT);

    D3D12_CPU_DESCRIPTOR_HANDLE backRtv = impl_->rtvHeap->GetCPUDescriptorHandleForHeapStart();
    backRtv.ptr += static_cast<SIZE_T>(fi) * impl_->rtvDescriptorSize;
    const float bg[4]{style.bgColor[0], style.bgColor[1], style.bgColor[2], 1.0f};
    cmd->ClearRenderTargetView(backRtv, bg, 0, nullptr);
    cmd->OMSetRenderTargets(1, &backRtv, FALSE, nullptr);

    D3D12_VIEWPORT fvp{0, 0, static_cast<float>(outW), static_cast<float>(outH), 0, 1};
    D3D12_RECT fsc{0, 0, static_cast<LONG>(outW), static_cast<LONG>(outH)};
    cmd->RSSetViewports(1, &fvp);
    cmd->RSSetScissorRects(1, &fsc);

    ID3D12DescriptorHeap* heaps[]{impl_->srvHeap.Get()};
    cmd->SetDescriptorHeaps(1, heaps);

    cmd->SetGraphicsRootSignature(impl_->hudRootSignature.Get());
    cmd->SetPipelineState(impl_->hudPso.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const uint64_t hBaseOff = static_cast<uint64_t>(fi) * kMaxHudVertices * sizeof(HudVertex);
    uint64_t usedVerts = 0;

    if (hasBg) {
        const HudVertex bgQuad[6]{
            {-1.0f,  1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f},
            { 1.0f,  1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f},
            { 1.0f, -1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f},
            {-1.0f,  1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f},
            { 1.0f, -1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f},
            {-1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f}
        };
        std::memcpy(impl_->hudVbMapped + hBaseOff, bgQuad, sizeof(bgQuad));
        D3D12_VERTEX_BUFFER_VIEW bgVbv{impl_->hudVbBuffer->GetGPUVirtualAddress() + hBaseOff, sizeof(bgQuad), sizeof(HudVertex)};
        cmd->SetGraphicsRootDescriptorTable(0, impl_->SrvGpuHandle(bgSlot));
        cmd->IASetVertexBuffers(0, 1, &bgVbv);
        cmd->DrawInstanced(6, 1, 0, 0);
        usedVerts += 6;
    }

    const float p = std::clamp(progress01, 0.0f, 1.0f);
    const int pct = static_cast<int>(std::round(p * 100.0f));
    const float spinX = 34.0f;
    const float spinY = static_cast<float>(outH) - 32.0f;

    std::vector<HudVertex> hudVerts;
    hudVerts.reserve(512);

    (void)title;
    if (hasBg) {
        impl_->AppendHudRect(hudVerts, 0.0f, static_cast<float>(outH) - 68.0f,
                             static_cast<float>(outW), static_cast<float>(outH),
                             style.bgColor[0], style.bgColor[1], style.bgColor[2], 0.52f);
    }

    // Minimalist bottom-left spinner arc + customizable loading label in Inter font
    impl_->AppendHudArc(hudVerts, spinX, spinY, 9.5f, 0.0f, 360.0f, 2.2f, 28,
                        std::min(1.0f, style.bgColor[0] + 0.07f),
                        std::min(1.0f, style.bgColor[1] + 0.09f),
                        std::min(1.0f, style.bgColor[2] + 0.13f), 1.0f);
    const float headDeg = std::fmod(animTimeSec * 280.0f, 360.0f);
    impl_->AppendHudArc(hudVerts, spinX, spinY, 9.5f, headDeg, headDeg + 115.0f, 2.4f, 18,
                        style.accentColor[0], style.accentColor[1], style.accentColor[2], 1.0f);

    if (impl_->fontReady) {
        const std::string baseText = status.empty() ? "Loading Shaders..." : status;
        const std::string label = baseText + " (" + std::to_string(pct) + "%)";
        impl_->AppendHudTextScaled(hudVerts, label, 54.0f, spinY, 1.0f, 0,
                                   0.894f, 0.918f, 0.961f, 1.0f);
    }

    if (!hudVerts.empty()) {
        const uint64_t hOff = hBaseOff + usedVerts * sizeof(HudVertex);
        const size_t maxRem = static_cast<size_t>(kMaxHudVertices - usedVerts);
        const size_t copyBytes = std::min(hudVerts.size(), maxRem) * sizeof(HudVertex);
        std::memcpy(impl_->hudVbMapped + hOff, hudVerts.data(), copyBytes);
        D3D12_VERTEX_BUFFER_VIEW hVbv{impl_->hudVbBuffer->GetGPUVirtualAddress() + hOff, static_cast<UINT>(copyBytes), sizeof(HudVertex)};
        cmd->SetGraphicsRootDescriptorTable(0, impl_->SrvGpuHandle(kSrvFontAtlasSlot));
        cmd->IASetVertexBuffers(0, 1, &hVbv);
        cmd->DrawInstanced(static_cast<UINT>(copyBytes / sizeof(HudVertex)), 1, 0, 0);
    }

    if (impl_->pendingRgbaCapture) {
        ImageRGBA* dstImg = impl_->pendingRgbaCapture;
        impl_->pendingRgbaCapture = nullptr;
        impl_->ReadBackBufferToRgba(backBuffer, *dstImg);
    } else if (!impl_->pendingScreenshotPath.empty()) {
        const std::string outPath = std::move(impl_->pendingScreenshotPath);
        impl_->pendingScreenshotPath.clear();
        impl_->SaveBackBufferToPng(backBuffer, outPath);
    } else {
        auto toPres = MakeTransition(backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        cmd->ResourceBarrier(1, &toPres);
        if (FAILED(cmd->Close())) return false;
        ID3D12CommandList* lists[]{cmd.Get()};
        impl_->commandQueue->ExecuteCommandLists(1, lists);
    }

    if (FAILED(impl_->swapChain->Present(1, 0))) return false;
    const uint64_t fv = impl_->nextFenceValue++;
    impl_->commandQueue->Signal(impl_->fence.Get(), fv);
    impl_->frameFenceValues[fi] = fv;
    impl_->frameIndex = impl_->swapChain->GetCurrentBackBufferIndex();
    return true;
}

void DX12Renderer::PreloadSceneAssets(const Scene& scene, const AssetProgressCallback& progressCb) {
    if (!impl_->initialized) return;

    std::unordered_set<std::string> seenMeshes;
    std::unordered_set<std::string> seenTex;
    std::vector<std::string> meshPaths;
    std::vector<std::string> texPaths;

    auto addMesh = [&](const std::string& p) {
        if (p.empty() || !seenMeshes.insert(p).second) return;
        if (impl_->customMeshCache.count(p) || impl_->failedMeshPaths.count(p)) return;
        meshPaths.push_back(p);
    };
    auto addTex = [&](const std::string& p) {
        if (p.empty() || !seenTex.insert(p).second) return;
        if (impl_->textureCache.count(p) || impl_->failedTexturePaths.count(p)) return;
        texPaths.push_back(p);
    };

    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id)) continue;
        if (e.primitive == PrimitiveType::CustomMesh) addMesh(e.meshPath);
        addTex(e.material.texturePath);
        addTex(e.material.normalMapPath);
        addTex(e.material.roughnessMapPath);
        addTex(e.material.aoMapPath);
    }
    if (!impl_->grassMaskPath.empty()) addTex(impl_->grassMaskPath);

    const uint32_t total = static_cast<uint32_t>(meshPaths.size() + texPaths.size());
    if (total == 0) return;

    auto baseName = [](const std::string& p) {
        try {
            return std::filesystem::path(p).filename().string();
        } catch (...) {
            return p;
        }
    };

    uint32_t done = 0;
    for (const std::string& mp : meshPaths) {
        impl_->ResolveCustomMesh(mp);
        ++done;
        if (progressCb) progressCb(done, total, baseName(mp));
    }
    for (const std::string& tp : texPaths) {
        bool hasTex = false;
        impl_->ResolveTextureSlot(tp, kSrvWhiteSlot, hasTex);
        ++done;
        if (progressCb) progressCb(done, total, baseName(tp));
    }
}

void DX12Renderer::SetAsyncAssetStreaming(bool enabled) {
    impl_->asyncAssetStreaming = enabled;
    if (enabled) {
        impl_->EnsureAssetWorkersStarted();
    }
}

bool DX12Renderer::IsAsyncAssetStreaming() const {
    return impl_->asyncAssetStreaming;
}

void DX12Renderer::GetAssetStreamingStatus(uint32_t& outPending, uint32_t& outCompleted, uint32_t& outTotal) const {
    outPending = impl_->streamPending.load();
    outCompleted = impl_->streamCompleted.load();
    outTotal = impl_->streamTotal.load();
}

void DX12Renderer::FlushAsyncAssets(const Scene& scene) {
    if (!impl_->initialized) return;
    if (!impl_->asyncAssetStreaming) {
        PreloadSceneAssets(scene);
        return;
    }
    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id)) continue;
        bool dummy = false;
        if (e.primitive == PrimitiveType::CustomMesh) impl_->TryResolveCustomMesh(e.meshPath);
        impl_->TryResolveTextureSlot(e.material.texturePath, kSrvWhiteSlot, dummy);
        impl_->TryResolveTextureSlot(e.material.normalMapPath, kSrvFlatNormalSlot, dummy);
        impl_->TryResolveTextureSlot(e.material.roughnessMapPath, kSrvWhiteSlot, dummy);
        impl_->TryResolveTextureSlot(e.material.aoMapPath, kSrvWhiteSlot, dummy);
        if (e.sprite.enabled && !e.sprite.texturePath.empty()) {
            impl_->TryResolveTextureSlot(e.sprite.texturePath, kSrvWhiteSlot, dummy);
        }
    }
    if (!impl_->grassMaskPath.empty()) {
        bool dummy = false;
        impl_->TryResolveTextureSlot(impl_->grassMaskPath, kSrvWhiteSlot, dummy);
    }
    if (!impl_->grassHeightmapPath.empty()) {
        bool dummy = false;
        impl_->TryResolveTextureSlot(impl_->grassHeightmapPath, kSrvWhiteSlot, dummy);
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (impl_->streamPending.load() > 0 && std::chrono::steady_clock::now() < deadline) {
        impl_->DrainReadyAssetsBatch(64, 64, 1000.0);
        if (impl_->streamPending.load() > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
}

void DX12Renderer::EmitParticle(const ParticleDesc& desc) {
    if (!impl_->initialized) return;
    ParciSpawnDesc sd{};
    sd.position = desc.position;
    sd.velocity = desc.velocity;
    sd.colorStart = desc.colorStart;
    sd.colorEnd = desc.colorEnd;
    sd.sizeStart = desc.sizeStart;
    sd.sizeEnd = desc.sizeEnd;
    sd.lifeSec = desc.lifeSec;
    sd.gravity = desc.gravity;
    sd.drag = desc.drag;
    sd.additive = desc.additive;
    sd.shape = ParciParticleShape::SoftGlow;
    impl_->parci.EmitOne(sd);
}

void DX12Renderer::TriggerParciBurst(const Entity& entity, uint32_t count) {
    if (!impl_->initialized) return;
    impl_->parci.TriggerBurst(entity, count);
}

uint32_t DX12Renderer::ParciActiveCount() const {
    return impl_->parci.ActiveCount();
}

void DX12Renderer::ClearParticles() {
    impl_->parci.Clear();
}

void DX12Renderer::SetRainIntensity(float amount) {
    impl_->rainIntensity = std::clamp(amount, 0.0f, 1.0f);
}

float DX12Renderer::GetRainIntensity() const {
    return impl_->rainIntensity;
}

void DX12Renderer::SetPostEffects(float radialBlur, float chromaticAberration, float vignette) {
    impl_->radialBlur = std::clamp(radialBlur, 0.0f, 2.5f);
    impl_->chromaticAberration = std::clamp(chromaticAberration, 0.0f, 1.5f);
    impl_->vignetteStrength = std::clamp(vignette, 0.0f, 1.0f);
}

void DX12Renderer::SetTechniqueEnabled(uint32_t index, bool enabled) {
    if (index < impl_->techEnabled.size()) impl_->techEnabled[index] = enabled;
}

bool DX12Renderer::IsTechniqueEnabled(uint32_t index) const {
    return index < impl_->techEnabled.size() ? impl_->techEnabled[index] : true;
}

void DX12Renderer::SetGrassEnabled(bool enabled) {
    impl_->grassEnabled = enabled;
}

void DX12Renderer::SetGrassMask(const std::string& texturePath, float halfExtent) {
    impl_->grassMaskPath = texturePath;
    impl_->grassMaskHalfExtent = std::max(1.0f, halfExtent);
}

void DX12Renderer::SetGrassHeightmap(const std::string& texturePath, float halfExtent, float minY, float maxY) {
    if (!texturePath.empty()) {
        InvalidateTexture(texturePath);
    }
    const bool changed = (impl_->grassHeightmapPath != texturePath) ||
                         (std::abs(impl_->grassHeightHalfExtent - std::max(1.0f, halfExtent)) > 1e-3f) ||
                         (std::abs(impl_->grassHeightMinY - minY) > 1e-3f) ||
                         (std::abs(impl_->grassHeightMaxY - maxY) > 1e-3f);
    impl_->grassHeightmapPath = texturePath;
    impl_->grassHeightHalfExtent = std::max(1.0f, halfExtent);
    impl_->grassHeightMinY = minY;
    impl_->grassHeightMaxY = maxY;
    impl_->warnedGrassHeightmapPath.clear();
    if (changed && !texturePath.empty()) {
        Logger::Instance().Info("Grass heightmap set: " + texturePath +
            " halfExtent=" + std::to_string(impl_->grassHeightHalfExtent) +
            " y=" + std::to_string(minY) + ".." + std::to_string(maxY));
    }
}

void DX12Renderer::InvalidateTexture(const std::string& texturePath) {
    if (texturePath.empty()) return;
    impl_->failedTexturePaths.erase(texturePath);
    auto it = impl_->textureCache.find(texturePath);
    if (it != impl_->textureCache.end()) {
        impl_->WaitForGpu();
        impl_->freeSrvSlots.push_back(it->second.srvSlot);
        impl_->textureCache.erase(it);
        impl_->stats.loadedTextures = static_cast<uint32_t>(impl_->textureCache.size());
    }
}

void DX12Renderer::InvalidateMesh(const std::string& meshPath) {
    if (meshPath.empty()) return;
    impl_->failedMeshPaths.erase(meshPath);
    auto it = impl_->customMeshCache.find(meshPath);
    if (it != impl_->customMeshCache.end()) {
        impl_->WaitForGpu();
        impl_->rayTracing.ResetGeometryCache();
        impl_->customMeshCache.erase(it);
        impl_->stats.loadedCustomMeshes = static_cast<uint32_t>(impl_->customMeshCache.size());
    }
}

void DX12Renderer::SetDebugNavPath(const std::vector<std::array<float, 3>>& points) {
    impl_->debugNavPath = points;
}

void DX12Renderer::SetCameraPathPreview(
    const std::vector<std::array<float, 3>>& curvePoints,
    const std::vector<std::array<float, 3>>& keyframePoints) {
    impl_->camPathCurve = curvePoints;
    impl_->camPathKeyframes = keyframePoints;
}

bool DX12Renderer::CaptureFrameRgba(
    const Scene& scene,
    const Camera& camera,
    uint32_t selectedEntityId,
    const RenderOptions& options,
    ImageRGBA& outImage) {
    if (!impl_->initialized) return false;
    FlushAsyncAssets(scene);
    outImage = ImageRGBA{};
    impl_->pendingRgbaCapture = &outImage;
    const bool ok = RenderFrame(scene, camera, selectedEntityId, options);
    impl_->pendingRgbaCapture = nullptr;
    return ok && !outImage.pixels.empty() && outImage.width > 0 && outImage.height > 0;
}

void DX12Renderer::SetAiDebugState(const std::vector<std::pair<uint32_t, uint32_t>>& perceivedPairs,
                                   const std::vector<std::array<float, 4>>& noiseRings) {
    impl_->aiPerceivedPairs = perceivedPairs;
    impl_->aiNoiseRings = noiseRings;
}

void DX12Renderer::StampGrass(float worldX, float worldZ, float radius, float dirX, float dirZ) {
    const float len = std::hypot(dirX, dirZ);
    const float nx = (len > 1e-4f) ? (dirX / len) : 0.0f;
    const float nz = (len > 1e-4f) ? (dirZ / len) : 1.0f;
    GrassStamp& s = impl_->grassStamps[impl_->nextGrassStamp % impl_->grassStamps.size()];
    impl_->nextGrassStamp = (impl_->nextGrassStamp + 1u) % static_cast<uint32_t>(impl_->grassStamps.size());
    s = {worldX, worldZ, std::max(0.35f, radius), 1.0f, nx, nz};
}

void DX12Renderer::SetMirrorView(bool enabled, const std::array<float, 3>& eyePos, const std::array<float, 3>& targetPos,
                                 float rectX, float rectY, float rectW, float rectH,
                                 const std::vector<std::string>& excludeNames) {
    impl_->mirrorView.enabled = enabled;
    impl_->mirrorView.eyePos = eyePos;
    impl_->mirrorView.targetPos = targetPos;
    impl_->mirrorView.rectX = rectX;
    impl_->mirrorView.rectY = rectY;
    impl_->mirrorView.rectW = rectW;
    impl_->mirrorView.rectH = rectH;
    impl_->mirrorView.excludeNames = excludeNames;
}

bool DX12Renderer::DeformEntityMesh(uint32_t entityId, const std::string& meshPath,
                                    const std::array<float, 3>& localAt, const std::array<float, 3>& localDir,
                                    float radius, float depth) {
    if (!impl_->initialized || meshPath.empty()) return false;
    auto it = impl_->deformedMeshes.find(entityId);
    if (it == impl_->deformedMeshes.end() || it->second.sourcePath != meshPath) {
        MeshData loaded;
        std::string err;
        if (!ModelLoader::LoadFromFile(meshPath, loaded, err) || loaded.vertices.empty() || loaded.indices.empty()) {
            return false;
        }
        DeformableGpuMesh dm{};
        dm.sourcePath = meshPath;
        dm.origVertices = loaded.vertices;
        dm.curVertices = loaded.vertices;
        dm.indices = loaded.indices;
        const UINT64 vbBytes = dm.curVertices.size() * sizeof(MeshVertex);
        const UINT64 ibBytes = dm.indices.size() * sizeof(uint32_t);
        if (!impl_->CreateUploadBuffer(vbBytes, dm.gpu.vertexBuffer, &dm.vbMapped, err)) return false;
        uint8_t* ibMapped = nullptr;
        if (!impl_->CreateUploadBuffer(ibBytes, dm.gpu.indexBuffer, &ibMapped, err)) return false;
        std::memcpy(dm.vbMapped, dm.curVertices.data(), vbBytes);
        std::memcpy(ibMapped, dm.indices.data(), ibBytes);
        dm.gpu.indexBuffer->Unmap(0, nullptr);
        dm.gpu.vbv = {dm.gpu.vertexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(vbBytes), sizeof(MeshVertex)};
        dm.gpu.ibv = {dm.gpu.indexBuffer->GetGPUVirtualAddress(), static_cast<UINT>(ibBytes), DXGI_FORMAT_R32_UINT};
        dm.gpu.indexCount = static_cast<UINT>(dm.indices.size());
        dm.gpu.boundsMin = loaded.boundsMin;
        dm.gpu.boundsMax = loaded.boundsMax;
        if (it != impl_->deformedMeshes.end() && it->second.gpu.vertexBuffer && it->second.vbMapped) {
            impl_->WaitForGpu();
            it->second.gpu.vertexBuffer->Unmap(0, nullptr);
        }
        it = impl_->deformedMeshes.insert_or_assign(entityId, std::move(dm)).first;
    }

    DeformableGpuMesh& dm = it->second;
    const float R = std::max(0.15f, radius);
    const float D = std::clamp(depth, 0.02f, 0.65f);
    bool hit = false;
    for (size_t i = 0; i < dm.curVertices.size(); ++i) {
        auto& p = dm.curVertices[i].position;
        const auto& o = dm.origVertices[i].position;
        const float dx = p[0] - localAt[0], dy = p[1] - localAt[1], dz = p[2] - localAt[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d > R) continue;
        hit = true;
        const float n = 0.55f + 0.45f * std::sin(o[0] * 11.3f + o[1] * 7.1f + o[2] * 9.7f);
        const float f = std::pow(1.0f - d / R, 1.5f) * D * n;
        const float cr = std::sin(o[2] * 17.0f + o[0] * 13.0f) * f * 0.28f;
        float nx = p[0] + localDir[0] * f + cr;
        float ny = p[1] + localDir[1] * f + cr * 0.6f;
        float nz = p[2] + localDir[2] * f - cr * 0.4f;
        const float ox = nx - o[0], oy = ny - o[1], oz = nz - o[2];
        const float off = std::sqrt(ox * ox + oy * oy + oz * oz);
        constexpr float kLim = 0.55f;
        if (off > kLim) {
            const float q = kLim / off;
            nx = o[0] + ox * q; ny = o[1] + oy * q; nz = o[2] + oz * q;
        }
        p = {nx, ny, nz};
    }
    if (!hit) return false;

    for (auto& v : dm.curVertices) v.normal = {0.0f, 0.0f, 0.0f};
    for (size_t t = 0; t + 2 < dm.indices.size(); t += 3) {
        const uint32_t i0 = dm.indices[t], i1 = dm.indices[t + 1], i2 = dm.indices[t + 2];
        const auto& a = dm.curVertices[i0].position;
        const auto& b = dm.curVertices[i1].position;
        const auto& c = dm.curVertices[i2].position;
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
        const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        const float fnx = uy * vz - uz * vy, fny = uz * vx - ux * vz, fnz = ux * vy - uy * vx;
        for (uint32_t idx : {i0, i1, i2}) {
            dm.curVertices[idx].normal[0] += fnx;
            dm.curVertices[idx].normal[1] += fny;
            dm.curVertices[idx].normal[2] += fnz;
        }
    }
    for (auto& v : dm.curVertices) {
        const float l = std::sqrt(v.normal[0]*v.normal[0] + v.normal[1]*v.normal[1] + v.normal[2]*v.normal[2]);
        if (l > 1e-6f) { v.normal[0] /= l; v.normal[1] /= l; v.normal[2] /= l; }
        else v.normal = {0.0f, 1.0f, 0.0f};
    }
    std::memcpy(dm.vbMapped, dm.curVertices.data(), dm.curVertices.size() * sizeof(MeshVertex));
    if (dm.gpu.vertexBuffer) {
        impl_->rayTracing.InvalidateBlas(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(dm.gpu.vertexBuffer.Get())));
    }
    return true;
}

void DX12Renderer::ResetEntityDeform(uint32_t entityId) {
    auto it = impl_->deformedMeshes.find(entityId);
    if (it == impl_->deformedMeshes.end()) return;
    it->second.curVertices = it->second.origVertices;
    if (it->second.vbMapped) {
        std::memcpy(it->second.vbMapped, it->second.curVertices.data(), it->second.curVertices.size() * sizeof(MeshVertex));
    }
    if (it->second.gpu.vertexBuffer) {
        impl_->rayTracing.InvalidateBlas(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(it->second.gpu.vertexBuffer.Get())));
    }
}

void DX12Renderer::ClearAllDeforms() {
    if (!impl_->deformedMeshes.empty()) {
        impl_->WaitForGpu();
    }
    for (auto& [id, dm] : impl_->deformedMeshes) {
        (void)id;
        if (dm.gpu.vertexBuffer) {
            impl_->rayTracing.InvalidateBlas(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(dm.gpu.vertexBuffer.Get())));
        }
        if (dm.gpu.vertexBuffer && dm.vbMapped) {
            dm.gpu.vertexBuffer->Unmap(0, nullptr);
            dm.vbMapped = nullptr;
        }
    }
    impl_->deformedMeshes.clear();
}

void DX12Renderer::ClearGameHud() {
    impl_->gameHudCmds.clear();
}

void DX12Renderer::AddGameHudCmd(const HudDrawCmd& cmd) {
    if (impl_->gameHudCmds.size() < 2048) {
        impl_->gameHudCmds.push_back(cmd);
    }
}

void DX12Renderer::Shutdown() { impl_->ReleaseAll(); }
bool DX12Renderer::IsInitialized() const { return impl_->initialized; }
const RenderStats& DX12Renderer::Stats() const { return impl_->stats; }

} // namespace Pi
#else
namespace Pi {
struct DX12Renderer::Impl {
    RenderStats stats = [] {
        RenderStats s{};
        s.backendName = "DirectX 12";
        s.adapterName = "Unavailable (non-Windows host)";
        s.featureLevel = "Windows required";
        return s;
    }();
};
DX12Renderer::DX12Renderer() : impl_(std::make_unique<Impl>()) {}
DX12Renderer::~DX12Renderer() = default;
void DX12Renderer::SetShaderCacheDir(const std::string&) {}
std::string DX12Renderer::GetShaderCacheDirPath() { return {}; }
void DX12Renderer::SetShaderCacheAppName(const std::string&) {}
bool DX12Renderer::HasAllCachedShaders() { return false; }
bool DX12Renderer::Initialize(void*, uint32_t, uint32_t, std::string& outError, const InitProgressCallback&) {
    outError = "DirectX 12 is only available on Windows.";
    return false;
}
bool DX12Renderer::InitializeDeviceAndPipelines(std::string& outError, const InitProgressCallback&) {
    outError = "DirectX 12 is only available on Windows.";
    return false;
}
bool DX12Renderer::AttachSwapChainAndFinalize(void*, uint32_t, uint32_t, std::string& outError) {
    outError = "DirectX 12 is only available on Windows.";
    return false;
}
bool DX12Renderer::RenderLoadingScreen(const std::string&, const std::string&, float, float, const LoadingScreenStyle&) { return false; }
void DX12Renderer::PreloadSceneAssets(const Scene&, const AssetProgressCallback&) {}
void DX12Renderer::SetAsyncAssetStreaming(bool) {}
bool DX12Renderer::IsAsyncAssetStreaming() const { return false; }
void DX12Renderer::GetAssetStreamingStatus(uint32_t& p, uint32_t& c, uint32_t& t) const { p = c = t = 0; }
void DX12Renderer::FlushAsyncAssets(const Scene&) {}
void DX12Renderer::Resize(uint32_t, uint32_t) {}
bool DX12Renderer::RenderFrame(const Scene&, const Camera&, uint32_t, const RenderOptions&) { return false; }
void DX12Renderer::RequestScreenshot(const std::string&) {}
bool DX12Renderer::CaptureFrameRgba(const Scene&, const Camera&, uint32_t, const RenderOptions&, ImageRGBA&) { return false; }
void DX12Renderer::SetCameraPathPreview(const std::vector<std::array<float, 3>>&, const std::vector<std::array<float, 3>>&) {}
bool DX12Renderer::SetMsaaSamples(uint32_t) { return false; }
uint32_t DX12Renderer::GetMsaaSamples() const { return 1; }
uint32_t DX12Renderer::GetMaxSupportedMsaaSamples() const { return 1; }
bool DX12Renderer::SetDlssMode(DlssMode) { return false; }
DlssMode DX12Renderer::GetDlssMode() const { return DlssMode::Off; }
bool DX12Renderer::IsDlssSupported() const { return false; }
void DX12Renderer::EmitParticle(const ParticleDesc&) {}
void DX12Renderer::TriggerParciBurst(const Entity&, uint32_t) {}
uint32_t DX12Renderer::ParciActiveCount() const { return 0; }
void DX12Renderer::ClearParticles() {}
void DX12Renderer::SetRainIntensity(float) {}
float DX12Renderer::GetRainIntensity() const { return 0.0f; }
void DX12Renderer::SetPostEffects(float, float, float) {}
void DX12Renderer::SetTechniqueEnabled(uint32_t, bool) {}
bool DX12Renderer::IsTechniqueEnabled(uint32_t) const { return false; }
void DX12Renderer::SetGrassEnabled(bool) {}
void DX12Renderer::SetGrassMask(const std::string&, float) {}
void DX12Renderer::SetGrassHeightmap(const std::string&, float, float, float) {}
void DX12Renderer::InvalidateTexture(const std::string&) {}
void DX12Renderer::InvalidateMesh(const std::string&) {}
void DX12Renderer::SetDebugNavPath(const std::vector<std::array<float, 3>>&) {}
void DX12Renderer::SetAiDebugState(const std::vector<std::pair<uint32_t, uint32_t>>&, const std::vector<std::array<float, 4>>&) {}
void DX12Renderer::StampGrass(float, float, float, float, float) {}
void DX12Renderer::SetMirrorView(bool, const std::array<float, 3>&, const std::array<float, 3>&, float, float, float, float, const std::vector<std::string>&) {}
bool DX12Renderer::DeformEntityMesh(uint32_t, const std::string&, const std::array<float, 3>&, const std::array<float, 3>&, float, float) { return false; }
void DX12Renderer::ResetEntityDeform(uint32_t) {}
void DX12Renderer::ClearAllDeforms() {}
void DX12Renderer::ClearGameHud() {}
void DX12Renderer::AddGameHudCmd(const HudDrawCmd&) {}
void DX12Renderer::Shutdown() {}
bool DX12Renderer::IsInitialized() const { return false; }
const RenderStats& DX12Renderer::Stats() const { return impl_->stats; }
} // namespace Pi
#endif
