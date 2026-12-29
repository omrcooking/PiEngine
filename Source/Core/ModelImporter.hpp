#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace Pi {

struct ImportedSubPart {
    std::string name;
    std::string meshPath;
    std::string albedoPath;
    std::string normalPath;
    std::string roughnessPath;
    std::string aoPath;
    std::array<float, 3> baseColor{1.0f, 1.0f, 1.0f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    bool hasMaterialValues = false;
};

struct ImportedModelInfo {
    std::string modelPath;
    std::vector<std::string> allModelPaths;
    std::string displayName;
    std::string extractedDir;
    size_t extractedFileCount = 0;
    std::string albedoPath;
    std::string normalPath;
    std::string roughnessPath;
    std::string aoPath;
    std::array<float, 3> baseColor{1.0f, 1.0f, 1.0f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    bool hasMaterialValues = false;
    std::vector<ImportedSubPart> subParts;
};

class ModelImporter {
public:
    static bool IsModelExtension(const std::string& extLower);
    static bool IsArchiveExtension(const std::string& extLower);
    static bool IsImageExtension(const std::string& extLower);

    static bool PrepareModelImport(
        const std::string& inputPath,
        const std::string& projectDir,
        ImportedModelInfo& outInfo,
        std::string& outError);
};

} // namespace Pi
