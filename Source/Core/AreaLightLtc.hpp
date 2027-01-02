#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace Pi {

// Linearly Transformed Cosines (LTC) GGX lookup tables from selfshadow/ltc_code
// for physically based Rect / Area Light shading (shared across DX12 & Vulkan).
class AreaLightLtc {
public:
    static uint32_t TableSize();
    static std::array<float, 9> SampleMatrixGGX(float cosTheta, float roughness);
    static float SampleMagnitudeGGX(float cosTheta, float roughness);

    // Packs the N x N inverse LTC matrix into RGBA32F (m00, m02, m20, m22) for GPU upload.
    static void PackInverseMatrixLutRGBA32F(std::vector<float>& outRgba32f);

    // Evaluates the Heitz 2016 LTC form factor for a 4-corner quad light from shading point P.
    // Returns irradiance factor in [0, 1] scaled by the GGX LTC magnitude.
    static float EvaluateQuadFormFactor(
        const std::array<float, 3>& N,
        const std::array<float, 3>& V,
        const std::array<float, 3>& P,
        const std::array<std::array<float, 3>, 4>& corners,
        float roughness,
        bool twoSided = true);
};

} // namespace Pi
