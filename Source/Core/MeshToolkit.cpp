#include "Core/MeshToolkit.hpp"

#include "meshoptimizer.h"
#include "mikktspace.h"
#include "smolv.h"

#include <algorithm>
#include <cstring>

namespace Pi {

namespace {

struct MikkContext {
    const MeshData* mesh = nullptr;
    std::vector<std::array<float, 4>>* tangents = nullptr;
};

int MikkGetNumFaces(const SMikkTSpaceContext* ctx) {
    const auto* mc = static_cast<const MikkContext*>(ctx->m_pUserData);
    return static_cast<int>(mc->mesh->indices.size() / 3u);
}

int MikkGetNumVerticesOfFace(const SMikkTSpaceContext*, const int) {
    return 3;
}

void MikkGetPosition(const SMikkTSpaceContext* ctx, float outPos[3], const int face, const int vert) {
    const auto* mc = static_cast<const MikkContext*>(ctx->m_pUserData);
    const uint32_t idx = mc->mesh->indices[static_cast<size_t>(face) * 3u + static_cast<size_t>(vert)];
    const auto& p = mc->mesh->vertices[idx].position;
    outPos[0] = p[0]; outPos[1] = p[1]; outPos[2] = p[2];
}

void MikkGetNormal(const SMikkTSpaceContext* ctx, float outNrm[3], const int face, const int vert) {
    const auto* mc = static_cast<const MikkContext*>(ctx->m_pUserData);
    const uint32_t idx = mc->mesh->indices[static_cast<size_t>(face) * 3u + static_cast<size_t>(vert)];
    const auto& n = mc->mesh->vertices[idx].normal;
    outNrm[0] = n[0]; outNrm[1] = n[1]; outNrm[2] = n[2];
}

void MikkGetTexCoord(const SMikkTSpaceContext* ctx, float outUv[2], const int face, const int vert) {
    const auto* mc = static_cast<const MikkContext*>(ctx->m_pUserData);
    const uint32_t idx = mc->mesh->indices[static_cast<size_t>(face) * 3u + static_cast<size_t>(vert)];
    const auto& uv = mc->mesh->vertices[idx].uv;
    outUv[0] = uv[0]; outUv[1] = uv[1];
}

void MikkSetTSpaceBasic(const SMikkTSpaceContext* ctx, const float tangent[3], const float sign, const int face, const int vert) {
    const auto* mc = static_cast<const MikkContext*>(ctx->m_pUserData);
    const uint32_t idx = mc->mesh->indices[static_cast<size_t>(face) * 3u + static_cast<size_t>(vert)];
    (*mc->tangents)[idx] = {tangent[0], tangent[1], tangent[2], sign};
}

} // namespace

bool MeshToolkit::OptimizeMesh(MeshData& mesh, MeshOptStats* outStats) {
    if (mesh.vertices.empty() || mesh.indices.size() < 3) return false;
    const size_t origVerts = mesh.vertices.size();
    const size_t origIdx = mesh.indices.size();

    meshopt_VertexCacheStatistics before{};
    if (outStats) {
        before = meshopt_analyzeVertexCache(mesh.indices.data(), origIdx, origVerts, 16, 0, 0);
    }

    // Re-index to deduplicate identical vertices
    std::vector<uint32_t> remap(origIdx);
    const size_t uniqueVerts = meshopt_generateVertexRemap(
        remap.data(), mesh.indices.data(), origIdx,
        mesh.vertices.data(), origVerts, sizeof(MeshVertex));

    std::vector<uint32_t> newIndices(origIdx);
    std::vector<MeshVertex> newVerts(uniqueVerts);
    meshopt_remapIndexBuffer(newIndices.data(), mesh.indices.data(), origIdx, remap.data());
    meshopt_remapVertexBuffer(newVerts.data(), mesh.vertices.data(), origVerts, sizeof(MeshVertex), remap.data());

    // Optimize vertex cache locality
    meshopt_optimizeVertexCache(newIndices.data(), newIndices.data(), origIdx, uniqueVerts);

    // Optimize overdraw
    meshopt_optimizeOverdraw(
        newIndices.data(), newIndices.data(), origIdx,
        &newVerts[0].position[0], uniqueVerts, sizeof(MeshVertex), 1.05f);

    // Optimize vertex fetch
    const size_t finalVerts = meshopt_optimizeVertexFetch(
        newVerts.data(), newIndices.data(), origIdx,
        newVerts.data(), uniqueVerts, sizeof(MeshVertex));
    newVerts.resize(finalVerts);

    mesh.vertices = std::move(newVerts);
    mesh.indices = std::move(newIndices);

    if (outStats) {
        const auto after = meshopt_analyzeVertexCache(mesh.indices.data(), mesh.indices.size(), mesh.vertices.size(), 16, 0, 0);
        outStats->originalIndices = origIdx;
        outStats->optimizedIndices = mesh.indices.size();
        outStats->originalVertices = origVerts;
        outStats->optimizedVertices = mesh.vertices.size();
        outStats->acmrBefore = before.acmr;
        outStats->acmrAfter = after.acmr;
    }
    return true;
}

bool MeshToolkit::SimplifyMesh(
    const MeshData& src,
    size_t targetIndexCount,
    float targetError,
    std::vector<uint32_t>& outIndices) {
    outIndices.clear();
    if (src.vertices.empty() || src.indices.size() < 3) return false;
    outIndices.resize(src.indices.size());
    float resultError = 0.0f;
    const size_t simplified = meshopt_simplify(
        outIndices.data(),
        src.indices.data(), src.indices.size(),
        &src.vertices[0].position[0], src.vertices.size(), sizeof(MeshVertex),
        targetIndexCount, targetError, 0, &resultError);
    outIndices.resize(simplified);
    return simplified >= 3;
}

bool MeshToolkit::GenerateTangents(
    const MeshData& mesh,
    std::vector<std::array<float, 4>>& outTangents) {
    outTangents.clear();
    if (mesh.vertices.empty() || mesh.indices.size() < 3 || (mesh.indices.size() % 3u) != 0) {
        return false;
    }
    outTangents.assign(mesh.vertices.size(), {1.0f, 0.0f, 0.0f, 1.0f});

    SMikkTSpaceInterface iface{};
    iface.m_getNumFaces = MikkGetNumFaces;
    iface.m_getNumVerticesOfFace = MikkGetNumVerticesOfFace;
    iface.m_getPosition = MikkGetPosition;
    iface.m_getNormal = MikkGetNormal;
    iface.m_getTexCoord = MikkGetTexCoord;
    iface.m_setTSpaceBasic = MikkSetTSpaceBasic;

    MikkContext userCtx{&mesh, &outTangents};
    SMikkTSpaceContext ctx{&iface, &userCtx};
    return genTangSpaceDefault(&ctx) != 0;
}

bool MeshToolkit::CompressSpirv(const std::vector<uint8_t>& spv, std::vector<uint8_t>& outSmolv) {
    outSmolv.clear();
    if (spv.size() < 20 || (spv.size() % 4u) != 0) return false;
    smolv::ByteArray encoded;
    if (!smolv::Encode(spv.data(), spv.size(), encoded)) return false;
    outSmolv.assign(encoded.begin(), encoded.end());
    return !outSmolv.empty();
}

bool MeshToolkit::DecompressSpirv(const std::vector<uint8_t>& smolv, std::vector<uint8_t>& outSpv) {
    outSpv.clear();
    if (smolv.empty()) return false;
    const size_t decodedSize = smolv::GetDecodedBufferSize(smolv.data(), smolv.size());
    if (decodedSize == 0) return false;
    outSpv.resize(decodedSize);
    return smolv::Decode(smolv.data(), smolv.size(), outSpv.data(), decodedSize);
}

} // namespace Pi
