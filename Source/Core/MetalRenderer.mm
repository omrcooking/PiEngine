#ifdef __APPLE__

#include "Core/MetalRenderer.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Logger.hpp"
#include "Core/Mesh.hpp"
#include "Core/ModelLoader.hpp"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace Pi {

struct MetalRenderer::Impl {
    bool initialized = false;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> cmdQueue = nil;
    CAMetalLayer* layer = nil;
    id<MTLRenderPipelineState> skyPipe = nil;
    id<MTLRenderPipelineState> pbrPipe = nil;
    id<MTLRenderPipelineState> linePipe = nil;
    id<MTLDepthStencilState> dsDefault = nil;
    id<MTLDepthStencilState> dsNoDepth = nil;
    id<MTLSamplerState> sampler = nil;
    id<MTLTexture> depthTex = nil;
    id<MTLTexture> whiteTex = nil;
    uint32_t width = 0, height = 0;
    std::string pendingScreenshot;
    RenderStats stats{};
};

MetalRenderer::MetalRenderer() : impl_(std::make_unique<Impl>()) {}
MetalRenderer::~MetalRenderer() { Shutdown(); }

bool MetalRenderer::Initialize(void* nativeViewOrLayer, uint32_t width, uint32_t height, std::string& outError, const InitProgressCallback&) {
    Shutdown();
    impl_->device = MTLCreateSystemDefaultDevice();
    if (!impl_->device) {
        outError = "MTLCreateSystemDefaultDevice returned nil.";
        return false;
    }
    impl_->cmdQueue = [impl_->device newCommandQueue];
    impl_->layer = (__bridge CAMetalLayer*)nativeViewOrLayer;
    if (!impl_->layer) {
        outError = "MetalRenderer requires a valid CAMetalLayer pointer.";
        return false;
    }
    impl_->layer.device = impl_->device;
    impl_->layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    impl_->layer.framebufferOnly = NO;
    impl_->width = std::max(width, 4u);
    impl_->height = std::max(height, 4u);
    impl_->layer.drawableSize = CGSizeMake(impl_->width, impl_->height);

    impl_->stats.backendName = "Metal";
    impl_->stats.adapterName = [[impl_->device name] UTF8String];
    impl_->stats.dedicatedVramMB = static_cast<uint32_t>([impl_->device recommendedMaxWorkingSetSize] / (1024ull * 1024ull));
    impl_->stats.featureLevel = "Metal 3";
    impl_->stats.msaaSamples = 1;
    impl_->initialized = true;
    return true;
}

void MetalRenderer::Resize(uint32_t width, uint32_t height) {
    if (!impl_->initialized || !impl_->layer) return;
    impl_->width = std::max(width, 4u);
    impl_->height = std::max(height, 4u);
    impl_->layer.drawableSize = CGSizeMake(impl_->width, impl_->height);
}

bool MetalRenderer::RenderFrame(const Scene& scene, const Camera&, uint32_t, const RenderOptions&) {
    if (!impl_->initialized || !impl_->layer || !impl_->cmdQueue) return false;
    id<CAMetalDrawable> drawable = [impl_->layer nextDrawable];
    if (!drawable) return false;
    MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
    rpd.colorAttachments[0].texture = drawable.texture;
    rpd.colorAttachments[0].loadAction = MTLLoadActionClear;
    rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
    const auto& bg = scene.Lighting().backgroundColor;
    rpd.colorAttachments[0].clearColor = MTLClearColorMake(bg[0], bg[1], bg[2], 1.0);
    id<MTLCommandBuffer> cb = [impl_->cmdQueue commandBuffer];
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rpd];
    [enc endEncoding];
    [cb presentDrawable:drawable];
    [cb commit];
    return true;
}

void MetalRenderer::RequestScreenshot(const std::string& pngPath) { impl_->pendingScreenshot = pngPath; }
bool MetalRenderer::CaptureFrameRgba(const Scene&, const Camera&, uint32_t, const RenderOptions&, ImageRGBA&) { return false; }
void MetalRenderer::InvalidateTexture(const std::string&) {}
void MetalRenderer::InvalidateMesh(const std::string&) {}
void MetalRenderer::Shutdown() { impl_->initialized = false; impl_->device = nil; impl_->cmdQueue = nil; impl_->layer = nil; }
bool MetalRenderer::IsInitialized() const { return impl_->initialized; }
const RenderStats& MetalRenderer::Stats() const { return impl_->stats; }

} // namespace Pi

#endif
