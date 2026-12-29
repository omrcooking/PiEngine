#include "Core/DX12Renderer.hpp"
#include "Core/DX11Renderer.hpp"
#include "Core/IRenderer.hpp"
#include "Core/MetalRenderer.hpp"
#include "Core/OpenGLRenderer.hpp"
#include "Core/VulkanRenderer.hpp"

#include <algorithm>
#include <cctype>

namespace Pi {

GraphicsBackend ParseGraphicsBackend(const std::string& text, GraphicsBackend fallback) {
    std::string s = text;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (s == "dx12" || s == "d3d12" || s == "directx12" || s == "directx 12") return GraphicsBackend::DX12;
    if (s == "dx11" || s == "d3d11" || s == "directx11" || s == "directx 11") return GraphicsBackend::DX11;
    if (s == "vk" || s == "vulkan") return GraphicsBackend::Vulkan;
    if (s == "gl" || s == "opengl" || s == "ogl") return GraphicsBackend::OpenGL;
    if (s == "mtl" || s == "metal") return GraphicsBackend::Metal;
    return fallback;
}

bool IsGraphicsBackendAvailableOnHost(GraphicsBackend b) {
    switch (b) {
    case GraphicsBackend::DX12:
    case GraphicsBackend::DX11:
    case GraphicsBackend::OpenGL:
#ifdef _WIN32
        return true;
#else
        return false;
#endif
    case GraphicsBackend::Vulkan:
#ifdef PI_HAS_VULKAN
        return true;
#else
        return false;
#endif
    case GraphicsBackend::Metal:
#ifdef __APPLE__
        return true;
#else
        return false;
#endif
    default:
        return false;
    }
}

std::unique_ptr<IRenderer> CreateRenderer(GraphicsBackend backend, std::string& outError) {
    outError.clear();
    switch (backend) {
    case GraphicsBackend::DX12:
        return std::make_unique<DX12Renderer>();
    case GraphicsBackend::DX11:
        return std::make_unique<DX11Renderer>();
    case GraphicsBackend::Vulkan:
#ifdef PI_HAS_VULKAN
        return std::make_unique<VulkanRenderer>();
#else
        outError = "Vulkan SDK was not present at compile time (PI_HAS_VULKAN is disabled).";
        return nullptr;
#endif
    case GraphicsBackend::OpenGL:
        return std::make_unique<OpenGLRenderer>();
    case GraphicsBackend::Metal:
        return std::make_unique<MetalRenderer>();
    default:
        outError = "Unknown graphics backend requested.";
        return nullptr;
    }
}

} // namespace Pi
