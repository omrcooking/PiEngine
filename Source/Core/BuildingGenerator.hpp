#pragma once

#include <cstdint>
#include <string>

namespace Pi {

enum class BuildingStyle : uint8_t {
    AlpineCabin = 0,
    Watchtower = 1,
    StoneArch = 2,
    ModernWarehouse = 3
};

struct BuildingParams {
    std::string name = "Building";
    BuildingStyle style = BuildingStyle::AlpineCabin;
    float width = 7.0f;
    float depth = 6.0f;
    float height = 4.2f;
    uint32_t seed = 42u;
};

struct BuildingResult {
    std::string meshObjPath;
    std::string albedoPngPath;
    uint32_t vertexCount = 0;
    uint32_t triangleCount = 0;
};

class BuildingGenerator {
public:
    static bool GenerateAndSave(
        const BuildingParams& params,
        const std::string& outputDir,
        BuildingResult& outResult,
        std::string& outError);
};

} // namespace Pi
