#include "Core/WebmToolkit.hpp"

#include "mkvmuxer/mkvmuxer.h"
#include "mkvmuxer/mkvmuxertypes.h"

#include <cstring>

namespace Pi {

namespace {

class MemoryMkvWriter final : public mkvmuxer::IMkvWriter {
public:
    std::vector<uint8_t> data;
    uint64_t pos = 0;

    mkvmuxer::int32 Write(const void* buffer, mkvmuxer::uint32 length) override {
        if (!buffer || length == 0) return 0;
        const size_t end = static_cast<size_t>(pos) + length;
        if (end > data.size()) data.resize(end);
        std::memcpy(data.data() + pos, buffer, length);
        pos = end;
        return 0;
    }

    mkvmuxer::int64 Position() const override {
        return static_cast<mkvmuxer::int64>(pos);
    }

    mkvmuxer::int32 Position(mkvmuxer::int64 position) override {
        if (position < 0) return -1;
        pos = static_cast<uint64_t>(position);
        return 0;
    }

    bool Seekable() const override { return true; }
    void ElementStartNotify(mkvmuxer::uint64, mkvmuxer::int64) override {}
};

} // namespace

bool WebmToolkit::CreateMinimalWebmHeader(uint64_t width, uint64_t height, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    if (width == 0 || height == 0) return false;

    MemoryMkvWriter writer;
    mkvmuxer::Segment segment;
    if (!segment.Init(&writer)) return false;

    mkvmuxer::SegmentInfo* info = segment.GetSegmentInfo();
    info->set_writing_app("PiEngine");
    const uint64_t track = segment.AddVideoTrack(static_cast<int>(width), static_cast<int>(height), 1);
    if (track == 0) return false;

    segment.Finalize();
    outBytes = std::move(writer.data);
    return outBytes.size() >= 16 &&
           outBytes[0] == 0x1A && outBytes[1] == 0x45 &&
           outBytes[2] == 0xDF && outBytes[3] == 0xA3; // EBML magic
}

} // namespace Pi
