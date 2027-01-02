#include "Core/ImageIO.hpp"
#include "Core/JpegCodec.hpp"
#include "Core/PakVfs.hpp"

#include <png.h>

#include <algorithm>
#include <cctype>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#ifdef LoadImage
#undef LoadImage
#endif
#endif

namespace Pi {

namespace {

FILE* OpenFileUtf8(const std::string& path, const wchar_t* modeW, const char* modeA) {
#ifdef _WIN32
    const int needed = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()), nullptr, 0);
    if (needed <= 0) {
        return nullptr;
    }
    std::wstring wpath(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()), wpath.data(), needed);
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, wpath.c_str(), modeW) != 0) {
        return nullptr;
    }
    (void)modeA;
    return fp;
#else
    (void)modeW;
    return std::fopen(path.c_str(), modeA);
#endif
}

std::string ToLowerExt(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

struct PngMemCursor {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t offset = 0;
};

void ReadPngMemCallback(png_structp pngPtr, png_bytep outBytes, png_size_t byteCount) {
    auto* cur = static_cast<PngMemCursor*>(png_get_io_ptr(pngPtr));
    if (!cur || cur->offset + byteCount > cur->size) {
        png_error(pngPtr, "Unexpected EOF reading PNG from memory.");
        return;
    }
    std::memcpy(outBytes, cur->data + cur->offset, byteCount);
    cur->offset += byteCount;
}

// Keep setjmp in a POD-only helper frame so libpng longjmp never skips C++ destructors.
bool PngReadHeaderPod(
    png_structp pngPtr,
    png_infop infoPtr,
    PngMemCursor* cursor,
    png_uint_32* outWidth,
    png_uint_32* outHeight) {
    if (setjmp(png_jmpbuf(pngPtr))) {
        return false;
    }

    png_set_read_fn(pngPtr, cursor, ReadPngMemCallback);
    png_set_sig_bytes(pngPtr, 8);
    png_read_info(pngPtr, infoPtr);

    const png_uint_32 width = png_get_image_width(pngPtr, infoPtr);
    const png_uint_32 height = png_get_image_height(pngPtr, infoPtr);
    const png_byte colorType = png_get_color_type(pngPtr, infoPtr);
    const png_byte bitDepth = png_get_bit_depth(pngPtr, infoPtr);

    if (width == 0 || height == 0 || width > 16384 || height > 16384) {
        return false;
    }

    if (bitDepth == 16) {
        png_set_strip_16(pngPtr);
    }
    if (colorType == PNG_COLOR_TYPE_PALETTE) {
        png_set_palette_to_rgb(pngPtr);
    }
    if (colorType == PNG_COLOR_TYPE_GRAY && bitDepth < 8) {
        png_set_expand_gray_1_2_4_to_8(pngPtr);
    }
    if (png_get_valid(pngPtr, infoPtr, PNG_INFO_tRNS)) {
        png_set_tRNS_to_alpha(pngPtr);
    }
    if (colorType == PNG_COLOR_TYPE_RGB ||
        colorType == PNG_COLOR_TYPE_GRAY ||
        colorType == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(pngPtr, 0xFF, PNG_FILLER_AFTER);
    }
    if (colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(pngPtr);
    }

    png_read_update_info(pngPtr, infoPtr);
    *outWidth = width;
    *outHeight = height;
    return true;
}

bool PngReadImagePod(png_structp pngPtr, png_bytep* rowPointers) {
    if (setjmp(png_jmpbuf(pngPtr))) {
        return false;
    }
    png_read_image(pngPtr, rowPointers);
    png_read_end(pngPtr, nullptr);
    return true;
}

bool DecodePngMemory(const uint8_t* data, size_t size, const std::string& label, ImageRGBA& outImage, std::string& outError) {
    if (!data || size < 8 || png_sig_cmp(data, 0, 8) != 0) {
        outError = "Data is not a valid PNG: " + label;
        return false;
    }

    png_structp pngPtr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!pngPtr) {
        outError = "libpng failed to allocate read struct.";
        return false;
    }

    png_infop infoPtr = png_create_info_struct(pngPtr);
    if (!infoPtr) {
        png_destroy_read_struct(&pngPtr, nullptr, nullptr);
        outError = "libpng failed to allocate info struct.";
        return false;
    }

    PngMemCursor cursor{data, size, 8};
    png_uint_32 width = 0;
    png_uint_32 height = 0;
    if (!PngReadHeaderPod(pngPtr, infoPtr, &cursor, &width, &height)) {
        png_destroy_read_struct(&pngPtr, &infoPtr, nullptr);
        outError = "libpng error decoding PNG header: " + label;
        return false;
    }

    const size_t rowBytes = static_cast<size_t>(width) * 4u;
    std::vector<uint8_t> pixels(rowBytes * static_cast<size_t>(height));
    std::vector<png_bytep> rowPointers(height);
    for (png_uint_32 y = 0; y < height; ++y) {
        rowPointers[y] = pixels.data() + static_cast<size_t>(y) * rowBytes;
    }

    if (!PngReadImagePod(pngPtr, rowPointers.data())) {
        png_destroy_read_struct(&pngPtr, &infoPtr, nullptr);
        outError = "libpng error decoding PNG pixels: " + label;
        return false;
    }

    png_destroy_read_struct(&pngPtr, &infoPtr, nullptr);

    outImage.width = static_cast<uint32_t>(width);
    outImage.height = static_cast<uint32_t>(height);
    outImage.pixels = std::move(pixels);
    return true;
}

