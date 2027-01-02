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

struct MipLevel {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels;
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
    static bool SaveJpeg(
        const std::string& filePath,
        uint32_t width,
        uint32_t height,
        const uint8_t* rgbaPixels,
        int quality,
        std::string& outError);
    // Saves PNG or JPEG (via libjpeg-turbo) based on the output file extension.
    static bool SaveAuto(
        const std::string& filePath,
        uint32_t width,
        uint32_t height,
        const uint8_t* rgbaPixels,
        std::string& outError,
        int jpegQuality = 92);
    // Builds a box-filtered mipmap chain (level 0 = copy of input, down to 1x1).
    static std::vector<MipLevel> BuildMipChain(
        const uint8_t* pixels,
        uint32_t width,
        uint32_t height,
        uint32_t bpp,
        uint32_t maxLevels = 12);
};

} // namespace Pi
