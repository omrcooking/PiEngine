#pragma once

#include <cstdint>
#include <string>

namespace Pi {

struct TerrainParams {
    std::string name = "ProceduralTerrain";
    float sizeX = 120.0f;
    float sizeZ = 120.0f;
    uint32_t resolution = 96;
    float maxHeight = 22.0f;
    float frequency = 0.022f;
    int octaves = 5;
    float ridgeWeight = 0.35f;
    float waterLevel = 2.5f;
    uint32_t seed = 1337u;
};

struct TerrainResult {
    std::string meshObjPath;
    std::string albedoPngPath;
    std::string heightmapPngPath;
    uint32_t vertexCount = 0;
    uint32_t triangleCount = 0;
};

class TerrainGenerator {
public:
    static bool GenerateAndSave(
        const TerrainParams& params,
        const std::string& outputDir,
        TerrainResult& outResult,
        std::string& outError);
};

} // namespace Pi
