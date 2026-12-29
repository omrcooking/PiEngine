#pragma once

#include "Core/IRenderer.hpp"

#include <memory>

namespace Pi {

class DX12Renderer : public IRenderer {
public:
    DX12Renderer();
    ~DX12Renderer() override;

    DX12Renderer(const DX12Renderer&) = delete;
    DX12Renderer& operator=(const DX12Renderer&) = delete;

    GraphicsBackend Backend() const override { return GraphicsBackend::DX12; }

    // Sets <project_root>\Compiled\ShaderCache\ for project-scoped DXBC shader caching.
    static void SetShaderCacheDir(const std::string& dirPath);
    static std::string GetShaderCacheDirPath();
    // Sets %LOCALAPPDATA%\<appName>\ShaderCache\ for standalone runtime DXBC caching (defaults to "PiEngine").
    static void SetShaderCacheAppName(const std::string& appName);
    // Returns true if every DX12 shader blob already exists in GetShaderCacheDir().
    static bool HasAllCachedShaders();

    bool Initialize(void* nativeHwnd, uint32_t width, uint32_t height, std::string& outError,
                    const InitProgressCallback& progressCb = {}) override;
    bool InitializeDeviceAndPipelines(std::string& outError,
                                      const InitProgressCallback& progressCb = {}) override;
    bool AttachSwapChainAndFinalize(void* nativeHwnd, uint32_t width, uint32_t height, std::string& outError) override;
    bool RenderLoadingScreen(const std::string& title, const std::string& status,
                             float progress01, float animTimeSec,
                             const LoadingScreenStyle& style = {}) override;
    void PreloadSceneAssets(const Scene& scene, const AssetProgressCallback& progressCb = {}) override;
    void SetAsyncAssetStreaming(bool enabled) override;
    bool IsAsyncAssetStreaming() const override;
    void GetAssetStreamingStatus(uint32_t& outPending, uint32_t& outCompleted, uint32_t& outTotal) const override;
    void FlushAsyncAssets(const Scene& scene) override;
    void Resize(uint32_t width, uint32_t height) override;
    bool RenderFrame(
        const Scene& scene,
        const Camera& camera,
        uint32_t selectedEntityId,
        const RenderOptions& options) override;
    void RequestScreenshot(const std::string& pngPath) override;
    bool CaptureFrameRgba(
        const Scene& scene,
        const Camera& camera,
        uint32_t selectedEntityId,
        const RenderOptions& options,
        ImageRGBA& outImage) override;
    void SetCameraPathPreview(
        const std::vector<std::array<float, 3>>& curvePoints,
        const std::vector<std::array<float, 3>>& keyframePoints) override;
    bool SetMsaaSamples(uint32_t requestedSamples) override;
    uint32_t GetMsaaSamples() const override;
    uint32_t GetMaxSupportedMsaaSamples() const override;
    bool SetDlssMode(DlssMode mode) override;
    DlssMode GetDlssMode() const override;
    bool IsDlssSupported() const override;
    void EmitParticle(const ParticleDesc& desc) override;
    void TriggerParciBurst(const Entity& entity, uint32_t count) override;
    uint32_t ParciActiveCount() const override;
    void ClearParticles() override;
    void SetRainIntensity(float amount) override;
    float GetRainIntensity() const override;
    void SetPostEffects(float radialBlur, float chromaticAberration, float vignette = 0.25f) override;
    void SetTechniqueEnabled(uint32_t index, bool enabled) override;
    bool IsTechniqueEnabled(uint32_t index) const override;
    void SetGrassEnabled(bool enabled) override;
    void SetGrassMask(const std::string& texturePath, float halfExtent) override;
    void SetGrassHeightmap(const std::string& texturePath, float halfExtent, float minY, float maxY) override;
    void InvalidateTexture(const std::string& texturePath) override;
    void InvalidateMesh(const std::string& meshPath) override;
    void SetDebugNavPath(const std::vector<std::array<float, 3>>& points) override;
    void SetAiDebugState(const std::vector<std::pair<uint32_t, uint32_t>>& perceivedPairs,
                         const std::vector<std::array<float, 4>>& noiseRings) override;
    void StampGrass(float worldX, float worldZ, float radius, float dirX, float dirZ) override;
    void SetMirrorView(bool enabled, const std::array<float, 3>& eyePos, const std::array<float, 3>& targetPos,
                       float rectX, float rectY, float rectW, float rectH,
                       const std::vector<std::string>& excludeNames = {}) override;
    bool DeformEntityMesh(uint32_t entityId, const std::string& meshPath,
                          const std::array<float, 3>& localAt, const std::array<float, 3>& localDir,
                          float radius, float depth) override;
    void ResetEntityDeform(uint32_t entityId) override;
    void ClearAllDeforms() override;
    void ClearGameHud() override;
    void AddGameHudCmd(const HudDrawCmd& cmd) override;
    void Shutdown() override;

    bool IsInitialized() const override;
    const RenderStats& Stats() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
