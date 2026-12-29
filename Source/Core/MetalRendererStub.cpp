#include "Core/MetalRenderer.hpp"

#ifndef __APPLE__

namespace Pi {

struct MetalRenderer::Impl {
    RenderStats stats{"Metal", "Unavailable (non-Apple host)", 0, "macOS / Apple Silicon required"};
};

MetalRenderer::MetalRenderer() : impl_(std::make_unique<Impl>()) {}
MetalRenderer::~MetalRenderer() = default;

bool MetalRenderer::Initialize(void*, uint32_t, uint32_t, std::string& outError, const InitProgressCallback&) {
    outError = "Apple Metal is only available on macOS / Apple Silicon and cannot execute on Windows.";
    return false;
}

void MetalRenderer::Resize(uint32_t, uint32_t) {}
bool MetalRenderer::RenderFrame(const Scene&, const Camera&, uint32_t, const RenderOptions&) { return false; }
void MetalRenderer::RequestScreenshot(const std::string&) {}
bool MetalRenderer::CaptureFrameRgba(const Scene&, const Camera&, uint32_t, const RenderOptions&, ImageRGBA&) { return false; }
void MetalRenderer::InvalidateTexture(const std::string&) {}
void MetalRenderer::InvalidateMesh(const std::string&) {}
void MetalRenderer::Shutdown() {}
bool MetalRenderer::IsInitialized() const { return false; }
const RenderStats& MetalRenderer::Stats() const { return impl_->stats; }

} // namespace Pi

#endif
