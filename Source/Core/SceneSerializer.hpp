#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace Pi {

class SceneSerializer {
public:
    static bool SaveToFile(const Scene& scene, const std::string& filePath, std::string& outError);
    static bool LoadFromFile(Scene& scene, const std::string& filePath, std::string& outError);

    static bool SavePrefab(const Scene& scene, uint32_t rootEntityId, const std::string& filePath, std::string& outError);
    static bool SpawnPrefab(Scene& scene, const std::string& filePath, const std::array<float, 3>& spawnPos, uint32_t& outRootId, std::string& outError);
};

} // namespace Pi
