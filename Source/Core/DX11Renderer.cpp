#include "Core/DX11Renderer.hpp"
#ifdef _WIN32
#include "Core/ImageIO.hpp"
#include "Core/Logger.hpp"
#include "Core/Mesh.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/Spline.hpp"

#include <DirectXMath.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef LoadImage
#undef LoadImage
#endif

namespace Pi {

namespace {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kShadowMapSize = 2048;
constexpr uint32_t kMaxLocalLights = 8;
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

std::string WideToUtf8(const wchar_t* ws) {
    if (!ws || !ws[0]) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::string HrToHex(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

const char* kDX11SkyShader = R"(
cbuffer FrameCB : register(b0) {
    row_major float4x4 uViewProj;
    row_major float4x4 uInvViewProj;
    row_major float4x4 uLightViewProj;
    float4 uCamPosTime;      // xyz=camPos, w=time
    float4 uSunDirInt;       // xyz=toSun, w=intensity
    float4 uSunColorAmb;     // xyz=sunColor, w=ambient
    float4 uBgFog;           // xyz=bgColor, w=fogDensity
    float4 uCloudParams;     // x=coverage, y=density, z=windSpeed, w=exposure
    float4 uLightCount;      // x=numLocalLights
    float4 uLightPosRange[8];
    float4 uLightColInt[8];
};

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 p = float2((vid == 2) ? 3.0 : -1.0, (vid == 1) ? 3.0 : -1.0);
    o.pos = float4(p, 1.0, 1.0);
    o.uv = p;
    return o;
}

float hash21(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float noise2(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + float2(1, 0));
    float c = hash21(i + float2(0, 1));
    float d = hash21(i + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float fbm(float2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * noise2(p);
        p *= 2.03;
        a *= 0.5;
    }
    return v;
}

float3 ACES(float3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float4 PSMain(VSOut i) : SV_TARGET {
    float4 farClip = mul(float4(i.uv, 1.0, 1.0), uInvViewProj);
    float3 dir = normalize(farClip.xyz / max(farClip.w, 1e-5) - uCamPosTime.xyz);
    float3 sunDir = normalize(uSunDirInt.xyz);
    float elev = clamp(sunDir.y, -0.3, 1.0);
    float dayT = smoothstep(-0.15, 0.25, elev);
    float h = saturate(dir.y * 1.15);

    float3 zenith = lerp(float3(0.015, 0.025, 0.06), float3(0.14, 0.34, 0.72), dayT);
    float3 horizon = lerp(float3(0.04, 0.05, 0.09), lerp(float3(0.95, 0.52, 0.28), float3(0.62, 0.78, 0.96), smoothstep(0.05, 0.45, elev)), dayT);
    float3 sky = lerp(horizon, zenith, pow(h, 0.55));
    if (dir.y < 0.0) {
        sky = lerp(horizon * 0.65, float3(0.08, 0.10, 0.13), saturate(-dir.y * 3.0));
    }

    float mu = max(dot(dir, sunDir), 0.0);
    sky += uSunColorAmb.rgb * pow(mu, 18.0) * 0.28 * dayT;
    sky += uSunColorAmb.rgb * smoothstep(0.9990, 0.9997, mu) * 5.0 * dayT;

    if (dir.y > 0.02 && uCloudParams.x > 0.01) {
        float2 uv = dir.xz / (dir.y + 0.16) * 1.35 + float2(uCamPosTime.w * uCloudParams.z * 0.0025, uCamPosTime.w * 0.004);
        float n = fbm(uv);
        float c = smoothstep(1.0 - uCloudParams.x * 0.9, 1.0 - uCloudParams.x * 0.2 + 0.25, n);
        float3 cCol = lerp(float3(0.28, 0.32, 0.40), float3(1.0, 0.98, 0.95), 0.45 + 0.55 * dayT) + uSunColorAmb.rgb * pow(mu, 6.0) * 0.35;
        sky = lerp(sky, cCol, c * saturate(uCloudParams.y) * smoothstep(0.02, 0.18, dir.y));
    }

    float3 mapped = pow(ACES(sky * max(uCloudParams.w, 0.1)), 1.0 / 2.2);
    return float4(mapped, 1.0);
}
)";

const char* kDX11ShadowShader = R"(
cbuffer FrameCB : register(b0) {
    row_major float4x4 uViewProj;
    row_major float4x4 uInvViewProj;
    row_major float4x4 uLightViewProj;
};
cbuffer ObjCB : register(b1) {
    row_major float4x4 uModel;
    row_major float4x4 uNormalMat;
};
struct VSIn {
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float2 uv  : TEXCOORD0;
};
float4 VSMain(VSIn v) : SV_POSITION {
    float4 w = mul(float4(v.pos, 1.0), uModel);
    return mul(w, uLightViewProj);
}
)";

const char* kDX11PbrShader = R"(
cbuffer FrameCB : register(b0) {
    row_major float4x4 uViewProj;
    row_major float4x4 uInvViewProj;
    row_major float4x4 uLightViewProj;
    float4 uCamPosTime;
    float4 uSunDirInt;
    float4 uSunColorAmb;
    float4 uBgFog;
    float4 uCloudParams;
    float4 uLightCount;
    float4 uLightPosRange[8];
    float4 uLightColInt[8];
};

cbuffer ObjCB : register(b1) {
    row_major float4x4 uModel;
    row_major float4x4 uNormalMat;
    float4 uBaseColorRough;   // rgb=baseColor, a=roughness
    float4 uMetalFlags;       // x=metallic, y=hasTex, z=hasNormal, w=emissiveInt
    float4 uEmissive;         // rgb=emissiveColor, w=selected
};

Texture2D uAlbedoTex : register(t0);
Texture2D<float> uShadowMap : register(t1);
SamplerState uLinearSamp : register(s0);
SamplerComparisonState uShadowSamp : register(s1);

struct VSIn {
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float2 uv  : TEXCOORD0;
};

struct VSOut {
    float4 pos     : SV_POSITION;
    float3 wPos    : TEXCOORD0;
    float3 wNrm    : TEXCOORD1;
    float2 uv      : TEXCOORD2;
    float4 sPos    : TEXCOORD3;
};

VSOut VSMain(VSIn v) {
    VSOut o;
    float4 wp = mul(float4(v.pos, 1.0), uModel);
    o.wPos = wp.xyz;
    o.wNrm = normalize(mul(float4(v.nrm, 0.0), uNormalMat).xyz);
    o.uv = v.uv;
    o.sPos = mul(wp, uLightViewProj);
    o.pos = mul(wp, uViewProj);
    return o;
}

static const float PI = 3.14159265;

float DistributionGGX(float3 N, float3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float ndh = max(dot(N, H), 0.0);
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-5);
}

float GeometrySchlickGGX(float ndv, float r) {
    float k = (r + 1.0) * (r + 1.0) / 8.0;
    return ndv / max(ndv * (1.0 - k) + k, 1e-5);
}

float3 FresnelSchlick(float cosT, float3 F0) {
    return F0 + (1.0 - F0) * pow(saturate(1.0 - cosT), 5.0);
}

float3 EvalLight(float3 N, float3 V, float3 L, float3 rad, float3 albedo, float rough, float metal, float3 F0) {
    float ndl = max(dot(N, L), 0.0);
    if (ndl <= 0.0) return 0.0;
    float3 H = normalize(V + L);
    float D = DistributionGGX(N, H, rough);
    float G = GeometrySchlickGGX(max(dot(N, V), 0.0), rough) * GeometrySchlickGGX(ndl, rough);
    float3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
    float3 spec = (D * G * F) / max(4.0 * max(dot(N, V), 0.0) * ndl, 1e-4);
    float3 kD = (1.0 - F) * (1.0 - metal);
    return (kD * albedo / PI + spec) * rad * ndl;
}

float SampleShadow(float4 sPos, float ndl) {
    float3 p = sPos.xyz / max(sPos.w, 1e-5);
    float2 uv = float2(p.x * 0.5 + 0.5, -p.y * 0.5 + 0.5);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || p.z < 0.0 || p.z > 1.0) return 1.0;
    float bias = max(0.0022 * (1.0 - ndl), 0.0007);
    float sum = 0.0;
    float texel = 1.0 / 2048.0;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            sum += uShadowMap.SampleCmpLevelZero(uShadowSamp, uv + float2(x, y) * texel, p.z - bias);
        }
    }
    return sum / 9.0;
}

