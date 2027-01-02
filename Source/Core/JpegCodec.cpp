#include "Core/JpegCodec.hpp"

#if PI_HAS_TURBOJPEG
#include "turbojpeg.h"
#endif

#include <cstring>

namespace Pi {

bool JpegCodec::EncodeRgba(
    const uint8_t* rgba,
    int width,
    int height,
    int quality,
    std::vector<uint8_t>& outJpeg) {
    outJpeg.clear();
#if PI_HAS_TURBOJPEG
    if (!rgba || width <= 0 || height <= 0) return false;

    tjhandle handle = tjInitCompress();
    if (!handle) return false;

    unsigned char* jpegBuf = nullptr;
    unsigned long jpegSize = 0;
    const int rc = tjCompress2(
        handle,
        rgba,
        width,
        0,
        height,
        TJPF_RGBA,
        &jpegBuf,
        &jpegSize,
        TJSAMP_420,
        quality,
        TJFLAG_FASTDCT);

    if (rc == 0 && jpegBuf && jpegSize > 0) {
        outJpeg.assign(jpegBuf, jpegBuf + jpegSize);
    }
    if (jpegBuf) tjFree(jpegBuf);
    tjDestroy(handle);
    return rc == 0 && !outJpeg.empty();
#else
    (void)rgba; (void)width; (void)height; (void)quality;
    return false;
#endif
}

bool JpegCodec::DecodeToRgba(
    const uint8_t* jpegData,
    size_t jpegSize,
    int& outWidth,
    int& outHeight,
    std::vector<uint8_t>& outRgba) {
    outWidth = 0;
    outHeight = 0;
    outRgba.clear();
#if PI_HAS_TURBOJPEG
    if (!jpegData || jpegSize == 0) return false;

    tjhandle handle = tjInitDecompress();
    if (!handle) return false;

    int subsamp = 0, colorspace = 0;
    if (tjDecompressHeader3(
            handle,
            jpegData,
            static_cast<unsigned long>(jpegSize),
            &outWidth,
            &outHeight,
            &subsamp,
            &colorspace) != 0 ||
        outWidth <= 0 || outHeight <= 0) {
        tjDestroy(handle);
        return false;
    }

    outRgba.resize(static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 4u);
    const int rc = tjDecompress2(
        handle,
        jpegData,
        static_cast<unsigned long>(jpegSize),
        outRgba.data(),
        outWidth,
        0,
        outHeight,
        TJPF_RGBA,
        TJFLAG_FASTDCT);

    tjDestroy(handle);
    if (rc != 0) {
        outRgba.clear();
        return false;
    }
    return true;
#else
    (void)jpegData; (void)jpegSize;
    return false;
#endif
}

} // namespace Pi
