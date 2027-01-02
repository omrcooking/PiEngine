#pragma once

#include <cstdint>
#include <vector>

namespace Pi {

// Phase 4: WebM container muxer helper backed by webmproject/libwebm (mkvmuxer).
class WebmToolkit {
public:
    // Writes a minimal valid WebM container header with a VP9 video track into outBytes.
    static bool CreateMinimalWebmHeader(uint64_t width, uint64_t height, std::vector<uint8_t>& outBytes);
};

} // namespace Pi