float3 ACES(float3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float4 PSMain(VSOut i) : SV_TARGET {
    float3 albedo = pow(max(uBaseColorRough.rgb, 0.0), 2.2);
    if (uMetalFlags.y > 0.5) {
        float3 texCol = uAlbedoTex.Sample(uLinearSamp, i.uv).rgb;
        albedo *= pow(max(texCol, 0.0), 2.2);
    }

    float rough = clamp(uBaseColorRough.a, 0.05, 1.0);
    float metal = clamp(uMetalFlags.x, 0.0, 1.0);
    float3 N = normalize(i.wNrm);
    float3 V = normalize(uCamPosTime.xyz - i.wPos);
    float3 L = normalize(uSunDirInt.xyz);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);

    float shadow = SampleShadow(i.sPos, max(dot(N, L), 0.0));
    float3 color = EvalLight(N, V, L, uSunColorAmb.rgb * uSunDirInt.w, albedo, rough, metal, F0) * shadow;

    int count = (int)uLightCount.x;
    for (int li = 0; li < count; ++li) {
        float3 toL = uLightPosRange[li].xyz - i.wPos;
        float dist = length(toL);
        float rng = max(uLightPosRange[li].w, 0.1);
        if (dist < rng) {
            float att = pow(saturate(1.0 - dist / rng), 2.0) / max(dist * dist * 0.25 + 1.0, 1.0);
            color += EvalLight(N, V, toL / max(dist, 1e-4), uLightColInt[li].rgb * uLightColInt[li].w * att, albedo, rough, metal, F0);
        }
    }

    float3 hemi = lerp(float3(0.14, 0.15, 0.18), float3(0.45, 0.58, 0.78), N.y * 0.5 + 0.5);
    color += albedo * hemi * uSunColorAmb.w * (1.0 - metal * 0.65);
    // Physical sky-gradient specular IBL approximation for metallic/glossy surfaces
    float3 R = reflect(-V, N);
    float3 skySpec = lerp(float3(0.16, 0.17, 0.20), float3(0.48, 0.64, 0.88), saturate(R.y * 0.5 + 0.5));
    float sunSpec = pow(saturate(dot(R, L)), lerp(64.0, 4.0, rough)) * uSunDirInt.w * 0.35;
    float3 F_ibl = FresnelSchlick(max(dot(N, V), 0.0), F0);
    color += (skySpec * uSunColorAmb.w + uSunColorAmb.rgb * sunSpec) * F_ibl * (1.0 - rough * 0.85);
    color += uEmissive.rgb * uMetalFlags.w;

    float dCam = length(uCamPosTime.xyz - i.wPos);
    float fog = 1.0 - exp(-uBgFog.w * dCam * 0.28);
    color = lerp(color, pow(max(uBgFog.rgb, 0.0), 2.2), saturate(fog));

    if (uEmissive.w > 0.5) {
        float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
        color += float3(0.22, 0.52, 1.0) * rim * 0.6;
    }

    float3 mapped = pow(ACES(color * max(uCloudParams.w, 0.1)), 1.0 / 2.2);
    return float4(mapped, 1.0);
}
)";

const char* kDX11LineShader = R"(
cbuffer FrameCB : register(b0) {
    row_major float4x4 uViewProj;
};
struct VSIn {
    float3 pos : POSITION;
    float3 col : COLOR0;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 col : COLOR0;
};
VSOut VSMain(VSIn v) {
    VSOut o;
    o.pos = mul(float4(v.pos, 1.0), uViewProj);
    o.col = v.col;
    return o;
}
float4 PSMain(VSOut i) : SV_TARGET {
    return float4(i.col, 1.0);
}
)";

struct alignas(16) FrameCBData {
    DirectX::XMFLOAT4X4 viewProj{};
    DirectX::XMFLOAT4X4 invViewProj{};
    DirectX::XMFLOAT4X4 lightViewProj{};
    float camPosTime[4]{};
    float sunDirInt[4]{};
    float sunColorAmb[4]{};
    float bgFog[4]{};
    float cloudParams[4]{};
    float lightCount[4]{};
    float lightPosRange[kMaxLocalLights][4]{};
    float lightColInt[kMaxLocalLights][4]{};
};

struct alignas(16) ObjCBData {
    DirectX::XMFLOAT4X4 model{};
    DirectX::XMFLOAT4X4 normalMat{};
    float baseColorRough[4]{};
    float metalFlags[4]{};
    float emissive[4]{};
};

struct GpuMesh11 {
    ComPtr<ID3D11Buffer> vb;
    ComPtr<ID3D11Buffer> ib;
    uint32_t indexCount = 0;
    std::array<float, 3> bmin{-0.5f, -0.5f, -0.5f};
    std::array<float, 3> bmax{0.5f, 0.5f, 0.5f};
};

struct GpuTex11 {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> srv;
};

DirectX::XMMATRIX BuildEntityWorld(const TransformComponent& t) {
    const auto S = DirectX::XMMatrixScaling(t.scale[0], t.scale[1], t.scale[2]);
    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
        t.rotationDeg[0] * kDegToRad, t.rotationDeg[1] * kDegToRad, t.rotationDeg[2] * kDegToRad);
    const auto T = DirectX::XMMatrixTranslation(t.position[0], t.position[1], t.position[2]);
    return S * R * T;
}

bool CompileHlsl(const char* src, const char* entry, const char* target, ComPtr<ID3DBlob>& outBlob, std::string& outErr) {
    ComPtr<ID3DBlob> errBlob;
    UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL2;
    const HRESULT hr = D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, flags, 0, &outBlob, &errBlob);
    if (FAILED(hr)) {
        outErr = errBlob ? std::string(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize())
                         : ("D3DCompile failed: " + HrToHex(hr));
        return false;
    }
    return true;
}

