#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

// Phase 3 wrappers backed by LZ4, xxHash64, TinyXML2, and utfcpp.
class DataToolkit {
public:
    static bool CompressLz4(const std::vector<uint8_t>& src, std::vector<uint8_t>& outDst);
    static bool DecompressLz4(const std::vector<uint8_t>& src, size_t expectedSize, std::vector<uint8_t>& outDst);

    static uint64_t Hash64(const void* data, size_t size, uint64_t seed = 0);
    static uint64_t HashString64(const std::string& text, uint64_t seed = 0);

    static bool ValidateXml(const std::string& xmlText, std::string& outRootTag, std::string& outError);

    static bool IsValidUtf8(const std::string& text);
    static size_t Utf8CodepointCount(const std::string& text);
};

} // namespace Pi
