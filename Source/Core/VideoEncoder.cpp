#include "Core/VideoEncoder.hpp"

#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <codecapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace Pi {

namespace {

using Microsoft::WRL::ComPtr;

std::string HrHex(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

} // namespace

struct VideoEncoder::Impl {
    ComPtr<IMFSinkWriter> writer;
    DWORD streamIndex = 0;
    uint32_t encW = 0;
    uint32_t encH = 0;
    uint32_t fps = 30;
    LONGLONG frameDuration = 0;
    uint32_t framesWritten = 0;
    bool open = false;
    bool mfStarted = false;
    bool comInitialized = false;

    void Cleanup() {
        writer.Reset();
        open = false;
        if (mfStarted) {
            MFShutdown();
            mfStarted = false;
        }
        if (comInitialized) {
            CoUninitialize();
            comInitialized = false;
        }
    }
};

VideoEncoder::VideoEncoder() : impl_(std::make_unique<Impl>()) {}

VideoEncoder::~VideoEncoder() {
    Abort();
}

bool VideoEncoder::Begin(const VideoEncodeConfig& cfg, std::string& outError) {
    Abort();
    if (cfg.outputPath.empty()) {
        outError = "VideoEncoder outputPath is required.";
        return false;
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path outFs(std::u8string_view(
        reinterpret_cast<const char8_t*>(cfg.outputPath.data()), cfg.outputPath.size()));
    if (outFs.has_parent_path()) {
        fs::create_directories(outFs.parent_path(), ec);
    }

    // H.264 requires even frame dimensions.
    const uint32_t encW = std::max(64u, cfg.width & ~1u);
    const uint32_t encH = std::max(64u, cfg.height & ~1u);
    const uint32_t fps = std::clamp(cfg.fps, 1u, 120u);
    const uint32_t bitrate = std::clamp(cfg.bitrateBps, 500000u, 80000000u);

    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(coHr)) {
        impl_->comInitialized = true;
    } else if (coHr != RPC_E_CHANGED_MODE) {
        outError = "CoInitializeEx failed: " + HrHex(coHr);
        return false;
    }

    HRESULT hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) {
        outError = "MFStartup failed: " + HrHex(hr);
        impl_->Cleanup();
        return false;
    }
    impl_->mfStarted = true;

    struct CleanupGuard {
        Impl* impl = nullptr;
        bool active = true;
        ~CleanupGuard() { if (active && impl) impl->Cleanup(); }
    } guard{impl_.get(), true};

    ComPtr<IMFAttributes> attrs;
    if (SUCCEEDED(MFCreateAttributes(&attrs, 2))) {
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    }

    const std::wstring wPath = Utf8ToWide(cfg.outputPath);
    hr = MFCreateSinkWriterFromURL(wPath.c_str(), nullptr, attrs.Get(), &impl_->writer);
    if (FAILED(hr)) {
        // Retry without hardware transform flag for maximum compatibility.
        hr = MFCreateSinkWriterFromURL(wPath.c_str(), nullptr, nullptr, &impl_->writer);
    }
    if (FAILED(hr)) {
        outError = "MFCreateSinkWriterFromURL failed: " + HrHex(hr);
        return false;
    }

