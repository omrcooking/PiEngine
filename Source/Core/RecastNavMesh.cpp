#include "Core/RecastNavMesh.hpp"

#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "DetourNavMeshQuery.h"
#include "Recast.h"

#include <cmath>
#include <cstring>

namespace Pi {

RecastNavMesh::~RecastNavMesh() {
    Clear();
}

void RecastNavMesh::Clear() {
    if (navQuery_) {
        dtFreeNavMeshQuery(navQuery_);
        navQuery_ = nullptr;
    }
    if (navMesh_) {
        dtFreeNavMesh(navMesh_);
        navMesh_ = nullptr;
    }
}

bool RecastNavMesh::Build(
    const std::vector<float>& verticesXYZ,
    const std::vector<int>& indices,
    const RecastConfig& cfg) {
    Clear();
    const int nverts = static_cast<int>(verticesXYZ.size() / 3);
    const int ntris = static_cast<int>(indices.size() / 3);
    if (nverts < 3 || ntris < 1) return false;

    float bmin[3]{};
    float bmax[3]{};
    rcCalcBounds(verticesXYZ.data(), nverts, bmin, bmax);

    rcConfig rc{};
    rc.cs = cfg.cellSize;
    rc.ch = cfg.cellHeight;
    rc.walkableSlopeAngle = cfg.agentMaxSlope;
    rc.walkableHeight = static_cast<int>(std::ceil(cfg.agentHeight / rc.ch));
    rc.walkableClimb = static_cast<int>(std::floor(cfg.agentMaxClimb / rc.ch));
    rc.walkableRadius = static_cast<int>(std::ceil(cfg.agentRadius / rc.cs));
    rc.maxEdgeLen = static_cast<int>(12.0f / rc.cs);
    rc.maxSimplificationError = 1.3f;
    rc.minRegionArea = rcSqr(4);
    rc.mergeRegionArea = rcSqr(10);
    rc.maxVertsPerPoly = 6;
    rc.detailSampleDist = 6.0f * rc.cs;
    rc.detailSampleMaxError = rc.ch;
    rcVcopy(rc.bmin, bmin);
    rcVcopy(rc.bmax, bmax);
    rcCalcGridSize(rc.bmin, rc.bmax, rc.cs, &rc.width, &rc.height);

    rcContext ctx;
    rcHeightfield* solid = rcAllocHeightfield();
    if (!solid || !rcCreateHeightfield(&ctx, *solid, rc.width, rc.height, rc.bmin, rc.bmax, rc.cs, rc.ch)) {
        rcFreeHeightField(solid);
        return false;
    }

    std::vector<unsigned char> triAreas(static_cast<size_t>(ntris), 0);
    rcMarkWalkableTriangles(&ctx, rc.walkableSlopeAngle, verticesXYZ.data(), nverts, indices.data(), ntris, triAreas.data());
    if (!rcRasterizeTriangles(&ctx, verticesXYZ.data(), nverts, indices.data(), triAreas.data(), ntris, *solid, rc.walkableClimb)) {
        rcFreeHeightField(solid);
        return false;
    }

    rcFilterLowHangingWalkableObstacles(&ctx, rc.walkableClimb, *solid);
    rcFilterLedgeSpans(&ctx, rc.walkableHeight, rc.walkableClimb, *solid);
    rcFilterWalkableLowHeightSpans(&ctx, rc.walkableHeight, *solid);

    rcCompactHeightfield* chf = rcAllocCompactHeightfield();
    if (!chf || !rcBuildCompactHeightfield(&ctx, rc.walkableHeight, rc.walkableClimb, *solid, *chf)) {
        rcFreeCompactHeightfield(chf);
        rcFreeHeightField(solid);
        return false;
    }
    rcFreeHeightField(solid);

    if (!rcErodeWalkableArea(&ctx, rc.walkableRadius, *chf) ||
        !rcBuildDistanceField(&ctx, *chf) ||
        !rcBuildRegions(&ctx, *chf, 0, rc.minRegionArea, rc.mergeRegionArea)) {
        rcFreeCompactHeightfield(chf);
        return false;
    }

    rcContourSet* cset = rcAllocContourSet();
    if (!cset || !rcBuildContours(&ctx, *chf, rc.maxSimplificationError, rc.maxEdgeLen, *cset)) {
        rcFreeContourSet(cset);
        rcFreeCompactHeightfield(chf);
        return false;
    }

    rcPolyMesh* pmesh = rcAllocPolyMesh();
    if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, rc.maxVertsPerPoly, *pmesh)) {
        rcFreePolyMesh(pmesh);
        rcFreeContourSet(cset);
        rcFreeCompactHeightfield(chf);
        return false;
    }

    rcPolyMeshDetail* dmesh = rcAllocPolyMeshDetail();
    if (!dmesh || !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, rc.detailSampleDist, rc.detailSampleMaxError, *dmesh)) {
        rcFreePolyMeshDetail(dmesh);
        rcFreePolyMesh(pmesh);
        rcFreeContourSet(cset);
        rcFreeCompactHeightfield(chf);
        return false;
    }

    rcFreeCompactHeightfield(chf);
    rcFreeContourSet(cset);

    for (int i = 0; i < pmesh->npolys; ++i) {
        pmesh->flags[i] = 1;
    }

    dtNavMeshCreateParams params{};
    params.verts = pmesh->verts;
    params.vertCount = pmesh->nverts;
    params.polys = pmesh->polys;
    params.polyAreas = pmesh->areas;
    params.polyFlags = pmesh->flags;
    params.polyCount = pmesh->npolys;
    params.nvp = pmesh->nvp;
    params.detailMeshes = dmesh->meshes;
    params.detailVerts = dmesh->verts;
    params.detailVertsCount = dmesh->nverts;
    params.detailTris = dmesh->tris;
    params.detailTriCount = dmesh->ntris;
    params.walkableHeight = cfg.agentHeight;
    params.walkableRadius = cfg.agentRadius;
    params.walkableClimb = cfg.agentMaxClimb;
    rcVcopy(params.bmin, pmesh->bmin);
    rcVcopy(params.bmax, pmesh->bmax);
    params.cs = rc.cs;
    params.ch = rc.ch;
    params.buildBvTree = true;

    unsigned char* navData = nullptr;
    int navDataSize = 0;
    const bool builtData = dtCreateNavMeshData(&params, &navData, &navDataSize);
    rcFreePolyMesh(pmesh);
    rcFreePolyMeshDetail(dmesh);
    if (!builtData || !navData) return false;

    navMesh_ = dtAllocNavMesh();
    if (!navMesh_ || dtStatusFailed(navMesh_->init(navData, navDataSize, DT_TILE_FREE_DATA))) {
        dtFree(navData);
        Clear();
        return false;
    }

    navQuery_ = dtAllocNavMeshQuery();
    if (!navQuery_ || dtStatusFailed(navQuery_->init(navMesh_, 2048))) {
        Clear();
        return false;
    }
    return true;
}

