#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

enum class CameraLookMode : uint8_t {
    InterpolatedTarget = 0,
    PathTangent = 1,
    TrackEntity = 2
};

struct CameraKeyframe {
    std::array<float, 3> position{0.0f, 3.0f, -8.0f};
    std::array<float, 3> target{0.0f, 0.5f, 0.0f};
    float fovDeg = 52.0f;
};

struct CameraPath {
    std::string name = "CameraPath";
    std::vector<CameraKeyframe> keyframes;
    CameraLookMode lookMode = CameraLookMode::InterpolatedTarget;
    std::string trackEntityName;
    bool closedLoop = false;
    bool easeInOut = true;
    float durationSec = 4.0f;

    bool Evaluate(
        float t01,
        const Scene* scene,
        std::array<float, 3>& outPos,
        std::array<float, 3>& outTarget,
        float& outFovDeg) const;

    std::vector<std::array<float, 3>> SampleCurve(int samplesPerSeg = 16) const;

    bool SaveToFile(const std::string& filePath, std::string& outError) const;
    bool LoadFromFile(const std::string& filePath, std::string& outError);
};

} // namespace Pi
