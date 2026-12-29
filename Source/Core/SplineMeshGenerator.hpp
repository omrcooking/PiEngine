#pragma once

#include "Core/Scene.hpp"

#include <cstdint>
#include <string>

namespace Pi {

enum class SplineMeshProfile : uint8_t {
    Road = 0,
    Bridge = 1,
    StoneWall = 2,
    DirtTrail = 3
};

struct SplineMeshParams {
    std::string name = "SplineMesh";
    SplineMeshProfile profile = SplineMeshProfile::Road;
    float width = 5.0f;
    float thickness = 0.45f;
    int samplesPerSegment = 14;
    bool conformToTerrain = true;
    std::string heightmapPath;
    float heightmapHalfExtent = 60.0f;
    float heightMinY = 0.0f;
    float heightMaxY = 24.0f;
    float heightOffset = 0.08f;
    float uvTileLength = 4.0f;
};

struct SplineMeshResult {
    std::string meshObjPath;
    std::string albedoPngPath;
    uint32_t vertexCount = 0;
    uint32_t triangleCount = 0;
    float pathLength = 0.0f;
};

class SplineMeshGenerator {
public:
    static bool GenerateAndSave(
        const SplineComponent& spline,
        const SplineMeshParams& params,
        const std::string& outputDir,
        SplineMeshResult& outResult,
        std::string& outError);
};

} // namespace Pi