#ifdef _WIN32
bool DecodeWicMemory(const uint8_t* data, size_t size, ImageRGBA& outImage, std::string& outError) {
    if (!data || size == 0 || size > static_cast<size_t>(MAXDWORD)) {
        outError = "Invalid image memory buffer for WIC.";
        return false;
    }

    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrCo);
    if (FAILED(hrCo) && hrCo != RPC_E_CHANGED_MODE) {
        outError = "WIC CoInitializeEx failed.";
        return false;
    }

    struct ComGuard {
        bool needUninit = false;
        ~ComGuard() { if (needUninit) CoUninitialize(); }
    } comGuard{needUninit};

    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) {
        outError = "Failed to create WIC imaging factory.";
        return false;
    }

    Microsoft::WRL::ComPtr<IWICStream> stream;
    hr = factory->CreateStream(&stream);
    if (FAILED(hr) || !stream) {
        outError = "WIC CreateStream failed.";
        return false;
    }

    hr = stream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size));
    if (FAILED(hr)) {
        outError = "WIC stream InitializeFromMemory failed.";
        return false;
    }

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(
        stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) {
        outError = "WIC could not decode image format.";
        return false;
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) {
        outError = "WIC failed to retrieve frame 0.";
        return false;
    }

    UINT width = 0;
    UINT height = 0;
    hr = frame->GetSize(&width, &height);
    if (FAILED(hr) || width == 0 || height == 0 || width > 16384 || height > 16384) {
        outError = "WIC decoded invalid image dimensions.";
        return false;
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter) {
        outError = "WIC CreateFormatConverter failed.";
        return false;
    }

    hr = converter->Initialize(
        frame.Get(),
        GUID_WICPixelFormat32bppRGBA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        outError = "WIC format conversion to RGBA8 failed.";
        return false;
    }

    const UINT stride = width * 4u;
    std::vector<uint8_t> pixels(static_cast<size_t>(stride) * static_cast<size_t>(height));
    hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data());
    if (FAILED(hr)) {
        outError = "WIC CopyPixels failed.";
        return false;
    }

    outImage.width = static_cast<uint32_t>(width);
    outImage.height = static_cast<uint32_t>(height);
    outImage.pixels = std::move(pixels);
    return true;
}
#endif

