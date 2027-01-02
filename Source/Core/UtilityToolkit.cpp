#include "Core/UtilityToolkit.hpp"

#include "tesselator.h"
#include "tlsf.h"
#define JC_VORONOI_IMPLEMENTATION
#include "jc_voronoi.h"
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

size_t Geometry2DToolkit::GenerateVoronoiSiteEdges(
    const std::vector<std::array<float, 2>>& sites,
    float minX, float minY, float maxX, float maxY,
    std::vector<std::array<float, 4>>& outEdges) {
    outEdges.clear();
    if (sites.size() < 2) return 0;

    std::vector<jcv_point> pts(sites.size());
    for (size_t i = 0; i < sites.size(); ++i) {
        pts[i].x = sites[i][0];
        pts[i].y = sites[i][1];
    }

    jcv_rect bounds;
    bounds.min.x = minX;
    bounds.min.y = minY;
    bounds.max.x = maxX;
    bounds.max.y = maxY;

    jcv_diagram diagram{};
    jcv_diagram_generate(static_cast<int>(pts.size()), pts.data(), &bounds, nullptr, &diagram);

    jcv_edge_iter iter{};
    jcv_diagram_get_edges(&diagram, &iter);
    jcv_edge edge{};
    while (jcv_edge_next(&iter, &edge)) {
        outEdges.push_back({edge.pos[0].x, edge.pos[0].y, edge.pos[1].x, edge.pos[1].y});
    }

    jcv_diagram_free(&diagram);
    return outEdges.size();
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
