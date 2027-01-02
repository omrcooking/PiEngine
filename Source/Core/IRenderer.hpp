#pragma once

#include "Core/Camera.hpp"
#include "Core/DLSSContext.hpp"
#include "Core/Scene.hpp"
#include "Core/TransformGizmo.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Pi {

struct ImageRGBA;

enum class GraphicsBackend : uint8_t {
    DX12   = 0,
    DX11   = 1,
    Vulkan = 2,
    OpenGL = 3,
    Metal  = 4
};

inline const char* GraphicsBackendName(GraphicsBackend b) {
    switch (b) {
    case GraphicsBackend::DX12:   return "DirectX 12";
    case GraphicsBackend::DX11:   return "DirectX 11";
    case GraphicsBackend::Vulkan: return "Vulkan";
    case GraphicsBackend::OpenGL: return "OpenGL";
    case GraphicsBackend::Metal:  return "Metal";
    default:                      return "DirectX 12";
    }
}

inline const char* GraphicsBackendShortTag(GraphicsBackend b) {
    switch (b) {
    case GraphicsBackend::DX12:   return "DX12";
    case GraphicsBackend::DX11:   return "DX11";
    case GraphicsBackend::Vulkan: return "VK";
    case GraphicsBackend::OpenGL: return "GL";
    case GraphicsBackend::Metal:  return "MTL";
    default:                      return "DX12";
    }
}

GraphicsBackend ParseGraphicsBackend(const std::string& text, GraphicsBackend fallback = GraphicsBackend::DX12);
bool IsGraphicsBackendAvailableOnHost(GraphicsBackend b);

struct RenderStats {
    std::string backendName;
    std::string adapterName;
    uint32_t dedicatedVramMB = 0;
    std::string featureLevel;
    uint32_t viewportWidth = 0;
    uint32_t viewportHeight = 0;
    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    float fps = 0.0f;
    float frameTimeMs = 0.0f;
    uint32_t drawCalls = 0;
    uint32_t triangles = 0;
    uint32_t loadedTextures = 0;
    uint32_t loadedCustomMeshes = 0;
    uint32_t visibleEntities = 0;
    uint32_t culledEntities = 0;
    uint32_t msaaSamples = 4;
    bool dlssSupported = false;
    DlssMode dlssMode = DlssMode::Off;
    std::string dlssStatus;
    bool dxrSupported = false;
    bool dxrActive = false;
    uint32_t dxrBlasCount = 0;
    uint32_t dxrTlasInstances = 0;
};

struct ParticleDesc {
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    std::array<float, 3> velocity{0.0f, 0.0f, 0.0f};
    std::array<float, 4> colorStart{1.0f, 0.6f, 0.2f, 1.0f};
    std::array<float, 4> colorEnd{0.3f, 0.3f, 0.35f, 0.0f};
    float sizeStart = 0.25f;
    float sizeEnd = 1.1f;
    float lifeSec = 0.6f;
    float gravity = 0.0f;
    float drag = 1.8f;
    bool additive = false;
};

enum class HudCmdKind : uint8_t {
    Rect = 0,
    Line = 1,
    Disc = 2,
    Arc  = 3,
    Text = 4
};

struct HudDrawCmd {
    HudCmdKind kind = HudCmdKind::Rect;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
    float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f; // skewX | startDeg,endDeg,thick | scale,align
    int segments = 24;
    std::string text;
};

enum class ViewportViewMode : uint8_t {
    Lit       = 0,
    Unlit     = 1,
    Wireframe = 2,
    Normals   = 3
};

struct RenderOptions {
    bool showGrid = true;
    bool showSelectionBounds = true;
    bool showHud = false;
    bool showAxisGizmo = true;
    bool showEditorIcons = true;
    bool showTransformGizmo = true;
    bool showPhysicsColliders = false;
    bool showAiDebug = false;
    bool frustumCulling = true;
    ViewportViewMode viewMode = ViewportViewMode::Lit;
    GizmoMode gizmoMode = GizmoMode::Translate;
    GizmoAxis highlightedAxis = GizmoAxis::None;
    int selectedSplinePointIndex = -1;
    std::string hudHeader;
    std::vector<std::string> hudLines;
};

struct LoadingScreenStyle {
    std::array<float, 3> bgColor{11.0f / 255.0f, 14.0f / 255.0f, 21.0f / 255.0f};
    std::array<float, 3> accentColor{57.0f / 255.0f, 117.0f / 255.0f, 214.0f / 255.0f};
    std::string bgImagePath;
};

class IRenderer {
public:
    using InitProgressCallback = std::function<void(float progress01, const std::string& status)>;
    using AssetProgressCallback = std::function<void(uint32_t done, uint32_t total, const std::string& assetName)>;

    virtual ~IRenderer() = default;

    virtual GraphicsBackend Backend() const = 0;

    virtual bool Initialize(
        void* nativeHwnd,
        uint32_t width,
        uint32_t height,
        std::string& outError,
        const InitProgressCallback& progressCb = {}) = 0;

    virtual bool InitializeDeviceAndPipelines(
        std::string& outError,
        const InitProgressCallback& progressCb = {}) {
        (void)progressCb;
        outError = "Split init not supported on this backend.";
        return false;
    }

    virtual bool AttachSwapChainAndFinalize(
        void* nativeHwnd,
        uint32_t width,
        uint32_t height,
        std::string& outError) {
        return Initialize(nativeHwnd, width, height, outError);
    }

