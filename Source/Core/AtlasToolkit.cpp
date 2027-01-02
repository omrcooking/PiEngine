#include "Core/AtlasToolkit.hpp"

#include "xatlas.h"
#include "MaxRectsBinPack.h"

#include <cstdint>

namespace Pi {

bool AtlasToolkit::GenerateLightmapAtlas(const MeshData& mesh, LightmapAtlasResult& outAtlas) {
    outAtlas = LightmapAtlasResult{};
    if (mesh.vertices.empty() || mesh.indices.size() < 3) return false;

    xatlas::Atlas* atlas = xatlas::Create();
    if (!atlas) return false;

    xatlas::MeshDecl decl{};
    decl.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    decl.vertexPositionData = &mesh.vertices[0].position[0];
    decl.vertexPositionStride = sizeof(MeshVertex);
    decl.vertexNormalData = &mesh.vertices[0].normal[0];
    decl.vertexNormalStride = sizeof(MeshVertex);
    decl.vertexUvData = &mesh.vertices[0].uv[0];
    decl.vertexUvStride = sizeof(MeshVertex);
    decl.indexCount = static_cast<uint32_t>(mesh.indices.size());
    decl.indexData = mesh.indices.data();
    decl.indexFormat = xatlas::IndexFormat::UInt32;

    const xatlas::AddMeshError err = xatlas::AddMesh(atlas, decl, 1);
    if (err != xatlas::AddMeshError::Success) {
        xatlas::Destroy(atlas);
        return false;
    }

    xatlas::Generate(atlas);
    if (atlas->meshCount == 0 || atlas->width == 0 || atlas->height == 0) {
        xatlas::Destroy(atlas);
        return false;
    }

    const xatlas::Mesh& outMesh = atlas->meshes[0];
    outAtlas.atlasWidth = atlas->width;
    outAtlas.atlasHeight = atlas->height;
    outAtlas.chartCount = outMesh.chartCount;
    outAtlas.uv2.resize(outMesh.vertexCount);
    const float invW = 1.0f / static_cast<float>(atlas->width);
    const float invH = 1.0f / static_cast<float>(atlas->height);
    for (uint32_t i = 0; i < outMesh.vertexCount; ++i) {
        outAtlas.uv2[i] = {outMesh.vertexArray[i].uv[0] * invW, outMesh.vertexArray[i].uv[1] * invH};
    }
    outAtlas.indices.assign(outMesh.indexArray, outMesh.indexArray + outMesh.indexCount);

    xatlas::Destroy(atlas);
    return !outAtlas.uv2.empty() && outAtlas.indices.size() >= 3;
}

std::vector<PackedRect> AtlasToolkit::PackRectangles(
    int binWidth,
    int binHeight,
    const std::vector<std::array<int, 2>>& sizes,
    bool allowRotate) {
    std::vector<PackedRect> out;
    out.reserve(sizes.size());
    if (binWidth <= 0 || binHeight <= 0) return out;

    rbp::MaxRectsBinPack packer(binWidth, binHeight, allowRotate);
    for (const auto& s : sizes) {
        PackedRect pr{};
        const rbp::Rect r = packer.Insert(s[0], s[1], rbp::MaxRectsBinPack::RectBestShortSideFit);
        if (r.height > 0 && r.width > 0) {
            pr.x = r.x;
            pr.y = r.y;
            pr.width = r.width;
            pr.height = r.height;
            pr.packed = true;
        }
        out.push_back(pr);
    }
    return out;
}

std::array<float, 2> AtlasToolkit::Sobol2D(uint32_t index) {
    // Dimension 0: Van der Corput base 2
    uint32_t bits = index;
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    const float x = static_cast<float>(bits) * 2.3283064365386963e-10f;

    // Dimension 1: Sobol direction numbers (standard Bratley-Fox primitive polynomial x^2 + x + 1)
    uint32_t r = 0;
    uint32_t v = 1u << 31u;
    for (uint32_t i = index; i != 0; i >>= 1u) {
        if (i & 1u) r ^= v;
        v ^= v >> 1u;
    }
    const float y = static_cast<float>(r) * 2.3283064365386963e-10f;
    return {x, y};
}

} // namespace Pi
