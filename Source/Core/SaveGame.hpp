#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

struct SavedEntityTransform {
    std::string name;
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    std::array<float, 3> rotationDeg{0.0f, 0.0f, 0.0f};
    std::array<float, 3> scale{1.0f, 1.0f, 1.0f};
    bool visible = true;
};

class SaveGame {
public:
    static void SetAppName(const std::string& appName);
    static void SetOverrideDirectory(const std::string& dirPath);
    static std::string GetSavesDirectory();

    void Clear();

    void SetNumber(const std::string& key, double value);
    double GetNumber(const std::string& key, double fallback = 0.0) const;

    void SetString(const std::string& key, const std::string& value);
    std::string GetString(const std::string& key, const std::string& fallback = "") const;

    void SetBool(const std::string& key, bool value);
    bool GetBool(const std::string& key, bool fallback = false) const;

    void SetVec3(const std::string& key, const std::array<float, 3>& value);
    std::array<float, 3> GetVec3(const std::string& key, const std::array<float, 3>& fallback = {0.0f, 0.0f, 0.0f}) const;

    void CaptureEntityTransforms(const Scene& scene);
    uint32_t ApplyEntityTransforms(Scene& scene) const;
    const std::vector<SavedEntityTransform>& EntitySnapshots() const { return entitySnapshots_; }

    bool SaveSlot(const std::string& slotName, std::string& outError) const;
    bool LoadSlot(const std::string& slotName, std::string& outError);
    static bool SlotExists(const std::string& slotName);
    static bool DeleteSlot(const std::string& slotName);
    static std::vector<std::string> ListSlots();

private:
    static std::string SanitizeName(const std::string& name);
    static std::string SlotFilePath(const std::string& slotName);

    std::unordered_map<std::string, double> numbers_;
    std::unordered_map<std::string, std::string> strings_;
    std::unordered_map<std::string, bool> bools_;
    std::unordered_map<std::string, std::array<float, 3>> vec3s_;
    std::vector<SavedEntityTransform> entitySnapshots_;
};

} // namespace Pi