void AppendLineBox(std::vector<LineVertex>& out, const std::array<float, 3>& mn, const std::array<float, 3>& mx, const std::array<float, 3>& col) {
    const auto add = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
        out.push_back({{x0, y0, z0}, col});
        out.push_back({{x1, y1, z1}, col});
    };
    add(mn[0], mn[1], mn[2], mx[0], mn[1], mn[2]);
    add(mx[0], mn[1], mn[2], mx[0], mn[1], mx[2]);
    add(mx[0], mn[1], mx[2], mn[0], mn[1], mx[2]);
    add(mn[0], mn[1], mx[2], mn[0], mn[1], mn[2]);
    add(mn[0], mx[1], mn[2], mx[0], mx[1], mn[2]);
    add(mx[0], mx[1], mn[2], mx[0], mx[1], mx[2]);
    add(mx[0], mx[1], mx[2], mn[0], mx[1], mx[2]);
    add(mn[0], mx[1], mx[2], mn[0], mx[1], mn[2]);
    add(mn[0], mn[1], mn[2], mn[0], mx[1], mn[2]);
    add(mx[0], mn[1], mn[2], mx[0], mx[1], mn[2]);
    add(mx[0], mn[1], mx[2], mx[0], mx[1], mx[2]);
    add(mn[0], mn[1], mx[2], mn[0], mx[1], mx[2]);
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

} // namespace

struct DX11Renderer::Impl {
    bool initialized = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t msaaSamples = 4;
    uint32_t maxMsaaSamples = 1;
    uint32_t msaaQuality = 0;
    std::string pendingScreenshot;
    ImageRGBA* pendingCapture = nullptr;
    bool lastCaptureOk = false;
    RenderStats stats{};

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID3D11Texture2D> backBuffer;
    ComPtr<ID3D11RenderTargetView> backBufferRtv;
    ComPtr<ID3D11Texture2D> msaaColorTex;
    ComPtr<ID3D11RenderTargetView> msaaRtv;
    ComPtr<ID3D11Texture2D> depthTex;
    ComPtr<ID3D11DepthStencilView> depthDsv;

    ComPtr<ID3D11Texture2D> shadowTex;
    ComPtr<ID3D11DepthStencilView> shadowDsv;
    ComPtr<ID3D11ShaderResourceView> shadowSrv;

    ComPtr<ID3D11Buffer> frameCb;
    ComPtr<ID3D11Buffer> objCb;
    ComPtr<ID3D11Buffer> lineVb;
    uint32_t lineVbCap = 0;

    ComPtr<ID3D11VertexShader> skyVs, shadowVs, pbrVs, lineVs;
    ComPtr<ID3D11PixelShader> skyPs, pbrPs, linePs;
    ComPtr<ID3D11InputLayout> pbrLayout, lineLayout;

    ComPtr<ID3D11RasterizerState> rsSolid, rsShadow, rsLine;
    ComPtr<ID3D11DepthStencilState> dsDefault, dsNoDepth, dsReadOnly;
    ComPtr<ID3D11SamplerState> sampLinear, sampShadow;
    ComPtr<ID3D11ShaderResourceView> whiteSrv;

    std::unordered_map<int, GpuMesh11> primMeshes;
    std::unordered_map<std::string, GpuMesh11> customMeshes;
    std::unordered_set<std::string> failedMeshes;
    std::unordered_map<std::string, GpuTex11> textures;
    std::unordered_set<std::string> failedTextures;

    std::vector<std::array<float, 3>> camPreviewCurve;
    std::vector<std::array<float, 3>> camPreviewKeys;
    std::vector<LineVertex> baseGridLines;

    std::chrono::steady_clock::time_point startTime{};
    std::chrono::steady_clock::time_point lastFrameTime{};
    bool hasLastFrame = false;

    bool CreateSizeTargets(uint32_t w, uint32_t h) {
        backBufferRtv.Reset();
        backBuffer.Reset();
        msaaRtv.Reset();
        msaaColorTex.Reset();
        depthDsv.Reset();
        depthTex.Reset();

        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) return false;
        if (FAILED(device->CreateRenderTargetView(backBuffer.Get(), nullptr, &backBufferRtv))) return false;

