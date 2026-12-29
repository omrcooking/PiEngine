#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Pi {

// Parci GPU vertex format (40 bytes)
struct ParciVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
    float shape; // 0=SoftGlow, 1=SmokePuff, 2=SparkStreak, 3=RingWave, 4=StarFlare
};

struct ParciSpawnDesc {
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    std::array<float, 3> velocity{0.0f, 1.0f, 0.0f};
    std::array<float, 4> colorStart{3.0f, 1.1f, 0.2f, 1.0f};
    std::array<float, 4> colorEnd{0.3f, 0.1f, 0.05f, 0.0f};
    float sizeStart = 0.25f;
    float sizeEnd = 0.9f;
    float lifeSec = 0.8f;
    float gravity = 0.0f;
    float drag = 1.0f;
    float turbulence = 0.0f;
    float bounce = 0.0f;
    float stretch = 0.0f;
    float rotSpeed = 0.0f;
    bool additive = false;
    ParciParticleShape shape = ParciParticleShape::SoftGlow;
};

struct ParciParticle {
    float px, py, pz;
    float vx, vy, vz;
    float c0r, c0g, c0b, c0a;
    float c1r, c1g, c1b, c1a;
    float size0, size1;
    float age, life;
    float gravity, drag;
    float turbulence;
    float bounce;
    float stretch;
    float angle, rotSpeed;
    bool additive;
    uint8_t shape;
};

class ParciEngine {
public:
    static constexpr uint32_t kMaxParticles = 16384;
    static constexpr uint32_t kMaxVertices = kMaxParticles * 6;

    ParciEngine();

    static void ApplyPreset(ParciEmitterComponent& comp, ParciPreset preset);

    void EmitOne(const ParciSpawnDesc& desc);
    void TriggerBurst(const Entity& entity, uint32_t count);
    void Step(const Scene& scene, float dtSec, bool isPlaying);

    void BuildRenderBatches(
        const std::array<float, 3>& camPos,
        const std::array<float, 3>& camTgt,
        std::vector<ParciVertex>& outAlpha,
        std::vector<ParciVertex>& outAdditive) const;

    void Clear();
    uint32_t ActiveCount() const { return static_cast<uint32_t>(particles_.size()); }

private:
    void EmitFromEntity(const Entity& entity, const TransformComponent* worldTransformOverride = nullptr);
    float Rand01();
    float RandRange(float lo, float hi);

    std::vector<ParciParticle> particles_;
    std::unordered_map<uint32_t, float> emitAccum_;
    uint32_t rngState_ = 0x51A7C3E9u;
    float simTime_ = 0.0f;
};

} // namespace Pi