// Supports uncompressed (types 2, 3) and RLE (types 10, 11) 8/24/32-bit TGA images.
bool DecodeTgaMemory(const uint8_t* data, size_t size, ImageRGBA& outImage, std::string& outError) {
    if (!data || size < 18) {
        outError = "Invalid TGA header.";
        return false;
    }
    const uint8_t idLen = data[0];
    const uint8_t colorMapType = data[1];
    const uint8_t imageType = data[2];
    const uint16_t colorMapLen = static_cast<uint16_t>(data[5] | (data[6] << 8));
    const uint8_t colorMapBpp = data[7];
    const uint16_t width = static_cast<uint16_t>(data[12] | (data[13] << 8));
    const uint16_t height = static_cast<uint16_t>(data[14] | (data[15] << 8));
    const uint8_t bpp = data[16];
    const uint8_t descriptor = data[17];

    const bool isRgb = (imageType == 2 || imageType == 10);
    const bool isGray = (imageType == 3 || imageType == 11);
    const bool isRle = (imageType == 10 || imageType == 11);
    if ((!isRgb && !isGray) || width == 0 || height == 0 || width > 16384 || height > 16384) {
        outError = "Unsupported TGA image type or dimensions.";
        return false;
    }
    if ((isRgb && bpp != 24 && bpp != 32) || (isGray && bpp != 8 && bpp != 16)) {
        outError = "Unsupported TGA bit depth.";
        return false;
    }

    size_t offset = 18u + idLen;
    if (colorMapType == 1) {
        offset += static_cast<size_t>(colorMapLen) * ((colorMapBpp + 7u) / 8u);
    }
    if (offset >= size) {
        outError = "Truncated TGA pixel data.";
        return false;
    }

    const size_t bytesPerPx = static_cast<size_t>(bpp) / 8u;
    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<uint8_t> raw(pixelCount * 4u, 255u);

    auto writePixel = [&](size_t dstIdx, const uint8_t* p) {
        uint8_t* dst = raw.data() + dstIdx * 4u;
        if (isGray) {
            dst[0] = p[0];
            dst[1] = p[0];
            dst[2] = p[0];
            dst[3] = (bytesPerPx == 2) ? p[1] : 255u;
        } else {
            dst[0] = p[2];
            dst[1] = p[1];
            dst[2] = p[0];
            dst[3] = (bytesPerPx == 4) ? p[3] : 255u;
        }
    };

    if (!isRle) {
        if (offset + pixelCount * bytesPerPx > size) {
            outError = "Truncated uncompressed TGA data.";
            return false;
        }
        for (size_t i = 0; i < pixelCount; ++i) {
            writePixel(i, data + offset + i * bytesPerPx);
        }
    } else {
        size_t i = 0;
        while (i < pixelCount && offset < size) {
            const uint8_t packet = data[offset++];
            const size_t count = static_cast<size_t>(packet & 0x7Fu) + 1u;
            if (packet & 0x80u) {
                if (offset + bytesPerPx > size) {
                    outError = "Truncated RLE TGA packet.";
                    return false;
                }
                const uint8_t* px = data + offset;
                offset += bytesPerPx;
                for (size_t k = 0; k < count && i < pixelCount; ++k, ++i) {
                    writePixel(i, px);
                }
            } else {
                for (size_t k = 0; k < count && i < pixelCount; ++k, ++i) {
                    if (offset + bytesPerPx > size) {
                        outError = "Truncated raw TGA packet.";
                        return false;
                    }
                    writePixel(i, data + offset);
                    offset += bytesPerPx;
                }
            }
        }
    }

    const bool topToBottom = (descriptor & 0x20u) != 0;
    const size_t rowBytes = static_cast<size_t>(width) * 4u;
    outImage.width = width;
    outImage.height = height;
    if (topToBottom) {
        outImage.pixels = std::move(raw);
    } else {
        outImage.pixels.resize(pixelCount * 4u);
        for (uint32_t y = 0; y < height; ++y) {
            std::memcpy(
                outImage.pixels.data() + static_cast<size_t>(y) * rowBytes,
                raw.data() + static_cast<size_t>(height - 1u - y) * rowBytes,
                rowBytes);
        }
    }
    return true;
}

} // namespace

bool ImageIO::LoadPng(const std::string& filePath, ImageRGBA& outImage, std::string& outError) {
    outImage = ImageRGBA{};
    std::vector<uint8_t> pngBytes;
    if (!PakVfs::ReadFileOrDisk(filePath, pngBytes, outError)) {
        outError = "Failed to open PNG file: " + filePath;
        return false;
    }
    return DecodePngMemory(pngBytes.data(), pngBytes.size(), filePath, outImage, outError);
}

bool ImageIO::LoadImageFromMemory(
    const uint8_t* data,
    size_t size,
    const std::string& hintExt,
    ImageRGBA& outImage,
    std::string& outError) {
    outImage = ImageRGBA{};
    if (!data || size == 0) {
        outError = "Empty image buffer.";
        return false;
    }

    const std::string ext = ToLowerExt(hintExt);

    // 1. Fast libpng path for PNG signatures
    if (size >= 8 && png_sig_cmp(data, 0, 8) == 0) {
        return DecodePngMemory(data, size, ext.empty() ? "memory.png" : ext, outImage, outError);
    }

#ifdef PI_HAS_TURBOJPEG
    // 1b. Hardware-SIMD libjpeg-turbo path for JPEG signatures (0xFF 0xD8 0xFF)
    if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
        int dw = 0, dh = 0;
        std::vector<uint8_t> rgba;
        if (JpegCodec::DecodeToRgba(data, size, dw, dh, rgba) && dw > 0 && dh > 0) {
            outImage.width = static_cast<uint32_t>(dw);
            outImage.height = static_cast<uint32_t>(dh);
            outImage.pixels = std::move(rgba);
            return true;
        }
    }
