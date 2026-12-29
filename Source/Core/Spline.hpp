#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Pi {

class SplineEvaluator {
public:
    static std::array<float, 3> EvaluatePoint(const SplineComponent& spline, float t01);
    static std::array<float, 3> EvaluateTangent(const SplineComponent& spline, float t01);
    static float ApproximateLength(const SplineComponent& spline, int samplesPerSeg = 12);
    static std::vector<std::array<float, 3>> SamplePolyline(const SplineComponent& spline, int samplesPerSeg = 12);
};

class SplineRunner {
public:
    void Reset();
    void Step(Scene& scene, float deltaTimeSec);

private:
    struct State {
        float t01 = 0.0f;
        float direction = 1.0f;
    };
    std::unordered_map<uint32_t, State> states_;
};

} // namespace Pi
