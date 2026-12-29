#pragma once

#include <cstdint>
#include <string>

namespace Pi {

enum class PbrTexturePreset : uint8_t {
    Brick = 0,
    Concrete = 1,
    Asphalt = 2,
    WoodPlanks = 3,
    Cobblestone = 4,
    SciFiPanels = 5,
    Marble = 6,
    GrassSoil = 7
};

const char* PbrTexturePresetName(PbrTexturePreset preset);

struct PbrTextureResult {
    std::string albedoPath;
    std::string normalPath;
    std::string roughnessPath;
    std::string aoPath;
    std::string pimatPath;
};

class PbrTextureGenerator {
public:
    static bool GenerateSet(
        PbrTexturePreset preset,
        const std::string& baseName,
        const std::string& outputDir,
        uint32_t resolution,
        uint32_t seed,
        PbrTextureResult& outResult,
        std::string& outError);
};

} // namespace Pi
