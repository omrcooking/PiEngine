#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

struct WebmInfo {
    bool valid = false;
    uint64_t width = 0;
    uint64_t height = 0;
    uint32_t trackCount = 0;
    std::string writingApp;
};

// WebM container muxer/demuxer helper backed by webmproject/libwebm (mkvmuxer + mkvparser).
class WebmToolkit {
public:
    // Writes a minimal valid WebM container header with a VP9 video track into outBytes.
    static bool CreateMinimalWebmHeader(uint64_t width, uint64_t height, std::vector<uint8_t>& outBytes);

    // Parses an in-memory WebM buffer using mkvparser and extracts video metadata.
    static bool ProbeWebmInfo(const uint8_t* data, size_t size, WebmInfo& outInfo);
};

} // namespace Pi
