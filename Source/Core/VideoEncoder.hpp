#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace Pi {

struct VideoEncodeConfig {
    std::string outputPath;
    uint32_t width = 1280;
    uint32_t height = 720;
    uint32_t fps = 30;
    uint32_t bitrateBps = 16000000;
};

// Native Windows Media Foundation H.264 (.mp4) encoder (zero external ffmpeg dependency).
class VideoEncoder {
public:
    VideoEncoder();
    ~VideoEncoder();

    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;

    bool Begin(const VideoEncodeConfig& cfg, std::string& outError);
    bool WriteFrameRgba(const uint8_t* rgba, uint32_t srcWidth, uint32_t srcHeight, std::string& outError);
    bool Finish(std::string& outError);
    void Abort();

    bool IsOpen() const;
    uint32_t EncodedWidth() const;
    uint32_t EncodedHeight() const;
    uint32_t FramesWritten() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
