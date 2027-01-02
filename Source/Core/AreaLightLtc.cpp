#include "Core/AreaLightLtc.hpp"

#include <algorithm>
#include <cmath>

namespace Pi {

namespace LtcInternal {
struct mat33 {
    double m[9];
};
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "ltc.inc"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
} // namespace LtcInternal

uint32_t AreaLightLtc::TableSize() {
    return static_cast<uint32_t>(LtcInternal::size);
}

std::array<float, 9> AreaLightLtc::SampleMatrixGGX(float cosTheta, float roughness) {
    const int n = LtcInternal::size;
    const float c = std::clamp(cosTheta, 0.0f, 1.0f);
    const float alpha = std::clamp(roughness * roughness, 0.001f, 1.0f);
    const int t = std::clamp(static_cast<int>(std::floor(std::sqrt(1.0f - c) * n)), 0, n - 1);
    const int a = std::clamp(static_cast<int>(std::floor(std::sqrt(alpha) * n)), 0, n - 1);
    const LtcInternal::mat33& m = LtcInternal::tabM[a + t * n];
    return {
        static_cast<float>(m.m[0]), static_cast<float>(m.m[1]), static_cast<float>(m.m[2]),
        static_cast<float>(m.m[3]), static_cast<float>(m.m[4]), static_cast<float>(m.m[5]),
        static_cast<float>(m.m[6]), static_cast<float>(m.m[7]), static_cast<float>(m.m[8])
    };
}

float AreaLightLtc::SampleMagnitudeGGX(float cosTheta, float roughness) {
    const int n = LtcInternal::size;
    const float c = std::clamp(cosTheta, 0.0f, 1.0f);
    const float alpha = std::clamp(roughness * roughness, 0.001f, 1.0f);
    const int t = std::clamp(static_cast<int>(std::floor(std::sqrt(1.0f - c) * n)), 0, n - 1);
    const int a = std::clamp(static_cast<int>(std::floor(std::sqrt(alpha) * n)), 0, n - 1);
    return static_cast<float>(LtcInternal::tabMagnitude[a + t * n]);
}

} // namespace Pi
