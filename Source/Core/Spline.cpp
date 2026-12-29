#include "Core/Spline.hpp"

#include <algorithm>
#include <cmath>

namespace Pi {

namespace {

constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

std::array<float, 3> CatmullRom(
    const std::array<float, 3>& p0,
    const std::array<float, 3>& p1,
    const std::array<float, 3>& p2,
    const std::array<float, 3>& p3,
    float s) {
    const float s2 = s * s;
    const float s3 = s2 * s;
    std::array<float, 3> out{};
    for (int i = 0; i < 3; ++i) {
        out[i] = 0.5f * ((2.0f * p1[i]) +
                         (-p0[i] + p2[i]) * s +
                         (2.0f * p0[i] - 5.0f * p1[i] + 4.0f * p2[i] - p3[i]) * s2 +
                         (-p0[i] + 3.0f * p1[i] - 3.0f * p2[i] + p3[i]) * s3);
    }
    return out;
}

int WrapIndex(int idx, int count) {
    const int r = idx % count;
    return r < 0 ? r + count : r;
}

std::array<float, 3> GetControlPoint(const std::vector<std::array<float, 3>>& pts, int idx, bool closed) {
    const int n = static_cast<int>(pts.size());
    if (closed) return pts[static_cast<size_t>(WrapIndex(idx, n))];
    return pts[static_cast<size_t>(std::clamp(idx, 0, n - 1))];
}

} // namespace

std::array<float, 3> SplineEvaluator::EvaluatePoint(const SplineComponent& spline, float t01) {
    const auto& pts = spline.points;
    if (pts.empty()) return {0.0f, 0.0f, 0.0f};
    if (pts.size() == 1) return pts[0];

    const int n = static_cast<int>(pts.size());
    const int segCount = spline.closedLoop ? n : (n - 1);
    const float u = spline.closedLoop
        ? (t01 - std::floor(t01)) * static_cast<float>(segCount)
        : std::clamp(t01, 0.0f, 1.0f) * static_cast<float>(segCount);

    int seg = static_cast<int>(std::floor(u));
    float localS = u - static_cast<float>(seg);
    if (!spline.closedLoop && seg >= segCount) {
        seg = segCount - 1;
        localS = 1.0f;
    }

    const auto p0 = GetControlPoint(pts, seg - 1, spline.closedLoop);
    const auto p1 = GetControlPoint(pts, seg,     spline.closedLoop);
    const auto p2 = GetControlPoint(pts, seg + 1, spline.closedLoop);
    const auto p3 = GetControlPoint(pts, seg + 2, spline.closedLoop);
    return CatmullRom(p0, p1, p2, p3, localS);
}

std::array<float, 3> SplineEvaluator::EvaluateTangent(const SplineComponent& spline, float t01) {
    if (spline.points.size() < 2) return {0.0f, 0.0f, 1.0f};
    constexpr float kEps = 0.002f;
    const float tA = spline.closedLoop ? (t01 - kEps) : std::max(0.0f, t01 - kEps);
    const float tB = spline.closedLoop ? (t01 + kEps) : std::min(1.0f, t01 + kEps);
    const auto a = EvaluatePoint(spline, tA);
    const auto b = EvaluatePoint(spline, tB);
    const float dx = b[0] - a[0];
    const float dy = b[1] - a[1];
    const float dz = b[2] - a[2];
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len <= 1e-6f) return {0.0f, 0.0f, 1.0f};
    return {dx / len, dy / len, dz / len};
}

float SplineEvaluator::ApproximateLength(const SplineComponent& spline, int samplesPerSeg) {
    const auto poly = SamplePolyline(spline, samplesPerSeg);
    if (poly.size() < 2) return 0.0f;
    float total = 0.0f;
    for (size_t i = 1; i < poly.size(); ++i) {
        const float dx = poly[i][0] - poly[i - 1][0];
        const float dy = poly[i][1] - poly[i - 1][1];
        const float dz = poly[i][2] - poly[i - 1][2];
        total += std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    return total;
}

std::vector<std::array<float, 3>> SplineEvaluator::SamplePolyline(const SplineComponent& spline, int samplesPerSeg) {
    std::vector<std::array<float, 3>> out;
    const int n = static_cast<int>(spline.points.size());
    if (n < 2) return out;
    const int segs = spline.closedLoop ? n : (n - 1);
    const int steps = std::max(1, segs * std::clamp(samplesPerSeg, 2, 32));
    out.reserve(static_cast<size_t>(steps) + 1u);
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        out.push_back(EvaluatePoint(spline, t));
    }
    return out;
}

void SplineRunner::Reset() {
    states_.clear();
}

void SplineRunner::Step(Scene& scene, float deltaTimeSec) {
    if (deltaTimeSec <= 0.0f) return;
    for (Entity& e : scene.EntitiesMutable()) {
        if (!e.spline.enabled || !e.spline.followInPlay || e.spline.points.size() < 2) continue;
        const float length = SplineEvaluator::ApproximateLength(e.spline, 10);
        if (length <= 0.01f) continue;

        State& st = states_[e.id];
        const float dtT = (e.spline.speed * deltaTimeSec) / length;
        st.t01 += dtT * st.direction;

        if (e.spline.closedLoop) {
            st.t01 -= std::floor(st.t01);
        } else if (e.spline.pingPong) {
            if (st.t01 >= 1.0f) { st.t01 = 1.0f; st.direction = -1.0f; }
            else if (st.t01 <= 0.0f) { st.t01 = 0.0f; st.direction = 1.0f; }
        } else {
            if (st.t01 >= 1.0f) st.t01 -= std::floor(st.t01);
            if (st.t01 < 0.0f) st.t01 = 0.0f;
        }

        e.transform.position = SplineEvaluator::EvaluatePoint(e.spline, st.t01);
        if (e.spline.orientToPath) {
            auto tan = SplineEvaluator::EvaluateTangent(e.spline, st.t01);
            if (st.direction < 0.0f) { tan[0] = -tan[0]; tan[1] = -tan[1]; tan[2] = -tan[2]; }
            const float yaw = std::atan2(tan[0], tan[2]) * kRadToDeg;
            const float pitch = -std::asin(std::clamp(tan[1], -1.0f, 1.0f)) * kRadToDeg;
            e.transform.rotationDeg[1] = yaw;
            e.transform.rotationDeg[0] = pitch;
        }
    }
}

} // namespace Pi