        UINT quality = 0;
        uint32_t samples = msaaSamples;
        while (samples > 1) {
            if (SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, samples, &quality)) && quality > 0) {
                break;
            }
            samples /= 2;
        }
        msaaSamples = samples;
        msaaQuality = (samples > 1) ? (quality - 1) : 0;

        if (samples > 1) {
            D3D11_TEXTURE2D_DESC cd{};
            cd.Width = w;
            cd.Height = h;
            cd.MipLevels = 1;
            cd.ArraySize = 1;
            cd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            cd.SampleDesc = {samples, msaaQuality};
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.BindFlags = D3D11_BIND_RENDER_TARGET;
            if (FAILED(device->CreateTexture2D(&cd, nullptr, &msaaColorTex))) return false;
            if (FAILED(device->CreateRenderTargetView(msaaColorTex.Get(), nullptr, &msaaRtv))) return false;
        }

        D3D11_TEXTURE2D_DESC dd{};
        dd.Width = w;
        dd.Height = h;
        dd.MipLevels = 1;
        dd.ArraySize = 1;
        dd.Format = DXGI_FORMAT_D32_FLOAT;
        dd.SampleDesc = {samples, msaaQuality};
        dd.Usage = D3D11_USAGE_DEFAULT;
        dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(device->CreateTexture2D(&dd, nullptr, &depthTex))) return false;
        if (FAILED(device->CreateDepthStencilView(depthTex.Get(), nullptr, &depthDsv))) return false;

        width = w;
        height = h;
        stats.viewportWidth = w;
        stats.viewportHeight = h;
        stats.renderWidth = w;
        stats.renderHeight = h;
        stats.msaaSamples = msaaSamples;
        return true;
    }

    bool UploadMesh(const MeshData& md, GpuMesh11& out) {
        if (md.vertices.empty() || md.indices.empty()) return false;
        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(md.vertices.size() * sizeof(MeshVertex));
        vbd.Usage = D3D11_USAGE_IMMUTABLE;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vsd{md.vertices.data(), 0, 0};
        if (FAILED(device->CreateBuffer(&vbd, &vsd, &out.vb))) return false;

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(md.indices.size() * sizeof(uint32_t));
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA isd{md.indices.data(), 0, 0};
        if (FAILED(device->CreateBuffer(&ibd, &isd, &out.ib))) return false;

        out.indexCount = static_cast<uint32_t>(md.indices.size());
        out.bmin = md.boundsMin;
        out.bmax = md.boundsMax;
        return true;
    }

    const GpuMesh11* ResolveMesh(const Entity& e) {
        if (e.primitive == PrimitiveType::CustomMesh) {
            if (e.meshPath.empty()) return nullptr;
            if (auto it = customMeshes.find(e.meshPath); it != customMeshes.end()) return &it->second;
            if (failedMeshes.count(e.meshPath)) return nullptr;
            std::string err;
            auto md = ModelLoader::LoadCached(e.meshPath, err);
            GpuMesh11 gm;
            if (!md || !UploadMesh(*md, gm)) {
                failedMeshes.insert(e.meshPath);
                return nullptr;
            }
            auto [it, _] = customMeshes.emplace(e.meshPath, std::move(gm));
            stats.loadedCustomMeshes = static_cast<uint32_t>(customMeshes.size());
            return &it->second;
        }
        const int key = static_cast<int>(e.primitive);
        if (auto it = primMeshes.find(key); it != primMeshes.end()) return &it->second;
        return nullptr;
    }

    ID3D11ShaderResourceView* ResolveTexture(const std::string& path, bool& outHasTex) {
        outHasTex = false;
        if (path.empty()) return whiteSrv.Get();
        if (auto it = textures.find(path); it != textures.end()) {
            outHasTex = true;
            return it->second.srv.Get();
        }
        if (failedTextures.count(path)) return whiteSrv.Get();
        ImageRGBA img;
        std::string err;
        if (!ImageIO::LoadImage(path, img, err) || img.width == 0 || img.height == 0) {
            failedTextures.insert(path);
            return whiteSrv.Get();
        }
        const auto mips = ImageIO::BuildMipChain(img.pixels.data(), img.width, img.height, 4);
        const UINT mipCount = static_cast<UINT>(std::max<size_t>(1, mips.size()));
        D3D11_TEXTURE2D_DESC td{};
        td.Width = img.width;
        td.Height = img.height;
        td.MipLevels = mipCount;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc = {1, 0};
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<D3D11_SUBRESOURCE_DATA> subData(mipCount);
        for (UINT m = 0; m < mipCount; ++m) {
            subData[m].pSysMem = mips[m].pixels.data();
            subData[m].SysMemPitch = mips[m].width * 4u;
            subData[m].SysMemSlicePitch = 0;
        }
        GpuTex11 gt;
        if (FAILED(device->CreateTexture2D(&td, subData.data(), &gt.tex)) ||
            FAILED(device->CreateShaderResourceView(gt.tex.Get(), nullptr, &gt.srv))) {
            failedTextures.insert(path);
            return whiteSrv.Get();
        }
        auto [it, _] = textures.emplace(path, std::move(gt));
        stats.loadedTextures = static_cast<uint32_t>(textures.size());
        outHasTex = true;
        return it->second.srv.Get();
    }

    void DrawLines(const std::vector<LineVertex>& lines) {
        if (lines.empty()) return;
        const uint32_t needed = static_cast<uint32_t>(lines.size());
        if (needed > lineVbCap) {
            lineVb.Reset();
            lineVbCap = std::max(needed * 2u, 4096u);
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = lineVbCap * static_cast<UINT>(sizeof(LineVertex));
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            if (FAILED(device->CreateBuffer(&bd, nullptr, &lineVb))) return;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(lineVb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        std::memcpy(mapped.pData, lines.data(), lines.size() * sizeof(LineVertex));
        ctx->Unmap(lineVb.Get(), 0);

        UINT stride = sizeof(LineVertex), offset = 0;
        ctx->IASetInputLayout(lineLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        ctx->IASetVertexBuffers(0, 1, lineVb.GetAddressOf(), &stride, &offset);
        ctx->VSSetShader(lineVs.Get(), nullptr, 0);
        ctx->PSSetShader(linePs.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, frameCb.GetAddressOf());
        ctx->RSSetState(rsLine.Get());
        ctx->OMSetDepthStencilState(dsReadOnly.Get(), 0);
        ctx->Draw(needed, 0);
    }

    bool ReadbackBackbuffer(ImageRGBA& outImg) {
        if (!backBuffer) return false;
        D3D11_TEXTURE2D_DESC desc{};
        backBuffer->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        desc.SampleDesc = {1, 0};

        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) return false;
        ctx->CopyResource(staging.Get(), backBuffer.Get());

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;

        outImg.width = desc.Width;
        outImg.height = desc.Height;
        outImg.pixels.resize(static_cast<size_t>(desc.Width) * desc.Height * 4u);
        const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
        for (uint32_t y = 0; y < desc.Height; ++y) {
            std::memcpy(
                outImg.pixels.data() + static_cast<size_t>(y) * desc.Width * 4u,
                src + static_cast<size_t>(y) * mapped.RowPitch,
                static_cast<size_t>(desc.Width) * 4u);
        }
        ctx->Unmap(staging.Get(), 0);
        return true;
    }
};

DX11Renderer::DX11Renderer() : impl_(std::make_unique<Impl>()) {}
DX11Renderer::~DX11Renderer() { Shutdown(); }

bool DX11Renderer::Initialize(
    void* nativeHwnd, uint32_t width, uint32_t height, std::string& outError,
    const InitProgressCallback& progressCb) {
    Shutdown();
    HWND hwnd = static_cast<HWND>(nativeHwnd);
    if (!hwnd) {
        outError = "DX11Renderer: null HWND.";
        return false;
    }
    if (progressCb) progressCb(0.1f, "Creating DirectX 11 device...");

    D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL chosen = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION,
        &impl_->device, &chosen, &impl_->ctx);
    if (FAILED(hr)) {
        outError = "D3D11CreateDevice failed: " + HrToHex(hr);
        return false;
    }

    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (SUCCEEDED(impl_->device.As(&dxgiDev)) && SUCCEEDED(dxgiDev->GetAdapter(&adapter))) {
        DXGI_ADAPTER_DESC ad{};
        if (SUCCEEDED(adapter->GetDesc(&ad))) {
            impl_->stats.adapterName = WideToUtf8(ad.Description);
            impl_->stats.dedicatedVramMB = static_cast<uint32_t>(ad.DedicatedVideoMemory / (1024ull * 1024ull));
        }
        adapter->GetParent(IID_PPV_ARGS(&factory));
    }
    if (!factory) {
        outError = "Failed to obtain IDXGIFactory2 for DX11 swap chain.";
        return false;
    }
    impl_->stats.backendName = "DirectX 11";
    impl_->stats.featureLevel = (chosen == D3D_FEATURE_LEVEL_11_1) ? "11.1" : "11.0";

    // Probe max supported MSAA samples
    impl_->maxMsaaSamples = 1;
    for (uint32_t s : {2u, 4u, 8u, 16u}) {
        UINT q = 0;
        if (SUCCEEDED(impl_->device->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, s, &q)) && q > 0) {
            impl_->maxMsaaSamples = s;
        }
    }
    impl_->msaaSamples = std::min(impl_->msaaSamples, impl_->maxMsaaSamples);

    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = std::max(width, 4u);
    scd.Height = std::max(height, 4u);
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc = {1, 0};
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    hr = factory->CreateSwapChainForHwnd(impl_->device.Get(), hwnd, &scd, nullptr, nullptr, &impl_->swapChain);
    if (FAILED(hr)) {
        outError = "DX11 CreateSwapChainForHwnd failed: " + HrToHex(hr);
        return false;
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    if (!impl_->CreateSizeTargets(scd.Width, scd.Height)) {
        outError = "Failed to create DX11 render targets.";
        return false;
    }

    if (progressCb) progressCb(0.45f, "Compiling DirectX 11 HLSL shaders...");
    ComPtr<ID3DBlob> skyVsB, skyPsB, shVsB, pbrVsB, pbrPsB, lineVsB, linePsB;
    if (!CompileHlsl(kDX11SkyShader, "VSMain", "vs_5_0", skyVsB, outError) ||
        !CompileHlsl(kDX11SkyShader, "PSMain", "ps_5_0", skyPsB, outError) ||
        !CompileHlsl(kDX11ShadowShader, "VSMain", "vs_5_0", shVsB, outError) ||
        !CompileHlsl(kDX11PbrShader, "VSMain", "vs_5_0", pbrVsB, outError) ||
        !CompileHlsl(kDX11PbrShader, "PSMain", "ps_5_0", pbrPsB, outError) ||
        !CompileHlsl(kDX11LineShader, "VSMain", "vs_5_0", lineVsB, outError) ||
        !CompileHlsl(kDX11LineShader, "PSMain", "ps_5_0", linePsB, outError)) {
        return false;
    }

    if (FAILED(impl_->device->CreateVertexShader(skyVsB->GetBufferPointer(), skyVsB->GetBufferSize(), nullptr, &impl_->skyVs)) ||
        FAILED(impl_->device->CreatePixelShader(skyPsB->GetBufferPointer(), skyPsB->GetBufferSize(), nullptr, &impl_->skyPs)) ||
        FAILED(impl_->device->CreateVertexShader(shVsB->GetBufferPointer(), shVsB->GetBufferSize(), nullptr, &impl_->shadowVs)) ||
        FAILED(impl_->device->CreateVertexShader(pbrVsB->GetBufferPointer(), pbrVsB->GetBufferSize(), nullptr, &impl_->pbrVs)) ||
        FAILED(impl_->device->CreatePixelShader(pbrPsB->GetBufferPointer(), pbrPsB->GetBufferSize(), nullptr, &impl_->pbrPs)) ||
        FAILED(impl_->device->CreateVertexShader(lineVsB->GetBufferPointer(), lineVsB->GetBufferSize(), nullptr, &impl_->lineVs)) ||
        FAILED(impl_->device->CreatePixelShader(linePsB->GetBufferPointer(), linePsB->GetBufferSize(), nullptr, &impl_->linePs))) {
        outError = "Failed to create DX11 shader objects.";
        return false;
    }

    D3D11_INPUT_ELEMENT_DESC pbrElems[]{
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    D3D11_INPUT_ELEMENT_DESC lineElems[]{
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(impl_->device->CreateInputLayout(pbrElems, 3, pbrVsB->GetBufferPointer(), pbrVsB->GetBufferSize(), &impl_->pbrLayout)) ||
        FAILED(impl_->device->CreateInputLayout(lineElems, 2, lineVsB->GetBufferPointer(), lineVsB->GetBufferSize(), &impl_->lineLayout))) {
        outError = "Failed to create DX11 input layouts.";
        return false;
    }

    // Constant buffers
    D3D11_BUFFER_DESC cbd{};
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    cbd.ByteWidth = static_cast<UINT>(sizeof(FrameCBData));
    impl_->device->CreateBuffer(&cbd, nullptr, &impl_->frameCb);
    cbd.ByteWidth = static_cast<UINT>(sizeof(ObjCBData));
    impl_->device->CreateBuffer(&cbd, nullptr, &impl_->objCb);

    // Shadow map 2048x2048
    D3D11_TEXTURE2D_DESC smd{};
    smd.Width = kShadowMapSize;
    smd.Height = kShadowMapSize;
    smd.MipLevels = 1;
    smd.ArraySize = 1;
    smd.Format = DXGI_FORMAT_R32_TYPELESS;
    smd.SampleDesc = {1, 0};
    smd.Usage = D3D11_USAGE_DEFAULT;
    smd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(impl_->device->CreateTexture2D(&smd, nullptr, &impl_->shadowTex))) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
        dsvd.Format = DXGI_FORMAT_D32_FLOAT;
        dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        impl_->device->CreateDepthStencilView(impl_->shadowTex.Get(), &dsvd, &impl_->shadowDsv);
        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_R32_FLOAT;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvd.Texture2D.MipLevels = 1;
        impl_->device->CreateShaderResourceView(impl_->shadowTex.Get(), &srvd, &impl_->shadowSrv);
    }

    // States
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_BACK;
    rd.FrontCounterClockwise = FALSE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    impl_->device->CreateRasterizerState(&rd, &impl_->rsSolid);
    rd.DepthBias = 1200;
    rd.SlopeScaledDepthBias = 1.6f;
    impl_->device->CreateRasterizerState(&rd, &impl_->rsShadow);
    rd.DepthBias = 0;
    rd.SlopeScaledDepthBias = 0.0f;
    rd.CullMode = D3D11_CULL_NONE;
    impl_->device->CreateRasterizerState(&rd, &impl_->rsLine);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    impl_->device->CreateDepthStencilState(&dsd, &impl_->dsDefault);
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    impl_->device->CreateDepthStencilState(&dsd, &impl_->dsReadOnly);
    dsd.DepthEnable = FALSE;
    impl_->device->CreateDepthStencilState(&dsd, &impl_->dsNoDepth);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 8;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    impl_->device->CreateSamplerState(&sd, &impl_->sampLinear);
    D3D11_SAMPLER_DESC ssd{};
    ssd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    ssd.AddressU = ssd.AddressV = ssd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    ssd.BorderColor[0] = ssd.BorderColor[1] = ssd.BorderColor[2] = ssd.BorderColor[3] = 1.0f;
    ssd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    impl_->device->CreateSamplerState(&ssd, &impl_->sampShadow);

    // 1x1 white fallback texture
    const uint32_t whitePx = 0xFFFFFFFFu;
    D3D11_TEXTURE2D_DESC wtd{};
    wtd.Width = 1; wtd.Height = 1; wtd.MipLevels = 1; wtd.ArraySize = 1;
    wtd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    wtd.SampleDesc = {1, 0};
    wtd.Usage = D3D11_USAGE_IMMUTABLE;
    wtd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA wsd{&whitePx, 4, 0};
    ComPtr<ID3D11Texture2D> wtex;
    if (SUCCEEDED(impl_->device->CreateTexture2D(&wtd, &wsd, &wtex))) {
        impl_->device->CreateShaderResourceView(wtex.Get(), nullptr, &impl_->whiteSrv);
    }

    // Upload built-in primitive meshes
    for (PrimitiveType pt : {PrimitiveType::Cube, PrimitiveType::Sphere, PrimitiveType::Pyramid,
                             PrimitiveType::Plane, PrimitiveType::Cylinder, PrimitiveType::Capsule}) {
        GpuMesh11 gm;
        if (impl_->UploadMesh(MeshGenerator::CreatePrimitive(pt), gm)) {
            impl_->primMeshes.emplace(static_cast<int>(pt), std::move(gm));
        }
    }
    impl_->baseGridLines = MeshGenerator::CreateWorldGrid(24, 1.0f);

    impl_->startTime = std::chrono::steady_clock::now();
    impl_->initialized = true;
    Logger::Instance().Info("DX11 renderer initialized: " + impl_->stats.adapterName +
                            " (" + std::to_string(impl_->stats.dedicatedVramMB) + " MB VRAM, FL " +
                            impl_->stats.featureLevel + ", " + std::to_string(impl_->msaaSamples) + "x MSAA)");
    if (progressCb) progressCb(1.0f, "DirectX 11 ready.");
    return true;
}

