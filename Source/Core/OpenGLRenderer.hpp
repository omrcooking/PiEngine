#pragma once

#include "Core/IRenderer.hpp"

#include <memory>

namespace Pi {

class OpenGLRenderer : public IRenderer {
public:
    OpenGLRenderer();
    ~OpenGLRenderer() override;

    OpenGLRenderer(const OpenGLRenderer&) = delete;
    OpenGLRenderer& operator=(const OpenGLRenderer&) = delete;

    GraphicsBackend Backend() const override { return GraphicsBackend::OpenGL; }

    bool Initialize(
        void* nativeHwnd,
        uint32_t width,
        uint32_t height,
        std::string& outError,
        const InitProgressCallback& progressCb = {}) override;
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
    void InvalidateTexture(const std::string& texturePath) override;
    void InvalidateMesh(const std::string& meshPath) override;
    void Shutdown() override;

    bool IsInitialized() const override;
    const RenderStats& Stats() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
