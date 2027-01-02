#include "Core/TextureCompressToolkit.hpp"

#include "bc7enc.h"
#include "ProcessRGB.hpp"

#include <cstring>
#include <mutex>

namespace Pi {

namespace {
std::once_flag gBc7InitFlag;
}

bool TextureCompressToolkit::CompressEtc2Rgb(
    const uint8_t* rgba,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& outBlocks) {
    outBlocks.clear();
    if (!rgba || width == 0 || height == 0 || (width % 4) != 0 || (height % 4) != 0) {
        return false;
    }

    const uint32_t blocksX = width / 4;
    const uint32_t blocksY = height / 4;
    const uint32_t totalBlocks = blocksX * blocksY;
    outBlocks.resize(static_cast<size_t>(totalBlocks) * 8u);

    const uint32_t* src32 = reinterpret_cast<const uint32_t*>(rgba);
    uint64_t* dst64 = reinterpret_cast<uint64_t*>(outBlocks.data());
    ::CompressEtc2Rgb(src32, dst64, totalBlocks, static_cast<size_t>(width), false);
    return true;
}

bool TextureCompressToolkit::CompressBc7(
    const uint8_t* rgba,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& outBlocks) {
    outBlocks.clear();
    if (!rgba || width == 0 || height == 0 || (width % 4) != 0 || (height % 4) != 0) {
        return false;
    }

    std::call_once(gBc7InitFlag, []() {
        bc7enc_compress_block_init();
    });

    bc7enc_compress_block_params params;
    bc7enc_compress_block_params_init(&params);

    const uint32_t blocksX = width / 4;
    const uint32_t blocksY = height / 4;
    outBlocks.resize(static_cast<size_t>(blocksX) * static_cast<size_t>(blocksY) * BC7ENC_BLOCK_SIZE);

    uint8_t blockPixels[16 * 4];
    for (uint32_t by = 0; by < blocksY; ++by) {
        for (uint32_t bx = 0; bx < blocksX; ++bx) {
            for (uint32_t y = 0; y < 4; ++y) {
                const size_t srcRow = (static_cast<size_t>(by * 4 + y) * width + bx * 4) * 4;
                std::memcpy(blockPixels + y * 16, rgba + srcRow, 16);
            }
            uint8_t* dst = outBlocks.data() + (static_cast<size_t>(by) * blocksX + bx) * BC7ENC_BLOCK_SIZE;
            bc7enc_compress_block(dst, blockPixels, &params);
        }
    }
    return true;
}

} // namespace Pi
