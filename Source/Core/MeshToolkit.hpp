#pragma once

#include "Core/Mesh.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Pi {

struct MeshOptStats {
    size_t originalIndices = 0;
    size_t optimizedIndices = 0;
    size_t originalVertices = 0;
    size_t optimizedVertices = 0;
    float acmrBefore = 0.0f;
    float acmrAfter = 0.0f;
};

// Real Phase 1 wrappers backed by meshoptimizer, MikkTSpace, and SMOL-V.
class MeshToolkit {
public:
    // Optimizes vertex cache locality + vertex fetch using meshoptimizer.
    static bool OptimizeMesh(MeshData& mesh, MeshOptStats* outStats = nullptr);

    // Simplifies index buffer to targetIndexCount with bounded error using meshoptimizer.
    static bool SimplifyMesh(
        const MeshData& src,
        size_t targetIndexCount,
        float targetError,
        std::vector<uint32_t>& outIndices);

    // Generates per-vertex MikkTSpace tangents (xyz = tangent, w = bitangent sign).
    static bool GenerateTangents(
        const MeshData& mesh,
        std::vector<std::array<float, 4>>& outTangents);

    // Compresses / decompresses SPIR-V binaries using SMOL-V.
    static bool CompressSpirv(const std::vector<uint8_t>& spv, std::vector<uint8_t>& outSmolv);
    static bool DecompressSpirv(const std::vector<uint8_t>& smolv, std::vector<uint8_t>& outSpv);
};

} // namespace Pi
