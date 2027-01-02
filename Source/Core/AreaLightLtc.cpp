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

namespace {

using Vec3 = std::array<float, 3>;

inline float Dot3(const Vec3& a, const Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

inline Vec3 Cross3(const Vec3& a, const Vec3& b) {
    return {
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0]
    };
}

inline Vec3 Sub3(const Vec3& a, const Vec3& b) {
    return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
}

inline Vec3 Normalize3(const Vec3& v) {
    const float len = std::sqrt(Dot3(v, v));
    if (len < 1e-6f) return { 0.0f, 0.0f, 1.0f };
    return { v[0] / len, v[1] / len, v[2] / len };
}

inline Vec3 MulMat3Vec3(const std::array<float, 9>& m, const Vec3& v) {
    return {
        m[0] * v[0] + m[1] * v[1] + m[2] * v[2],
        m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
        m[6] * v[0] + m[7] * v[1] + m[8] * v[2]
    };
}

inline float IntegrateEdge(const Vec3& v1, const Vec3& v2) {
    const float x = std::clamp(Dot3(v1, v2), -1.0f, 1.0f);
    const float theta = std::acos(x);
    if (theta < 1e-5f) return 0.0f;
    const float s = std::sin(theta);
    if (std::abs(s) < 1e-6f) return 0.0f;
    return Cross3(v1, v2)[2] * (theta / s);
}

inline bool InvertMat3(const std::array<float, 9>& m, std::array<float, 9>& outInv) {
    const float c00 =  (m[4] * m[8] - m[5] * m[7]);
    const float c01 = -(m[3] * m[8] - m[5] * m[6]);
    const float c02 =  (m[3] * m[7] - m[4] * m[6]);
    const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
    if (std::abs(det) < 1e-7f) return false;
    const float invDet = 1.0f / det;
    outInv = {
        c00 * invDet,
        -(m[1] * m[8] - m[2] * m[7]) * invDet,
         (m[1] * m[5] - m[2] * m[4]) * invDet,
        c01 * invDet,
         (m[0] * m[8] - m[2] * m[6]) * invDet,
        -(m[0] * m[5] - m[2] * m[3]) * invDet,
        c02 * invDet,
        -(m[0] * m[7] - m[1] * m[6]) * invDet,
         (m[0] * m[4] - m[1] * m[3]) * invDet
    };
    return true;
}

} // namespace

void AreaLightLtc::PackInverseMatrixLutRGBA32F(std::vector<float>& outRgba32f) {
    const int n = LtcInternal::size;
    outRgba32f.resize(static_cast<size_t>(n) * static_cast<size_t>(n) * 4u);
    for (int t = 0; t < n; ++t) {
        for (int a = 0; a < n; ++a) {
            const LtcInternal::mat33& m = LtcInternal::tabM[a + t * n];
            const std::array<float, 9> mf{
                static_cast<float>(m.m[0]), static_cast<float>(m.m[1]), static_cast<float>(m.m[2]),
                static_cast<float>(m.m[3]), static_cast<float>(m.m[4]), static_cast<float>(m.m[5]),
                static_cast<float>(m.m[6]), static_cast<float>(m.m[7]), static_cast<float>(m.m[8])
            };
            std::array<float, 9> inv{ 1,0,0, 0,1,0, 0,0,1 };
            InvertMat3(mf, inv);
            const size_t idx = (static_cast<size_t>(t) * static_cast<size_t>(n) + static_cast<size_t>(a)) * 4u;
            outRgba32f[idx + 0] = inv[0];
            outRgba32f[idx + 1] = inv[2];
            outRgba32f[idx + 2] = inv[6];
            outRgba32f[idx + 3] = inv[8];
        }
    }
}

float AreaLightLtc::EvaluateQuadFormFactor(
    const Vec3& N,
    const Vec3& V,
    const Vec3& P,
    const std::array<Vec3, 4>& corners,
    float roughness,
    bool twoSided) {
    const Vec3 nrm = Normalize3(N);
    const Vec3 view = Normalize3(V);
    const float ndotv = std::clamp(Dot3(nrm, view), 0.0f, 1.0f);

    // Build orthonormal tangent basis aligned to the view plane.
    Vec3 T1 = { view[0] - nrm[0] * Dot3(view, nrm),
                view[1] - nrm[1] * Dot3(view, nrm),
                view[2] - nrm[2] * Dot3(view, nrm) };
    if (Dot3(T1, T1) < 1e-8f) {
        T1 = (std::abs(nrm[0]) < 0.9f) ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 1.0f, 0.0f };
        const float d = Dot3(T1, nrm);
        T1 = { T1[0] - nrm[0] * d, T1[1] - nrm[1] * d, T1[2] - nrm[2] * d };
    }
    T1 = Normalize3(T1);
    const Vec3 T2 = Cross3(nrm, T1);

    // Invert GGX LTC matrix.
    const auto M = SampleMatrixGGX(ndotv, roughness);
    std::array<float, 9> Minv{ 1,0,0, 0,1,0, 0,0,1 };
    if (!InvertMat3(M, Minv)) return 0.0f;

    // Transform quad corners into local tangent frame, then cosine-hemisphere via Minv.
    std::array<Vec3, 4> L;
    for (int i = 0; i < 4; ++i) {
        const Vec3 d = Sub3(corners[i], P);
        const Vec3 local{ Dot3(d, T1), Dot3(d, T2), Dot3(d, nrm) };
        L[i] = Normalize3(MulMat3Vec3(Minv, local));
    }

    // Sum signed edge integrals over the transformed spherical quad.
    float sum = 0.0f;
    sum += IntegrateEdge(L[0], L[1]);
    sum += IntegrateEdge(L[1], L[2]);
    sum += IntegrateEdge(L[2], L[3]);
    sum += IntegrateEdge(L[3], L[0]);

    constexpr float kInvTwoPi = 0.15915494309189535f;
    const float raw = twoSided ? std::abs(sum) : std::max(0.0f, -sum);
    const float mag = SampleMagnitudeGGX(ndotv, roughness);
    return std::clamp(raw * kInvTwoPi * mag, 0.0f, 1.0f);
}

} // namespace Pi
