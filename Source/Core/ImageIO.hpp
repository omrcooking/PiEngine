#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#ifdef LoadImage
#undef LoadImage
#endif

namespace Pi {

struct ImageRGBA {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels; // tightly packed RGBA8 (width * height * 4 bytes)
};

class ImageIO {
public:
    static bool LoadPng(const std::string& filePath, ImageRGBA& outImage, std::string& outError);
    static bool LoadImage(const std::string& filePath, ImageRGBA& outImage, std::string& outError);
    static bool LoadImageFromMemory(
        const uint8_t* data,
        size_t size,
        const std::string& hintExt,
        ImageRGBA& outImage,
        std::string& outError);
    static bool SavePng(
        const std::string& filePath,
        uint32_t width,
        uint32_t height,
        const uint8_t* rgbaPixels,
        std::string& outError);
};

} // namespace Pi