void DX11Renderer::Resize(uint32_t width, uint32_t height) {
    if (!impl_->initialized || !impl_->swapChain) return;
    width = std::max(width, 4u);
    height = std::max(height, 4u);
    if (width == impl_->width && height == impl_->height) return;
    impl_->ctx->OMSetRenderTargets(0, nullptr, nullptr);
    impl_->backBufferRtv.Reset();
    impl_->backBuffer.Reset();
    impl_->msaaRtv.Reset();
    impl_->msaaColorTex.Reset();
    impl_->depthDsv.Reset();
    impl_->depthTex.Reset();
    if (SUCCEEDED(impl_->swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
        impl_->CreateSizeTargets(width, height);
    }
}

bool DX11Renderer::RenderFrame(
    const Scene& scene, const Camera& camera, uint32_t selectedEntityId, const RenderOptions& options) {
    if (!impl_->initialized || !impl_->swapChain) return false;

    const auto now = std::chrono::steady_clock::now();
    if (impl_->hasLastFrame) {
        const float ms = std::chrono::duration<float, std::milli>(now - impl_->lastFrameTime).count();
        impl_->stats.frameTimeMs = ms;
        impl_->stats.fps = (ms > 0.01f) ? (1000.0f / ms) : 0.0f;
    }
    impl_->lastFrameTime = now;
    impl_->hasLastFrame = true;
    const float tSec = std::chrono::duration<float>(now - impl_->startTime).count();

    const LightingSettings& l = scene.Lighting();
    const float az = l.sunAzimuthDeg * kDegToRad;
    const float el = l.sunElevationDeg * kDegToRad;
    const float cosEl = std::cos(el);
    const DirectX::XMVECTOR sunDirV = DirectX::XMVector3Normalize(
        DirectX::XMVectorSet(std::sin(az) * cosEl, std::sin(el), std::cos(az) * cosEl, 0.0f));
    DirectX::XMFLOAT3 sunDir{};
    DirectX::XMStoreFloat3(&sunDir, sunDirV);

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

    const auto shadowUp = (std::fabs(sunDir.y) > 0.99f)
        ? DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f)
        : DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    const auto lightEye = DirectX::XMVectorSet(sunDir.x * 65.0f, sunDir.y * 65.0f, sunDir.z * 65.0f, 1.0f);
    const auto lightView = DirectX::XMMatrixLookAtLH(
        lightEye, DirectX::XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f), shadowUp);
    const auto lightProj = DirectX::XMMatrixOrthographicLH(68.0f, 68.0f, 1.0f, 160.0f);
    const auto lightVp = lightView * lightProj;

    FrameCBData fcb{};
    DirectX::XMStoreFloat4x4(&fcb.viewProj, vp);
    DirectX::XMStoreFloat4x4(&fcb.invViewProj, invVp);
    DirectX::XMStoreFloat4x4(&fcb.lightViewProj, lightVp);
    fcb.camPosTime[0] = camPos[0]; fcb.camPosTime[1] = camPos[1]; fcb.camPosTime[2] = camPos[2]; fcb.camPosTime[3] = tSec;
    fcb.sunDirInt[0] = sunDir.x; fcb.sunDirInt[1] = sunDir.y; fcb.sunDirInt[2] = sunDir.z; fcb.sunDirInt[3] = l.sunIntensity;
    fcb.sunColorAmb[0] = l.sunColor[0]; fcb.sunColorAmb[1] = l.sunColor[1]; fcb.sunColorAmb[2] = l.sunColor[2]; fcb.sunColorAmb[3] = l.ambientIntensity;
    fcb.bgFog[0] = l.backgroundColor[0]; fcb.bgFog[1] = l.backgroundColor[1]; fcb.bgFog[2] = l.backgroundColor[2]; fcb.bgFog[3] = l.fogDensity;
    fcb.cloudParams[0] = l.cloudCoverage; fcb.cloudParams[1] = l.cloudDensity; fcb.cloudParams[2] = l.cloudWindSpeed; fcb.cloudParams[3] = l.exposure;

    uint32_t localLightCount = 0;
    for (const Entity& e : scene.Entities()) {
        if (!e.visible || !e.light.enabled || localLightCount >= kMaxLocalLights) continue;
        if (e.light.type == LightType::Directional) continue;
        const auto wt = scene.ComputeWorldTransform(e.id);
        fcb.lightPosRange[localLightCount][0] = wt.position[0];
        fcb.lightPosRange[localLightCount][1] = wt.position[1];
        fcb.lightPosRange[localLightCount][2] = wt.position[2];
        fcb.lightPosRange[localLightCount][3] = std::max(0.5f, e.light.range);
        fcb.lightColInt[localLightCount][0] = e.light.color[0];
        fcb.lightColInt[localLightCount][1] = e.light.color[1];
        fcb.lightColInt[localLightCount][2] = e.light.color[2];
        fcb.lightColInt[localLightCount][3] = e.light.intensity;
        ++localLightCount;
    }
    fcb.lightCount[0] = static_cast<float>(localLightCount);

    D3D11_MAPPED_SUBRESOURCE fMap{};
    if (SUCCEEDED(impl_->ctx->Map(impl_->frameCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &fMap))) {
        std::memcpy(fMap.pData, &fcb, sizeof(fcb));
        impl_->ctx->Unmap(impl_->frameCb.Get(), 0);
    }

    auto updateObj = [&](const ObjCBData& ocb) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(impl_->ctx->Map(impl_->objCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, &ocb, sizeof(ocb));
            impl_->ctx->Unmap(impl_->objCb.Get(), 0);
        }
    };

    ID3D11ShaderResourceView* nullSrv = nullptr;
    impl_->ctx->PSSetShaderResources(1, 1, &nullSrv);

    // 1. Shadow depth pass
    if (impl_->shadowDsv) {
        impl_->ctx->OMSetRenderTargets(0, nullptr, impl_->shadowDsv.Get());
        impl_->ctx->ClearDepthStencilView(impl_->shadowDsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        D3D11_VIEWPORT svp{0.0f, 0.0f, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize), 0.0f, 1.0f};
        impl_->ctx->RSSetViewports(1, &svp);
        impl_->ctx->RSSetState(impl_->rsShadow.Get());
        impl_->ctx->OMSetDepthStencilState(impl_->dsDefault.Get(), 0);
        impl_->ctx->IASetInputLayout(impl_->pbrLayout.Get());
        impl_->ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        impl_->ctx->VSSetShader(impl_->shadowVs.Get(), nullptr, 0);
        impl_->ctx->PSSetShader(nullptr, nullptr, 0);
        impl_->ctx->VSSetConstantBuffers(0, 1, impl_->frameCb.GetAddressOf());
        impl_->ctx->VSSetConstantBuffers(1, 1, impl_->objCb.GetAddressOf());

        for (const Entity& e : scene.Entities()) {
            if (!e.visible || !scene.IsWorldVisible(e.id) || e.primitive == PrimitiveType::Empty) continue;
            const GpuMesh11* gm = impl_->ResolveMesh(e);
            if (!gm) continue;
            const auto world = BuildEntityWorld(scene.ComputeWorldTransform(e.id));
            ObjCBData ocb{};
            DirectX::XMStoreFloat4x4(&ocb.model, world);
            updateObj(ocb);
            UINT stride = sizeof(MeshVertex), offset = 0;
            impl_->ctx->IASetVertexBuffers(0, 1, gm->vb.GetAddressOf(), &stride, &offset);
            impl_->ctx->IASetIndexBuffer(gm->ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            impl_->ctx->DrawIndexed(gm->indexCount, 0, 0);
        }
    }

    // 2. Main render target setup
    ID3D11RenderTargetView* targetRtv = (impl_->msaaRtv) ? impl_->msaaRtv.Get() : impl_->backBufferRtv.Get();
    if (!targetRtv || !impl_->depthDsv) return false;
    const float clearCol[4]{l.backgroundColor[0], l.backgroundColor[1], l.backgroundColor[2], 1.0f};
    impl_->ctx->OMSetRenderTargets(1, &targetRtv, impl_->depthDsv.Get());
    impl_->ctx->ClearRenderTargetView(targetRtv, clearCol);
    impl_->ctx->ClearDepthStencilView(impl_->depthDsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
    D3D11_VIEWPORT vpMain{0.0f, 0.0f, static_cast<float>(impl_->width), static_cast<float>(impl_->height), 0.0f, 1.0f};
    impl_->ctx->RSSetViewports(1, &vpMain);

    // 3. Sky pass
    impl_->ctx->IASetInputLayout(nullptr);
    impl_->ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    impl_->ctx->VSSetShader(impl_->skyVs.Get(), nullptr, 0);
    impl_->ctx->PSSetShader(impl_->skyPs.Get(), nullptr, 0);
    impl_->ctx->VSSetConstantBuffers(0, 1, impl_->frameCb.GetAddressOf());
    impl_->ctx->PSSetConstantBuffers(0, 1, impl_->frameCb.GetAddressOf());
    impl_->ctx->RSSetState(impl_->rsLine.Get());
    impl_->ctx->OMSetDepthStencilState(impl_->dsNoDepth.Get(), 0);
    impl_->ctx->Draw(3, 0);

    // 4. PBR 3D pass
    impl_->ctx->IASetInputLayout(impl_->pbrLayout.Get());
    impl_->ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    impl_->ctx->VSSetShader(impl_->pbrVs.Get(), nullptr, 0);
    impl_->ctx->PSSetShader(impl_->pbrPs.Get(), nullptr, 0);
    impl_->ctx->VSSetConstantBuffers(0, 1, impl_->frameCb.GetAddressOf());
    impl_->ctx->VSSetConstantBuffers(1, 1, impl_->objCb.GetAddressOf());
    impl_->ctx->PSSetConstantBuffers(0, 1, impl_->frameCb.GetAddressOf());
    impl_->ctx->PSSetConstantBuffers(1, 1, impl_->objCb.GetAddressOf());
    impl_->ctx->PSSetSamplers(0, 1, impl_->sampLinear.GetAddressOf());
    impl_->ctx->PSSetSamplers(1, 1, impl_->sampShadow.GetAddressOf());
    if (impl_->shadowSrv) impl_->ctx->PSSetShaderResources(1, 1, impl_->shadowSrv.GetAddressOf());
    impl_->ctx->RSSetState(impl_->rsSolid.Get());
    impl_->ctx->OMSetDepthStencilState(impl_->dsDefault.Get(), 0);

    uint32_t draws = 0;
    uint32_t tris = 0;
    uint32_t vis = 0;
    const Entity* selectedEnt = nullptr;
    const GpuMesh11* selectedMesh = nullptr;

    for (const Entity& e : scene.Entities()) {
        if (!e.visible || !scene.IsWorldVisible(e.id) || e.primitive == PrimitiveType::Empty) continue;
        const GpuMesh11* gm = impl_->ResolveMesh(e);
        if (!gm) continue;
        if (e.id == selectedEntityId) { selectedEnt = &e; selectedMesh = gm; }

        const auto world = BuildEntityWorld(scene.ComputeWorldTransform(e.id));
        DirectX::XMVECTOR det{};
        const auto invW = DirectX::XMMatrixInverse(&det, world);
        const auto normMat = (std::fabs(DirectX::XMVectorGetX(det)) > 1e-8f)
            ? DirectX::XMMatrixTranspose(invW) : DirectX::XMMatrixIdentity();

        bool hasTex = false;
        ID3D11ShaderResourceView* texSrv = impl_->ResolveTexture(e.material.texturePath, hasTex);
        impl_->ctx->PSSetShaderResources(0, 1, &texSrv);

        ObjCBData ocb{};
        DirectX::XMStoreFloat4x4(&ocb.model, world);
        DirectX::XMStoreFloat4x4(&ocb.normalMat, normMat);
        ocb.baseColorRough[0] = e.material.baseColor[0];
        ocb.baseColorRough[1] = e.material.baseColor[1];
        ocb.baseColorRough[2] = e.material.baseColor[2];
        ocb.baseColorRough[3] = e.material.roughness;
        ocb.metalFlags[0] = e.material.metallic;
        ocb.metalFlags[1] = hasTex ? 1.0f : 0.0f;
        ocb.metalFlags[2] = 0.0f;
        ocb.metalFlags[3] = e.material.emissiveIntensity;
        ocb.emissive[0] = e.material.emissiveColor[0];
        ocb.emissive[1] = e.material.emissiveColor[1];
        ocb.emissive[2] = e.material.emissiveColor[2];
        ocb.emissive[3] = (e.id == selectedEntityId && options.showSelectionBounds) ? 1.0f : 0.0f;
        updateObj(ocb);

        UINT stride = sizeof(MeshVertex), offset = 0;
        impl_->ctx->IASetVertexBuffers(0, 1, gm->vb.GetAddressOf(), &stride, &offset);
        impl_->ctx->IASetIndexBuffer(gm->ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        impl_->ctx->DrawIndexed(gm->indexCount, 0, 0);
        ++draws;
        tris += gm->indexCount / 3u;
        ++vis;
    }

    // 5. Line overlay pass (grid, selection wireframe, spline previews, transform gizmo)
    std::vector<LineVertex> lines;
    if (options.showGrid) {
        lines.insert(lines.end(), impl_->baseGridLines.begin(), impl_->baseGridLines.end());
    }
    if (selectedEnt && options.showSelectionBounds && selectedMesh) {
        const auto wt = scene.ComputeWorldTransform(selectedEnt->id);
        std::array<float, 3> mn{
            wt.position[0] + selectedMesh->bmin[0] * wt.scale[0],
            wt.position[1] + selectedMesh->bmin[1] * wt.scale[1],
            wt.position[2] + selectedMesh->bmin[2] * wt.scale[2]};
        std::array<float, 3> mx{
            wt.position[0] + selectedMesh->bmax[0] * wt.scale[0],
            wt.position[1] + selectedMesh->bmax[1] * wt.scale[1],
            wt.position[2] + selectedMesh->bmax[2] * wt.scale[2]};
        AppendLineBox(lines, mn, mx, {0.98f, 0.78f, 0.22f});
    }
    if (impl_->camPreviewCurve.size() >= 2) {
        for (size_t i = 0; i + 1 < impl_->camPreviewCurve.size(); ++i) {
            lines.push_back({impl_->camPreviewCurve[i], {0.22f, 0.65f, 1.0f}});
            lines.push_back({impl_->camPreviewCurve[i + 1], {0.22f, 0.65f, 1.0f}});
        }
    }
    if (selectedEnt && options.showTransformGizmo) {
        const auto wt = scene.ComputeWorldTransform(selectedEnt->id);
        AppendGizmoLines(lines, wt.position, 1.4f, options.highlightedAxis);
    }
    impl_->DrawLines(lines);

    if (impl_->msaaColorTex) {
        impl_->ctx->ResolveSubresource(impl_->backBuffer.Get(), 0, impl_->msaaColorTex.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    }

    if (!impl_->pendingScreenshot.empty() || impl_->pendingCapture) {
        ImageRGBA shot;
        std::string sErr;
        if (impl_->ReadbackBackbuffer(shot)) {
            if (!impl_->pendingScreenshot.empty()) {
                ImageIO::SavePng(impl_->pendingScreenshot, shot.width, shot.height, shot.pixels.data(), sErr);
            }
            if (impl_->pendingCapture) {
                *impl_->pendingCapture = std::move(shot);
                impl_->lastCaptureOk = true;
            }
        }
        impl_->pendingScreenshot.clear();
    }

    impl_->swapChain->Present(0, 0);
    impl_->stats.drawCalls = draws;
    impl_->stats.triangles = tris;
    impl_->stats.visibleEntities = vis;
    impl_->stats.culledEntities = 0;
    return true;
}

void DX11Renderer::RequestScreenshot(const std::string& pngPath) {
    impl_->pendingScreenshot = pngPath;
}

bool DX11Renderer::CaptureFrameRgba(
    const Scene& scene, const Camera& camera, uint32_t selectedEntityId, const RenderOptions& options, ImageRGBA& outImage) {
    impl_->pendingCapture = &outImage;
    impl_->lastCaptureOk = false;
    const bool ok = RenderFrame(scene, camera, selectedEntityId, options);
    impl_->pendingCapture = nullptr;
    return ok && impl_->lastCaptureOk;
}

void DX11Renderer::SetCameraPathPreview(
    const std::vector<std::array<float, 3>>& curvePoints,
    const std::vector<std::array<float, 3>>& keyframePoints) {
    impl_->camPreviewCurve = curvePoints;
    impl_->camPreviewKeys = keyframePoints;
}

bool DX11Renderer::SetMsaaSamples(uint32_t requestedSamples) {
    uint32_t clamped = std::clamp(requestedSamples, 1u, impl_->maxMsaaSamples);
    if (clamped == impl_->msaaSamples) return true;
    impl_->msaaSamples = clamped;
    if (impl_->initialized && impl_->swapChain) {
        impl_->CreateSizeTargets(impl_->width, impl_->height);
    }
    return true;
}

uint32_t DX11Renderer::GetMsaaSamples() const { return impl_->msaaSamples; }
uint32_t DX11Renderer::GetMaxSupportedMsaaSamples() const { return impl_->maxMsaaSamples; }

void DX11Renderer::InvalidateTexture(const std::string& texturePath) {
    impl_->textures.erase(texturePath);
    impl_->failedTextures.erase(texturePath);
    impl_->stats.loadedTextures = static_cast<uint32_t>(impl_->textures.size());
}

void DX11Renderer::InvalidateMesh(const std::string& meshPath) {
    impl_->customMeshes.erase(meshPath);
    impl_->failedMeshes.erase(meshPath);
    impl_->stats.loadedCustomMeshes = static_cast<uint32_t>(impl_->customMeshes.size());
}

void DX11Renderer::Shutdown() {
    if (!impl_) return;
    if (impl_->ctx) {
        impl_->ctx->ClearState();
        impl_->ctx->Flush();
    }
    impl_->textures.clear();
    impl_->failedTextures.clear();
    impl_->customMeshes.clear();
    impl_->failedMeshes.clear();
    impl_->primMeshes.clear();
    impl_->whiteSrv.Reset();
    impl_->sampShadow.Reset();
    impl_->sampLinear.Reset();
    impl_->dsNoDepth.Reset();
    impl_->dsReadOnly.Reset();
    impl_->dsDefault.Reset();
    impl_->rsLine.Reset();
    impl_->rsShadow.Reset();
    impl_->rsSolid.Reset();
    impl_->lineLayout.Reset();
    impl_->pbrLayout.Reset();
    impl_->linePs.Reset();
    impl_->pbrPs.Reset();
    impl_->skyPs.Reset();
    impl_->lineVs.Reset();
    impl_->pbrVs.Reset();
    impl_->shadowVs.Reset();
    impl_->skyVs.Reset();
    impl_->lineVb.Reset();
    impl_->lineVbCap = 0;
    impl_->objCb.Reset();
    impl_->frameCb.Reset();
    impl_->shadowSrv.Reset();
    impl_->shadowDsv.Reset();
    impl_->shadowTex.Reset();
    impl_->depthDsv.Reset();
    impl_->depthTex.Reset();
    impl_->msaaRtv.Reset();
    impl_->msaaColorTex.Reset();
    impl_->backBufferRtv.Reset();
    impl_->backBuffer.Reset();
    impl_->swapChain.Reset();
    impl_->ctx.Reset();
    impl_->device.Reset();
    impl_->initialized = false;
}

bool DX11Renderer::IsInitialized() const { return impl_->initialized; }
const RenderStats& DX11Renderer::Stats() const { return impl_->stats; }

} // namespace Pi
#else
namespace Pi {
struct DX11Renderer::Impl { RenderStats stats{"DirectX 11", "Unavailable (non-Windows host)", 0, "Windows required"}; };
DX11Renderer::DX11Renderer() : impl_(std::make_unique<Impl>()) {}
DX11Renderer::~DX11Renderer() = default;
bool DX11Renderer::Initialize(void*, uint32_t, uint32_t, std::string& outError, const InitProgressCallback&) {
    outError = "DirectX 11 is only available on Windows.";
    return false;
}
void DX11Renderer::Resize(uint32_t, uint32_t) {}
bool DX11Renderer::RenderFrame(const Scene&, const Camera&, uint32_t, const RenderOptions&) { return false; }
void DX11Renderer::RequestScreenshot(const std::string&) {}
bool DX11Renderer::CaptureFrameRgba(const Scene&, const Camera&, uint32_t, const RenderOptions&, ImageRGBA&) { return false; }
void DX11Renderer::SetCameraPathPreview(const std::vector<std::array<float, 3>>&, const std::vector<std::array<float, 3>>&) {}
bool DX11Renderer::SetMsaaSamples(uint32_t) { return false; }
uint32_t DX11Renderer::GetMsaaSamples() const { return 1; }
uint32_t DX11Renderer::GetMaxSupportedMsaaSamples() const { return 1; }
void DX11Renderer::InvalidateTexture(const std::string&) {}
void DX11Renderer::InvalidateMesh(const std::string&) {}
void DX11Renderer::Shutdown() {}
bool DX11Renderer::IsInitialized() const { return false; }
const RenderStats& DX11Renderer::Stats() const { return impl_->stats; }
} // namespace Pi
#endif
