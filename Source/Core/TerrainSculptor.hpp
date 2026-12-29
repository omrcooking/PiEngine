#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

enum class SculptBrushMode : uint8_t {
    Raise = 0,
    Lower = 1,
    Smooth = 2,
    Flatten = 3
};

struct TerrainSculptConfig {
    std::string objPath;
    std::string albedoPath;
    std::string heightmapPath;
    float halfExtent = 60.0f;
    float minY = 0.0f;
    float maxY = 22.0f;
    float waterLevel = 2.5f;
    uint32_t meshResolution = 96;
};

struct SculptStroke {
    SculptBrushMode mode = SculptBrushMode::Raise;
    float worldX = 0.0f;
    float worldZ = 0.0f;
    float radius = 8.0f;
    float strength = 3.0f;
    float targetHeight = 0.0f;
    bool useCenterHeightForFlatten = true;
};

class TerrainSculptor {
public:
    static bool ApplyStrokes(
        const TerrainSculptConfig& cfg,
        const std::vector<SculptStroke>& strokes,
        std::string& outError);

    static bool ApplyHydraulicErosion(
        const TerrainSculptConfig& cfg,
        uint32_t iterations,
        float inertia,
        float capacity,
        float erodeSpeed,
        float depositSpeed,
        float evaporation,
        uint32_t seed,
        std::string& outError);

    static bool ApplyThermalErosion(
        const TerrainSculptConfig& cfg,
        uint32_t iterations,
        float talusSlope,
        float strength,
        std::string& outError);

    static bool RaycastHeightmap(
        const std::string& heightmapPath,
        float halfExtent,
        float minY,
        float maxY,
        const std::array<float, 3>& rayOrigin,
        const std::array<float, 3>& rayDir,
        std::array<float, 3>& outHitPos);
};

} // namespace Pi
