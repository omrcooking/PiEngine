#pragma once

#include "Core/Scene.hpp"

namespace Pi {

class TimeOfDay {
public:
    static float ComputeNightFactor(float hours);
    static float ComputeEffectiveNightFactor(const LightingSettings& lighting);
    static void ApplyToLighting(LightingSettings& lighting, Scene* optionalScene = nullptr);
    static void Step(Scene& scene, float deltaTimeSec);
};

} // namespace Pi
