#pragma once

#include <array>
#include <cstdint>

namespace Pi {

// Phase 2: Linearly Transformed Cosines (LTC) GGX lookup tables from selfshadow/ltc_code
// for physically based Rect / Area Light shading.
class AreaLightLtc {
public:
    static uint32_t TableSize();
    static std::array<float, 9> SampleMatrixGGX(float cosTheta, float roughness);
    static float SampleMagnitudeGGX(float cosTheta, float roughness);
};

} // namespace Pi
