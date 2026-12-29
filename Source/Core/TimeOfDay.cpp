#include "Core/TimeOfDay.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace Pi {

namespace {

constexpr float kPi = 3.14159265358979323846f;

std::array<float, 3> Lerp3(const std::array<float, 3>& a, const std::array<float, 3>& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

float Lerp(float a, float b, float t) {
    return a + (b - a) * std::clamp(t, 0.0f, 1.0f);
}

struct Key {
    float hour;
    std::array<float, 3> sunCol;
    float sunInt;
    float ambient;
    std::array<float, 3> bg;
    float shaft;
    float temp;
    float exposure;
};

static constexpr Key kKeys[]{
    {0.0f,  {0.58f, 0.70f, 0.98f}, 0.55f, 0.20f, {0.025f, 0.038f, 0.080f}, 0.04f, -0.28f, 1.15f},
    {5.0f,  {0.62f, 0.72f, 0.96f}, 0.60f, 0.22f, {0.040f, 0.055f, 0.110f}, 0.05f, -0.20f, 1.10f},
    {6.3f,  {1.00f, 0.68f, 0.42f}, 2.15f, 0.28f, {0.18f,  0.14f,  0.18f},  0.34f,  0.22f, 1.02f},
    {8.0f,  {1.00f, 0.90f, 0.76f}, 2.85f, 0.34f, {0.14f,  0.20f,  0.30f},  0.20f,  0.08f, 1.00f},
    {13.0f, {1.00f, 0.97f, 0.92f}, 3.15f, 0.36f, {0.16f,  0.24f,  0.36f},  0.12f,  0.00f, 0.98f},
    {16.5f, {1.00f, 0.88f, 0.68f}, 2.95f, 0.34f, {0.18f,  0.20f,  0.28f},  0.24f,  0.14f, 1.00f},
    {17.8f, {1.00f, 0.52f, 0.24f}, 2.55f, 0.26f, {0.26f,  0.13f,  0.14f},  0.42f,  0.34f, 1.05f},
    {19.1f, {0.72f, 0.56f, 0.78f}, 0.85f, 0.22f, {0.06f,  0.06f,  0.14f},  0.10f, -0.18f, 1.12f},
    {20.5f, {0.58f, 0.70f, 0.98f}, 0.55f, 0.20f, {0.025f, 0.038f, 0.080f}, 0.04f, -0.28f, 1.15f},
    {24.0f, {0.58f, 0.70f, 0.98f}, 0.55f, 0.20f, {0.025f, 0.038f, 0.080f}, 0.04f, -0.28f, 1.15f},
};

} // namespace

float TimeOfDay::ComputeNightFactor(float hours) {
    if (!std::isfinite(hours)) return 0.0f;
    float h = hours - std::floor(hours / 24.0f) * 24.0f;
    auto smooth01 = [](float edge0, float edge1, float x) {
        const float t = std::clamp((x - edge0) / std::max(1e-5f, edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    if (h >= 6.8f && h <= 18.2f) return 0.0f;
    if (h > 18.2f && h < 20.2f) return smooth01(18.2f, 20.2f, h);
    if (h > 4.8f && h < 6.8f) return 1.0f - smooth01(4.8f, 6.8f, h);
    return 1.0f;
}

float TimeOfDay::ComputeEffectiveNightFactor(const LightingSettings& lighting) {
    const float todNight = ComputeNightFactor(lighting.timeOfDayHours);
    if (lighting.dayCycleEnabled) {
        return todNight;
    }
    const float intNight = std::clamp((1.15f - lighting.sunIntensity) / 0.55f, 0.0f, 1.0f);
    return std::max(todNight * intNight, intNight);
}

void TimeOfDay::ApplyToLighting(LightingSettings& l, Scene* optionalScene) {
    if (!std::isfinite(l.timeOfDayHours)) l.timeOfDayHours = 12.0f;
    float h = l.timeOfDayHours - std::floor(l.timeOfDayHours / 24.0f) * 24.0f;
    l.timeOfDayHours = h;

    constexpr size_t kCount = sizeof(kKeys) / sizeof(kKeys[0]);
    size_t idx = 0;
    while (idx + 1 < kCount && h > kKeys[idx + 1].hour) {
        ++idx;
    }
    const Key& a = kKeys[idx];
    const Key& b = kKeys[std::min(idx + 1, kCount - 1)];
    const float span = std::max(0.001f, b.hour - a.hour);
    const float t = (b.hour > a.hour) ? ((h - a.hour) / span) : 0.0f;
    const float st = t * t * (3.0f - 2.0f * t);

    const float phase = ((h - 6.0f) / 24.0f) * 2.0f * kPi;
    const float rawSunElev = std::sin(phase) * 72.0f;
    // During night, lift the moon gently above the horizon so silhouettes & specular water glints stay readable.
    const float effectiveElev = (rawSunElev >= 4.0f) ? rawSunElev : std::max(14.0f, 22.0f + (-rawSunElev) * 0.25f);
    const float azim = -90.0f + (h / 24.0f) * 360.0f;

    l.sunElevationDeg = effectiveElev;
    l.sunAzimuthDeg = azim;
    l.sunColor = Lerp3(a.sunCol, b.sunCol, st);
    l.sunIntensity = Lerp(a.sunInt, b.sunInt, st);
    l.ambientIntensity = Lerp(a.ambient, b.ambient, st);
    l.backgroundColor = Lerp3(a.bg, b.bg, st);
    l.sunShaftIntensity = Lerp(a.shaft, b.shaft, st);
    l.colorTemperature = Lerp(a.temp, b.temp, st);
    l.exposure = Lerp(a.exposure, b.exposure, st);

    if (optionalScene) {
        for (Entity& e : optionalScene->EntitiesMutable()) {
            if (e.light.enabled && e.light.type == LightType::Directional) {
                e.transform.rotationDeg[0] = std::max(8.0f, effectiveElev);
                e.transform.rotationDeg[1] = azim;
                e.light.color = l.sunColor;
                e.light.intensity = l.sunIntensity;
            }
        }
    }
}

void TimeOfDay::Step(Scene& scene, float deltaTimeSec) {
    if (!scene.Lighting().dayCycleEnabled || deltaTimeSec <= 0.0f) return;
    scene.Lighting().timeOfDayHours += scene.Lighting().dayCycleSpeed * deltaTimeSec;
    ApplyToLighting(scene.Lighting(), &scene);
}

} // namespace Pi
