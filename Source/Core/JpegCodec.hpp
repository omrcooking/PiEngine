#pragma once

#include <cstdint>
#include <vector>

namespace Pi {

// Phase 4: Fast JPEG encode/decode backed by libjpeg-turbo 3.0.4 (TurboJPEG API).
class JpegCodec {
public:
    static bool EncodeRgba(
        const uint8_t* rgba,
        int width,
        int height,
        int quality,
        std::vector<uint8_t>& outJpeg);

    static bool DecodeToRgba(
        const uint8_t* jpegData,
        size_t jpegSize,
        int& outWidth,
        int& outHeight,
        std::vector<uint8_t>& outRgba);
};

} // namespace Pi
