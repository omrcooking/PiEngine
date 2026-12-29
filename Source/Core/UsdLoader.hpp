#pragma once

#include "Core/Mesh.hpp"
#include "Core/Scene.hpp"

#include <cstdint>
#include <string>

namespace Pi {

class UsdLoader {
public:
    static bool IsAvailable();
    static std::string GetSdkVersion();
    static bool LoadMesh(const std::string& filePath, MeshData& outMesh, std::string& outError);
    static bool ImportStageIntoScene(
        const std::string& filePath,
        Scene& scene,
        const std::string& meshExportDir,
        uint32_t& outCreatedCount,
        std::string& outError);
    static bool ExportSceneToUsd(
        const Scene& scene,
        const std::string& filePath,
        std::string& outError);
};

} // namespace Pi
