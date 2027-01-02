#include "Core/TextureCompressToolkit.hpp"

#include "astcenc.h"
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

bool TextureCompressToolkit::CompressAstc4x4(
    const uint8_t* rgba,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& outBlocks) {
    outBlocks.clear();
    if (!rgba || width == 0 || height == 0 || (width % 4) != 0 || (height % 4) != 0) {
        return false;
    }

    astcenc_config config{};
    if (astcenc_config_init(ASTCENC_PRF_LDR, 4, 4, 1, ASTCENC_PRE_FASTEST, 0, &config) != ASTCENC_SUCCESS) {
        return false;
    }

    astcenc_context* ctx = nullptr;
    if (astcenc_context_alloc(&config, 1, &ctx, nullptr) != ASTCENC_SUCCESS || !ctx) {
        return false;
    }

    void* slice = const_cast<uint8_t*>(rgba);
    astcenc_image image{};
    image.dim_x = width;
    image.dim_y = height;
    image.dim_z = 1;
    image.data_type = ASTCENC_TYPE_U8;
    image.data = &slice;

    const astcenc_swizzle swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    const size_t blocksX = width / 4;
    const size_t blocksY = height / 4;
    outBlocks.resize(blocksX * blocksY * 16u);

    const astcenc_error rc = astcenc_compress_image(ctx, &image, &swizzle, outBlocks.data(), outBlocks.size(), 0);
    astcenc_context_free(ctx);
    if (rc != ASTCENC_SUCCESS) {
        outBlocks.clear();
        return false;
    }
    return true;
}

} // namespace Pi
