#include "Core/WebmToolkit.hpp"

#include "mkvmuxer/mkvmuxer.h"
#include "mkvmuxer/mkvmuxertypes.h"
#include "mkvparser/mkvparser.h"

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

    // Emit one minimal keyframe so mkvmuxer flushes SegmentInfo + Tracks into a valid WebM container.
    static const uint8_t kMinimalVp9Frame[4]{ 0x82, 0x49, 0x83, 0x42 };
    if (!segment.AddFrame(kMinimalVp9Frame, sizeof(kMinimalVp9Frame), track, 0, true)) return false;

    segment.Finalize();
    outBytes = std::move(writer.data);
    return outBytes.size() >= 16 &&
           outBytes[0] == 0x1A && outBytes[1] == 0x45 &&
           outBytes[2] == 0xDF && outBytes[3] == 0xA3; // EBML magic
}

namespace {

class MemoryMkvReader final : public mkvparser::IMkvReader {
public:
    MemoryMkvReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    int Read(long long pos, long len, unsigned char* buf) override {
        if (pos < 0 || len < 0) return -1;
        const size_t start = static_cast<size_t>(pos);
        const size_t count = static_cast<size_t>(len);
        if (start > size_ || count > size_ - start) return -1;
        if (count > 0 && buf) std::memcpy(buf, data_ + start, count);
        return 0;
    }

    int Length(long long* total, long long* available) override {
        if (!total || !available) return -1;
        *total = static_cast<long long>(size_);
        *available = static_cast<long long>(size_);
        return 0;
    }

private:
    const uint8_t* data_;
    size_t size_;
};

} // namespace

bool WebmToolkit::ProbeWebmInfo(const uint8_t* data, size_t size, WebmInfo& outInfo) {
    outInfo = WebmInfo{};
    if (!data || size < 16) return false;

    MemoryMkvReader reader(data, size);
    long long pos = 0;
    mkvparser::EBMLHeader ebmlHeader;
    if (ebmlHeader.Parse(&reader, pos) < 0) return false;

    mkvparser::Segment* rawSeg = nullptr;
    if (mkvparser::Segment::CreateInstance(&reader, pos, rawSeg) != 0 || !rawSeg) return false;

    struct SegGuard {
        mkvparser::Segment* p;
        ~SegGuard() { delete p; }
    } guard{rawSeg};

    if (rawSeg->ParseHeaders() < 0) return false;

    if (const mkvparser::SegmentInfo* info = rawSeg->GetInfo()) {
        if (const char* app = info->GetWritingAppAsUTF8()) {
            outInfo.writingApp = app;
        }
    }
    if (const mkvparser::Tracks* tracks = rawSeg->GetTracks()) {
        const unsigned long count = tracks->GetTracksCount();
        outInfo.trackCount = static_cast<uint32_t>(count);
        for (unsigned long i = 0; i < count; ++i) {
            const mkvparser::Track* t = tracks->GetTrackByIndex(i);
            if (!t || t->GetType() != mkvparser::Track::kVideo) continue;
            const auto* vt = static_cast<const mkvparser::VideoTrack*>(t);
            outInfo.width = static_cast<uint64_t>(vt->GetWidth());
            outInfo.height = static_cast<uint64_t>(vt->GetHeight());
            break;
        }
    }
    outInfo.valid = (outInfo.trackCount > 0 && outInfo.width > 0 && outInfo.height > 0);
    return outInfo.valid;
}

} // namespace Pi
