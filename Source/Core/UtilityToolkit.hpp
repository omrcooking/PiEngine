#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

// Phase 4: libtess2 concave polygon triangulation & jc_voronoi 2D diagram generator.
class Geometry2DToolkit {
public:
    static bool TriangulatePolygon(
        const std::vector<std::array<float, 2>>& contour,
        std::vector<std::array<float, 2>>& outVertices,
        std::vector<uint32_t>& outIndices);

    static size_t GenerateVoronoiSiteEdges(
        const std::vector<std::array<float, 2>>& sites,
        float minX, float minY, float maxX, float maxY,
        std::vector<std::array<float, 4>>& outEdges);
};

// Phase 5: TLSF O(1) pool allocator + tiny-regex-c matcher.
class TlsfPool {
public:
    explicit TlsfPool(size_t capacityBytes);
    ~TlsfPool();

    TlsfPool(const TlsfPool&) = delete;
    TlsfPool& operator=(const TlsfPool&) = delete;

    void* Allocate(size_t bytes);
    void Free(void* ptr);
    size_t Capacity() const { return memory_.size(); }

private:
    std::vector<uint8_t> memory_;
    void* tlsf_ = nullptr;
};

class MiniRegex {
public:
    static bool Match(const std::string& pattern, const std::string& text, int* outLength = nullptr);
};

} // namespace Pi
