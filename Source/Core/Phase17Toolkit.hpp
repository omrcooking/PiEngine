#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct MDB_env;

namespace Pi {

struct FlexBoxRect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

// Phase 5: LMDB memory-mapped key/value store for DDC & shader cache.
class LmdbCache {
public:
    LmdbCache() = default;
    ~LmdbCache();

    LmdbCache(const LmdbCache&) = delete;
    LmdbCache& operator=(const LmdbCache&) = delete;

    bool Open(const std::string& directoryPath, size_t mapSizeBytes = 16 * 1024 * 1024);
    void Close();
    bool IsOpen() const { return env_ != nullptr; }

    bool Put(const std::string& key, const std::vector<uint8_t>& value);
    bool Get(const std::string& key, std::vector<uint8_t>& outValue) const;

private:
    MDB_env* env_ = nullptr;
    unsigned int dbi_ = 0;
};

// v2027.1.0f17 wrappers backed by Yoga Layout, zlib CRC32, and sparsehash.
class Phase17Toolkit {
public:
    // Computes a flexbox row layout of fixed-height children with flex-grow weights.
    static std::vector<FlexBoxRect> ComputeFlexRowLayout(
        float containerWidth,
        float containerHeight,
        float padding,
        float gap,
        const std::vector<float>& flexGrowWeights);

    // Real zlib CRC32 checksum.
    static uint32_t ComputeCrc32(const void* data, size_t size, uint32_t seed = 0);
    static uint32_t ComputeCrc32String(const std::string& text);
};

} // namespace Pi
