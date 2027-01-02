#pragma once

#include "Core/Scene.hpp"

#include <string>

namespace Pi {

class MaterialAsset {
public:
    static bool SaveToFile(const MaterialComponent& mat, const std::string& filePath, std::string& outError);
    static bool LoadFromFileOrPak(MaterialComponent& outMat, const std::string& filePath, std::string& outError);
    static bool ApplyToEntity(Entity& entity, const std::string& filePath, std::string& outError);
    static void ValidateAndNormalize(MaterialComponent& mat);
    static MaterialComponent CreateDefaultMaterial();
};

} // namespace Pi