    // Configure H.264 output media type with explicit BT.709 colorimetry.
    ComPtr<IMFMediaType> outType;
    hr = MFCreateMediaType(&outType);
    if (FAILED(hr)) { outError = "MFCreateMediaType (out) failed: " + HrHex(hr); return false; }
    outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
    outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
    outType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    outType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, encW, encH);
    MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    hr = impl_->writer->AddStream(outType.Get(), &impl_->streamIndex);
    if (FAILED(hr)) {
        outError = "SinkWriter AddStream(H.264) failed: " + HrHex(hr);
        return false;
    }

    // Configure strictly top-down NV12 input media type (zero orientation ambiguity on all Windows H.264 MFTs).
    ComPtr<IMFMediaType> inType;
    hr = MFCreateMediaType(&inType);
    if (FAILED(hr)) { outError = "MFCreateMediaType (in) failed: " + HrHex(hr); return false; }
    inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    inType->SetUINT32(MF_MT_DEFAULT_STRIDE, encW);
    inType->SetUINT32(MF_MT_SAMPLE_SIZE, (encW * encH * 3u) / 2u);
    inType->SetUINT32(MF_MT_VIDEO_CHROMA_SITING, MFVideoChromaSubsampling_MPEG2);
    inType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    inType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, encW, encH);
    MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    hr = impl_->writer->SetInputMediaType(impl_->streamIndex, inType.Get(), nullptr);
    if (FAILED(hr)) {
        outError = "SinkWriter SetInputMediaType(NV12) failed: " + HrHex(hr);
        return false;
    }

    hr = impl_->writer->BeginWriting();
    if (FAILED(hr)) {
        outError = "SinkWriter BeginWriting failed: " + HrHex(hr);
        return false;
    }

    guard.active = false;

    impl_->encW = encW;
    impl_->encH = encH;
    impl_->fps = fps;
    impl_->frameDuration = 10000000LL / static_cast<LONGLONG>(fps);
    impl_->framesWritten = 0;
    impl_->open = true;
    return true;
}

