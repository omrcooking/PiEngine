#pragma once

#include "Core/Scene.hpp"

#include <cstdint>
#include <string>

namespace Pi {

enum class ScatterPreset : uint8_t {
    Rocks = 0,
    PineTrees = 1,
    Crates = 2,
    CustomMesh = 3,
    Prefab = 4
};

const char* ScatterPresetName(ScatterPreset preset);

struct ScatterParams {
    std::string groupName = "ScatteredProps";
    ScatterPreset preset = ScatterPreset::PineTrees;
    std::string templatePath;     // .obj/.glb/.fbx/.gltf for CustomMesh, .piprefab for Prefab
    std::string outputDir;        // where procedural meshes/textures are written
    std::string heightmapPngPath; // optional terrain heightmap PNG for elevation & slope sampling
    float heightmapHalfExtent = 60.0f;
    float heightMinY = 0.0f;
    float heightMaxY = 24.0f;
    float areaHalfExtent = 54.0f;
    float baseY = 0.0f;
    uint32_t count = 30;
    float minSpacing = 6.0f;
    float maxSlope = 0.60f;
    float minHeightNorm = 0.0f;
    float maxHeightNorm = 0.72f;
    float scaleMin = 0.85f;
    float scaleMax = 1.35f;
    uint32_t seed = 2026;
    bool addPhysics = true;
    std::string tag;
};

struct ScatterResult {
    uint32_t groupEntityId = 0;
    uint32_t spawnedCount = 0;
    std::string generatedAssetPath;
};

class EnvironmentScatter {
public:
    static bool ScatterOnScene(
        Scene& scene,
        const ScatterParams& params,
        ScatterResult& outResult,
        std::string& outError);
};

} // namespace Pi
