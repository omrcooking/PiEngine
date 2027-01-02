#include "Core/UtilityToolkit.hpp"

#include "tesselator.h"
#include "tlsf.h"
extern "C" {
#include "re.h"
}

namespace Pi {

bool Geometry2DToolkit::TriangulatePolygon(
    const std::vector<std::array<float, 2>>& contour,
    std::vector<std::array<float, 2>>& outVertices,
    std::vector<uint32_t>& outIndices) {
    outVertices.clear();
    outIndices.clear();
    if (contour.size() < 3) return false;

    TESStesselator* tess = tessNewTess(nullptr);
    if (!tess) return false;

    tessAddContour(tess, 2, contour.data(), sizeof(float) * 2, static_cast<int>(contour.size()));
    const int ok = tessTesselate(tess, TESS_WINDING_ODD, TESS_POLYGONS, 3, 2, nullptr);
    if (!ok) {
        tessDeleteTess(tess);
        return false;
    }

    const int numVerts = tessGetVertexCount(tess);
    const TESSreal* verts = tessGetVertices(tess);
    const int numElems = tessGetElementCount(tess);
    const TESSindex* elems = tessGetElements(tess);

    outVertices.resize(static_cast<size_t>(numVerts));
    for (int i = 0; i < numVerts; ++i) {
        outVertices[static_cast<size_t>(i)] = {verts[i * 2], verts[i * 2 + 1]};
    }
    outIndices.reserve(static_cast<size_t>(numElems) * 3u);
    for (int i = 0; i < numElems; ++i) {
        const TESSindex* tri = &elems[i * 3];
        if (tri[0] != TESS_UNDEF && tri[1] != TESS_UNDEF && tri[2] != TESS_UNDEF) {
            outIndices.push_back(static_cast<uint32_t>(tri[0]));
            outIndices.push_back(static_cast<uint32_t>(tri[1]));
            outIndices.push_back(static_cast<uint32_t>(tri[2]));
        }
    }
    tessDeleteTess(tess);
    return !outVertices.empty() && outIndices.size() >= 3;
}

TlsfPool::TlsfPool(size_t capacityBytes)
    : memory_(capacityBytes, 0) {
    if (capacityBytes >= 4096) {
        tlsf_ = tlsf_create_with_pool(memory_.data(), memory_.size());
    }
}

TlsfPool::~TlsfPool() {
    if (tlsf_) {
        tlsf_destroy(static_cast<tlsf_t>(tlsf_));
        tlsf_ = nullptr;
    }
}

void* TlsfPool::Allocate(size_t bytes) {
    if (!tlsf_ || bytes == 0) return nullptr;
    return tlsf_malloc(static_cast<tlsf_t>(tlsf_), bytes);
}

void TlsfPool::Free(void* ptr) {
    if (tlsf_ && ptr) {
        tlsf_free(static_cast<tlsf_t>(tlsf_), ptr);
    }
}

bool MiniRegex::Match(const std::string& pattern, const std::string& text, int* outLength) {
    int matchLen = 0;
    const int idx = re_match(pattern.c_str(), text.c_str(), &matchLen);
    if (outLength) *outLength = (idx >= 0) ? matchLen : 0;
    return idx >= 0;
}

} // namespace Pi
