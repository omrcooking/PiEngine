#pragma once

#include <cstdint>
#include <vector>

namespace Pi {

// Phase 2: Real GPU texture compression backed by etcpak (ETC2) and bc7enc (BC7).
class TextureCompressToolkit {
public:
    // Compresses an RGBA8 image (width & height must be multiples of 4) into ETC2 RGB blocks (8 bytes per 4x4 block).
    static bool CompressEtc2Rgb(
        const uint8_t* rgba,
        uint32_t width,
        uint32_t height,
        std::vector<uint8_t>& outBlocks);

    // Compresses an RGBA8 image (width & height must be multiples of 4) into BC7 blocks (16 bytes per 4x4 block).
    static bool CompressBc7(
        const uint8_t* rgba,
        uint32_t width,
        uint32_t height,
        std::vector<uint8_t>& outBlocks);

    // Compresses an RGBA8 image (width & height must be multiples of 4) into ASTC 4x4 LDR blocks (16 bytes per 4x4 block).
    static bool CompressAstc4x4(
        const uint8_t* rgba,
        uint32_t width,
        uint32_t height,
        std::vector<uint8_t>& outBlocks);
};

} // namespace Pi