bool VideoEncoder::WriteFrameRgba(const uint8_t* rgba, uint32_t srcWidth, uint32_t srcHeight, std::string& outError) {
    if (!impl_->open || !impl_->writer) {
        outError = "VideoEncoder is not open.";
        return false;
    }
    if (!rgba || srcWidth == 0 || srcHeight == 0) {
        outError = "VideoEncoder received empty frame buffer.";
        return false;
    }

    const uint32_t w = impl_->encW;
    const uint32_t h = impl_->encH;
    const DWORD yPlaneSize = w * h;
    const DWORD uvPlaneSize = w * (h / 2u);
    const DWORD bufSize = yPlaneSize + uvPlaneSize;

    ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = MFCreateMemoryBuffer(bufSize, &buffer);
    if (FAILED(hr)) {
        outError = "MFCreateMemoryBuffer failed: " + HrHex(hr);
        return false;
    }

    BYTE* dst = nullptr;
    hr = buffer->Lock(&dst, nullptr, nullptr);
    if (FAILED(hr)) {
        outError = "IMFMediaBuffer::Lock failed: " + HrHex(hr);
        return false;
    }

    BYTE* yPlane = dst;
    BYTE* uvPlane = dst + yPlaneSize;
    const bool exactSize = (srcWidth == w && srcHeight == h);

    auto samplePixel = [&](uint32_t x, uint32_t y) -> const uint8_t* {
        const uint32_t sx = exactSize ? x : std::min(srcWidth - 1u, static_cast<uint32_t>((static_cast<uint64_t>(x) * srcWidth) / w));
        const uint32_t sy = exactSize ? y : std::min(srcHeight - 1u, static_cast<uint32_t>((static_cast<uint64_t>(y) * srcHeight) / h));
        return rgba + (static_cast<size_t>(sy) * srcWidth + sx) * 4u;
    };

    // Convert top-down RGBA directly to BT.709 limited-range NV12 (row 0 = top edge of frame).
    for (uint32_t y = 0; y < h; ++y) {
        BYTE* yRow = yPlane + static_cast<size_t>(y) * w;
        if (exactSize) {
            const uint8_t* srcRow = rgba + static_cast<size_t>(y) * srcWidth * 4u;
            for (uint32_t x = 0; x < w; ++x) {
                const int r = srcRow[x * 4u + 0u];
                const int g = srcRow[x * 4u + 1u];
                const int b = srcRow[x * 4u + 2u];
                const int luma = ((47 * r + 157 * g + 16 * b + 128) >> 8) + 16;
                yRow[x] = static_cast<BYTE>(std::clamp(luma, 16, 235));
            }
        } else {
            for (uint32_t x = 0; x < w; ++x) {
                const uint8_t* p = samplePixel(x, y);
                const int luma = ((47 * p[0] + 157 * p[1] + 16 * p[2] + 128) >> 8) + 16;
                yRow[x] = static_cast<BYTE>(std::clamp(luma, 16, 235));
            }
        }
    }

    const uint32_t halfH = h / 2u;
    const uint32_t halfW = w / 2u;
    for (uint32_t uy = 0; uy < halfH; ++uy) {
        BYTE* uvRow = uvPlane + static_cast<size_t>(uy) * w;
        const uint32_t y0 = uy * 2u;
        const uint32_t y1 = y0 + 1u;
        for (uint32_t ux = 0; ux < halfW; ++ux) {
            const uint32_t x0 = ux * 2u;
            const uint32_t x1 = x0 + 1u;
            const uint8_t* p00 = samplePixel(x0, y0);
            const uint8_t* p10 = samplePixel(x1, y0);
            const uint8_t* p01 = samplePixel(x0, y1);
            const uint8_t* p11 = samplePixel(x1, y1);
            const int r = (p00[0] + p10[0] + p01[0] + p11[0] + 2) >> 2;
            const int g = (p00[1] + p10[1] + p01[1] + p11[1] + 2) >> 2;
            const int b = (p00[2] + p10[2] + p01[2] + p11[2] + 2) >> 2;
            const int u = ((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128;
            const int v = ((112 * r - 102 * g - 10 * b + 128) >> 8) + 128;
            uvRow[ux * 2u + 0u] = static_cast<BYTE>(std::clamp(u, 16, 240));
            uvRow[ux * 2u + 1u] = static_cast<BYTE>(std::clamp(v, 16, 240));
        }
    }

    buffer->Unlock();
    buffer->SetCurrentLength(bufSize);

    ComPtr<IMFSample> sample;
    hr = MFCreateSample(&sample);
    if (FAILED(hr)) { outError = "MFCreateSample failed: " + HrHex(hr); return false; }
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(static_cast<LONGLONG>(impl_->framesWritten) * impl_->frameDuration);
    sample->SetSampleDuration(impl_->frameDuration);

    hr = impl_->writer->WriteSample(impl_->streamIndex, sample.Get());
    if (FAILED(hr)) {
        outError = "SinkWriter WriteSample failed: " + HrHex(hr);
        return false;
    }

    ++impl_->framesWritten;
    return true;
}

bool VideoEncoder::Finish(std::string& outError) {
    if (!impl_->open) return true;
    HRESULT hr = impl_->writer->Finalize();
    impl_->Cleanup();
    if (FAILED(hr)) {
        outError = "SinkWriter Finalize failed: " + HrHex(hr);
        return false;
    }
    return true;
}

void VideoEncoder::Abort() {
    if (impl_->open || impl_->mfStarted || impl_->comInitialized) {
        impl_->Cleanup();
    }
}

bool VideoEncoder::IsOpen() const { return impl_->open; }
uint32_t VideoEncoder::EncodedWidth() const { return impl_->encW; }
uint32_t VideoEncoder::EncodedHeight() const { return impl_->encH; }
uint32_t VideoEncoder::FramesWritten() const { return impl_->framesWritten; }

} // namespace Pi
#else
namespace Pi {
struct VideoEncoder::Impl {};
VideoEncoder::VideoEncoder() : impl_(std::make_unique<Impl>()) {}
VideoEncoder::~VideoEncoder() = default;
bool VideoEncoder::Begin(const VideoEncodeConfig&, std::string& outError) {
    outError = "Windows Media Foundation H.264 encoder is Windows-only.";
    return false;
}
bool VideoEncoder::WriteFrameRgba(const uint8_t*, uint32_t, uint32_t, std::string& outError) {
    outError = "Windows Media Foundation H.264 encoder is Windows-only.";
    return false;
}
bool VideoEncoder::Finish(std::string&) { return true; }
void VideoEncoder::Abort() {}
bool VideoEncoder::IsOpen() const { return false; }
uint32_t VideoEncoder::EncodedWidth() const { return 0; }
uint32_t VideoEncoder::EncodedHeight() const { return 0; }
uint32_t VideoEncoder::FramesWritten() const { return 0; }
} // namespace Pi
#endif