    virtual bool RenderLoadingScreen(
        const std::string& title,
        const std::string& status,
        float progress01,
        float animTimeSec,
        const LoadingScreenStyle& style = {}) {
        (void)title; (void)status; (void)progress01; (void)animTimeSec; (void)style;
        return false;
    }

    virtual void PreloadSceneAssets(const Scene& scene, const AssetProgressCallback& progressCb = {}) {
        (void)scene; (void)progressCb;
    }
    virtual void SetAsyncAssetStreaming(bool enabled) { (void)enabled; }
    virtual bool IsAsyncAssetStreaming() const { return false; }
    virtual void GetAssetStreamingStatus(uint32_t& outPending, uint32_t& outCompleted, uint32_t& outTotal) const {
        outPending = 0; outCompleted = 0; outTotal = 0;
    }
    virtual void FlushAsyncAssets(const Scene& scene) { (void)scene; }

    virtual void Resize(uint32_t width, uint32_t height) = 0;
    virtual bool RenderFrame(
        const Scene& scene,
        const Camera& camera,
        uint32_t selectedEntityId,
        const RenderOptions& options) = 0;

    virtual void RequestScreenshot(const std::string& pngPath) = 0;
    virtual bool CaptureFrameRgba(
        const Scene& scene,
        const Camera& camera,
        uint32_t selectedEntityId,
        const RenderOptions& options,
        ImageRGBA& outImage) = 0;

    virtual void SetCameraPathPreview(
        const std::vector<std::array<float, 3>>& curvePoints,
        const std::vector<std::array<float, 3>>& keyframePoints) {
        (void)curvePoints; (void)keyframePoints;
    }

    virtual bool SetMsaaSamples(uint32_t requestedSamples) { (void)requestedSamples; return false; }
    virtual uint32_t GetMsaaSamples() const { return 1; }
    virtual uint32_t GetMaxSupportedMsaaSamples() const { return 1; }

    virtual bool SetDlssMode(DlssMode mode) { (void)mode; return false; }
    virtual DlssMode GetDlssMode() const { return DlssMode::Off; }
    virtual bool IsDlssSupported() const { return false; }

    virtual void EmitParticle(const ParticleDesc& desc) { (void)desc; }
    virtual void TriggerParciBurst(const Entity& entity, uint32_t count) { (void)entity; (void)count; }
    virtual uint32_t ParciActiveCount() const { return 0; }
    virtual void ClearParticles() {}

    virtual void SetRainIntensity(float amount) { (void)amount; }
    virtual float GetRainIntensity() const { return 0.0f; }

    virtual void SetPostEffects(float radialBlur, float chromaticAberration, float vignette = 0.25f) {
        (void)radialBlur; (void)chromaticAberration; (void)vignette;
    }
    virtual void SetTechniqueEnabled(uint32_t index, bool enabled) { (void)index; (void)enabled; }
    virtual bool IsTechniqueEnabled(uint32_t index) const { (void)index; return false; }

    virtual void SetGrassEnabled(bool enabled) { (void)enabled; }
    virtual void SetGrassMask(const std::string& texturePath, float halfExtent) { (void)texturePath; (void)halfExtent; }
    virtual void SetGrassHeightmap(const std::string& texturePath, float halfExtent, float minY, float maxY) {
        (void)texturePath; (void)halfExtent; (void)minY; (void)maxY;
    }
    virtual void StampGrass(float worldX, float worldZ, float radius, float dirX, float dirZ) {
        (void)worldX; (void)worldZ; (void)radius; (void)dirX; (void)dirZ;
    }

    virtual void InvalidateTexture(const std::string& texturePath) { (void)texturePath; }
    virtual void InvalidateMesh(const std::string& meshPath) { (void)meshPath; }
    virtual void SetDebugNavPath(const std::vector<std::array<float, 3>>& points) { (void)points; }
    virtual void SetAiDebugState(
        const std::vector<std::pair<uint32_t, uint32_t>>& perceivedPairs,
        const std::vector<std::array<float, 4>>& noiseRings) {
        (void)perceivedPairs; (void)noiseRings;
    }
    virtual void SetMirrorView(
        bool enabled,
        const std::array<float, 3>& eyePos,
        const std::array<float, 3>& targetPos,
        float rectX, float rectY, float rectW, float rectH,
        const std::vector<std::string>& excludeNames = {}) {
        (void)enabled; (void)eyePos; (void)targetPos; (void)rectX; (void)rectY; (void)rectW; (void)rectH; (void)excludeNames;
    }

    virtual bool DeformEntityMesh(
        uint32_t entityId,
        const std::string& meshPath,
        const std::array<float, 3>& localAt,
        const std::array<float, 3>& localDir,
        float radius,
        float depth) {
        (void)entityId; (void)meshPath; (void)localAt; (void)localDir; (void)radius; (void)depth;
        return false;
    }
    virtual void ResetEntityDeform(uint32_t entityId) { (void)entityId; }
    virtual void ClearAllDeforms() {}

    virtual void ClearGameHud() {}
    virtual void AddGameHudCmd(const HudDrawCmd& cmd) { (void)cmd; }

    virtual void Shutdown() = 0;
    virtual bool IsInitialized() const = 0;
    virtual const RenderStats& Stats() const = 0;
};

std::unique_ptr<IRenderer> CreateRenderer(GraphicsBackend backend, std::string& outError);

} // namespace Pi