bool RecastNavMesh::FindPath(
    const std::array<float, 3>& start,
    const std::array<float, 3>& end,
    std::vector<std::array<float, 3>>& outWaypoints) const {
    outWaypoints.clear();
    if (!IsBuilt()) return false;

    dtQueryFilter filter;
    const float ext[3] = {2.0f, 4.0f, 2.0f};
    dtPolyRef startRef = 0, endRef = 0;
    float sPos[3]{}, ePos[3]{};

    if (dtStatusFailed(navQuery_->findNearestPoly(start.data(), ext, &filter, &startRef, sPos)) || startRef == 0) return false;
    if (dtStatusFailed(navQuery_->findNearestPoly(end.data(), ext, &filter, &endRef, ePos)) || endRef == 0) return false;

    dtPolyRef polys[256]{};
    int npolys = 0;
    if (dtStatusFailed(navQuery_->findPath(startRef, endRef, sPos, ePos, &filter, polys, &npolys, 256)) || npolys <= 0) return false;

    float straight[256 * 3]{};
    unsigned char flags[256]{};
    dtPolyRef refs[256]{};
    int nstraight = 0;
    if (dtStatusFailed(navQuery_->findStraightPath(sPos, ePos, polys, npolys, straight, flags, refs, &nstraight, 256)) || nstraight <= 0) return false;

    outWaypoints.reserve(static_cast<size_t>(nstraight));
    for (int i = 0; i < nstraight; ++i) {
        outWaypoints.push_back({straight[i * 3], straight[i * 3 + 1], straight[i * 3 + 2]});
    }
    return true;
}

} // namespace Pi
