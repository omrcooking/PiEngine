#pragma once

#include "Core/Mesh.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace Pi {

struct PackedRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool packed = false;
};

struct LightmapAtlasResult {
    uint32_t atlasWidth = 0;
    uint32_t atlasHeight = 0;
    std::vector<std::array<float, 2>> uv2; // 1 per output vertex
    std::vector<uint32_t> indices;
    uint32_t chartCount = 0;
};

// Phase 2 wrappers backed by xatlas, RectangleBinPack (MaxRects), and Sobol sequence.
class AtlasToolkit {
public:
    // Generates non-overlapping lightmap UV2 atlas using xatlas.
    static bool GenerateLightmapAtlas(const MeshData& mesh, LightmapAtlasResult& outAtlas);

    // Packs 2D rectangles into a bin of (binWidth x binHeight) using MaxRectsBinPack.
    static std::vector<PackedRect> PackRectangles(
        int binWidth,
        int binHeight,
        const std::vector<std::array<int, 2>>& sizes,
        bool allowRotate = false);

    // Generates a 2D low-discrepancy Sobol sample in [0, 1)^2 for RT/GI sampling.
    static std::array<float, 2> Sobol2D(uint32_t index);
};

} // namespace Pi