#endif

#ifdef _WIN32
    // 2. Windows Imaging Component (JPG, JPEG, BMP, GIF, TIFF, WEBP, ICO, etc.)
    std::string wicErr;
    if (ext != ".tga" && DecodeWicMemory(data, size, outImage, wicErr)) {
        return true;
    }
#endif

    // 3. Native TGA fallback (uncompressed + RLE, 8/24/32-bit)
    std::string tgaErr;
    if (ext == ".tga" || DecodeTgaMemory(data, size, outImage, tgaErr)) {
        if (ext == ".tga") {
            if (DecodeTgaMemory(data, size, outImage, tgaErr)) {
                return true;
            }
            outError = tgaErr;
            return false;
        }
        return true;
    }

#ifdef _WIN32
    outError = wicErr.empty() ? tgaErr : wicErr;
#else
    outError = tgaErr.empty() ? "Unsupported image format." : tgaErr;
#endif
    return false;
}

bool ImageIO::LoadImage(const std::string& filePath, ImageRGBA& outImage, std::string& outError) {
    outImage = ImageRGBA{};
    std::vector<uint8_t> bytes;
    if (!PakVfs::ReadFileOrDisk(filePath, bytes, outError)) {
        outError = "Failed to open image file: " + filePath;
        return false;
    }
    const std::filesystem::path p(reinterpret_cast<const char8_t*>(filePath.c_str()));
    const std::string ext = ToLowerExt(p.extension().string());
    if (!LoadImageFromMemory(bytes.data(), bytes.size(), ext, outImage, outError)) {
        outError = "Failed to decode image '" + filePath + "': " + outError;
        return false;
    }
    return true;
}

static bool PngWriteImagePod(png_structp pngPtr, png_infop infoPtr, FILE* fp, uint32_t width, uint32_t height, png_bytep* rowPtrs) {
    if (setjmp(png_jmpbuf(pngPtr))) {
        return false;
    }
    png_init_io(pngPtr, fp);
    png_set_compression_level(pngPtr, 6);
    png_set_IHDR(
        pngPtr,
        infoPtr,
        width,
        height,
        8,
        PNG_COLOR_TYPE_RGBA,
        PNG_INTERLACE_NONE,
        PNG_COMPRESSION_TYPE_DEFAULT,
        PNG_FILTER_TYPE_DEFAULT);
    png_write_info(pngPtr, infoPtr);
    png_write_image(pngPtr, rowPtrs);
    png_write_end(pngPtr, nullptr);
    return true;
}

bool ImageIO::SavePng(
    const std::string& filePath,
    uint32_t width,
    uint32_t height,
    const uint8_t* rgbaPixels,
    std::string& outError) {
    if (!rgbaPixels || width == 0 || height == 0) {
        outError = "Cannot save empty PNG image.";
        return false;
    }

    FILE* fp = OpenFileUtf8(filePath, L"wb", "wb");
    if (!fp) {
        outError = "Failed to open PNG output file: " + filePath;
        return false;
    }

    png_structp pngPtr = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!pngPtr) {
        std::fclose(fp);
        outError = "libpng failed to allocate write struct.";
        return false;
    }

    png_infop infoPtr = png_create_info_struct(pngPtr);
    if (!infoPtr) {
        png_destroy_write_struct(&pngPtr, nullptr);
        std::fclose(fp);
        outError = "libpng failed to allocate write info struct.";
        return false;
    }

    const size_t rowBytes = static_cast<size_t>(width) * 4u;
    std::vector<png_bytep> rowPointers(height);
    for (uint32_t y = 0; y < height; ++y) {
        rowPointers[y] = const_cast<png_bytep>(rgbaPixels + static_cast<size_t>(y) * rowBytes);
    }

    const bool ok = PngWriteImagePod(pngPtr, infoPtr, fp, width, height, rowPointers.data());
    png_destroy_write_struct(&pngPtr, &infoPtr);
    std::fclose(fp);
    if (!ok) {
        outError = "libpng error writing PNG: " + filePath;
        return false;
    }
    return true;
}

bool ImageIO::SaveJpeg(
    const std::string& filePath,
    uint32_t width,
    uint32_t height,
    const uint8_t* rgbaPixels,
    int quality,
    std::string& outError) {
#ifdef PI_HAS_TURBOJPEG
    if (!rgbaPixels || width == 0 || height == 0) {
        outError = "Cannot save empty JPEG image.";
        return false;
    }
    std::vector<uint8_t> jpeg;
    if (!JpegCodec::EncodeRgba(rgbaPixels, static_cast<int>(width), static_cast<int>(height), quality, jpeg)) {
        outError = "libjpeg-turbo failed to encode JPEG: " + filePath;
        return false;
    }
    FILE* fp = OpenFileUtf8(filePath, L"wb", "wb");
    if (!fp) {
        outError = "Failed to open JPEG output file: " + filePath;
        return false;
    }
    const size_t written = std::fwrite(jpeg.data(), 1, jpeg.size(), fp);
    std::fclose(fp);
    if (written != jpeg.size()) {
        outError = "Failed to write full JPEG output: " + filePath;
        return false;
    }
    return true;
#else
    (void)filePath;
    (void)width;
    (void)height;
    (void)rgbaPixels;
    (void)quality;
    outError = "JPEG encoding requires libjpeg-turbo (PI_HAS_TURBOJPEG).";
    return false;
#endif
}

bool ImageIO::SaveAuto(
    const std::string& filePath,
    uint32_t width,
    uint32_t height,
    const uint8_t* rgbaPixels,
    std::string& outError,
    int jpegQuality) {
    const std::filesystem::path p(reinterpret_cast<const char8_t*>(filePath.c_str()));
    const std::string ext = ToLowerExt(p.extension().string());
    if (ext == ".jpg" || ext == ".jpeg") {
        return SaveJpeg(filePath, width, height, rgbaPixels, jpegQuality, outError);
    }
    return SavePng(filePath, width, height, rgbaPixels, outError);
}

std::vector<MipLevel> ImageIO::BuildMipChain(
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t bpp,
    uint32_t maxLevels) {
    std::vector<MipLevel> chain;
    if (!pixels || width == 0 || height == 0 || (bpp != 1 && bpp != 4) || maxLevels == 0) {
        return chain;
    }

    MipLevel base{};
    base.width = width;
    base.height = height;
    base.pixels.assign(pixels, pixels + static_cast<size_t>(width) * height * bpp);
    chain.push_back(std::move(base));

    while (chain.size() < maxLevels) {
        const MipLevel& prev = chain.back();
        if (prev.width == 1 && prev.height == 1) break;

        MipLevel next{};
        next.width = std::max(1u, prev.width / 2u);
        next.height = std::max(1u, prev.height / 2u);
        next.pixels.resize(static_cast<size_t>(next.width) * next.height * bpp);

        for (uint32_t y = 0; y < next.height; ++y) {
            const uint32_t sy0 = std::min(prev.height - 1u, y * 2u);
            const uint32_t sy1 = std::min(prev.height - 1u, y * 2u + 1u);
            for (uint32_t x = 0; x < next.width; ++x) {
                const uint32_t sx0 = std::min(prev.width - 1u, x * 2u);
                const uint32_t sx1 = std::min(prev.width - 1u, x * 2u + 1u);
                const size_t i00 = (static_cast<size_t>(sy0) * prev.width + sx0) * bpp;
                const size_t i10 = (static_cast<size_t>(sy0) * prev.width + sx1) * bpp;
                const size_t i01 = (static_cast<size_t>(sy1) * prev.width + sx0) * bpp;
                const size_t i11 = (static_cast<size_t>(sy1) * prev.width + sx1) * bpp;
                const size_t dst = (static_cast<size_t>(y) * next.width + x) * bpp;
                for (uint32_t c = 0; c < bpp; ++c) {
                    const uint32_t sum = prev.pixels[i00 + c] + prev.pixels[i10 + c] +
                                         prev.pixels[i01 + c] + prev.pixels[i11 + c];
                    next.pixels[dst + c] = static_cast<uint8_t>((sum + 2u) >> 2u);
                }
            }
        }
        chain.push_back(std::move(next));
    }
    return chain;
}

} // namespace Pi
