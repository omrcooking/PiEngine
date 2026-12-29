#include "Core/Parci.hpp"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>

namespace Pi {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

std::array<float, 3> RotateVec(const std::array<float, 3>& v, const std::array<float, 3>& rotDeg) {
    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
        rotDeg[0] * kDegToRad,
        rotDeg[1] * kDegToRad,
        rotDeg[2] * kDegToRad);
    const auto out = DirectX::XMVector3TransformNormal(DirectX::XMVectorSet(v[0], v[1], v[2], 0.0f), R);
    DirectX::XMFLOAT3 f{};
    DirectX::XMStoreFloat3(&f, out);
    return {f.x, f.y, f.z};
}

} // namespace

ParciEngine::ParciEngine() {
    particles_.reserve(2048);
}

float ParciEngine::Rand01() {
    // Fast deterministic xorshift32
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float ParciEngine::RandRange(float lo, float hi) {
    if (hi < lo) std::swap(lo, hi);
    return lo + (hi - lo) * Rand01();
}

void ParciEngine::ApplyPreset(ParciEmitterComponent& pc, ParciPreset preset) {
    pc.preset = preset;
    switch (preset) {
    case ParciPreset::Fire:
        pc.emitShape = ParciEmitShape::Cone;
        pc.particleShape = ParciParticleShape::SoftGlow;
        pc.shapeRadius = 0.42f;
        pc.coneAngleDeg = 22.0f;
        pc.emitRate = 95.0f;
        pc.burstCount = 50;
        pc.lifetimeMin = 0.55f;
        pc.lifetimeMax = 1.25f;
        pc.speedMin = 2.4f;
        pc.speedMax = 5.2f;
        pc.sizeStart = 0.48f;
        pc.sizeEnd = 1.35f;
        pc.colorStart = {2.45f, 0.72f, 0.12f, 0.85f};
        pc.colorEnd = {0.32f, 0.04f, 0.01f, 0.0f};
        pc.gravity = -2.8f;
        pc.drag = 0.75f;
        pc.turbulence = 2.4f;
        pc.bounce = 0.0f;
        pc.stretch = 0.0f;
        pc.additive = true;
        break;
    case ParciPreset::Smoke:
        pc.emitShape = ParciEmitShape::Sphere;
        pc.particleShape = ParciParticleShape::SmokePuff;
        pc.shapeRadius = 0.48f;
        pc.coneAngleDeg = 26.0f;
        pc.emitRate = 28.0f;
        pc.burstCount = 24;
        pc.lifetimeMin = 2.2f;
        pc.lifetimeMax = 3.8f;
        pc.speedMin = 1.2f;
        pc.speedMax = 2.4f;
        pc.sizeStart = 0.65f;
        pc.sizeEnd = 2.55f;
        pc.colorStart = {0.62f, 0.64f, 0.70f, 0.55f};
        pc.colorEnd = {0.26f, 0.28f, 0.32f, 0.0f};
        pc.gravity = -0.85f;
        pc.drag = 0.45f;
        pc.turbulence = 1.6f;
        pc.bounce = 0.0f;
        pc.stretch = 0.0f;
        pc.additive = false;
        break;
    case ParciPreset::Sparks:
        pc.emitShape = ParciEmitShape::Cone;
        pc.particleShape = ParciParticleShape::SparkStreak;
        pc.shapeRadius = 0.16f;
        pc.coneAngleDeg = 42.0f;
        pc.emitRate = 110.0f;
        pc.burstCount = 80;
        pc.lifetimeMin = 0.65f;
        pc.lifetimeMax = 1.45f;
        pc.speedMin = 6.0f;
        pc.speedMax = 11.5f;
        pc.sizeStart = 0.18f;
        pc.sizeEnd = 0.05f;
        pc.colorStart = {6.5f, 3.4f, 0.75f, 1.0f};
        pc.colorEnd = {1.8f, 0.22f, 0.04f, 0.0f};
        pc.gravity = 14.0f;
        pc.drag = 0.45f;
        pc.turbulence = 1.2f;
        pc.bounce = 0.62f;
        pc.stretch = 0.095f;
        pc.additive = true;
        break;
    case ParciPreset::Snow:
        pc.emitShape = ParciEmitShape::Box;
        pc.particleShape = ParciParticleShape::SoftGlow;
        pc.shapeRadius = 8.0f;
        pc.coneAngleDeg = 12.0f;
        pc.emitRate = 180.0f;
        pc.burstCount = 120;
        pc.lifetimeMin = 3.5f;
        pc.lifetimeMax = 6.5f;
        pc.speedMin = 0.2f;
        pc.speedMax = 0.9f;
        pc.sizeStart = 0.16f;
        pc.sizeEnd = 0.12f;
        pc.colorStart = {0.95f, 0.98f, 1.05f, 0.85f};
        pc.colorEnd = {0.85f, 0.92f, 1.0f, 0.0f};
        pc.gravity = 1.15f;
        pc.drag = 0.65f;
        pc.turbulence = 1.9f;
        pc.bounce = 0.0f;
        pc.stretch = 0.0f;
        pc.additive = false;
        break;
    case ParciPreset::MagicVortex:
        pc.emitShape = ParciEmitShape::Ring;
        pc.particleShape = ParciParticleShape::StarFlare;
        pc.shapeRadius = 1.15f;
        pc.coneAngleDeg = 18.0f;
        pc.emitRate = 95.0f;
        pc.burstCount = 70;
        pc.lifetimeMin = 1.2f;
        pc.lifetimeMax = 2.3f;
        pc.speedMin = 1.6f;
        pc.speedMax = 3.2f;
        pc.sizeStart = 0.42f;
        pc.sizeEnd = 0.08f;
        pc.colorStart = {0.45f, 2.4f, 4.8f, 0.95f};
        pc.colorEnd = {2.9f, 0.35f, 3.6f, 0.0f};
        pc.gravity = -0.6f;
        pc.drag = 0.55f;
        pc.turbulence = 3.4f;
        pc.bounce = 0.0f;
        pc.stretch = 0.0f;
        pc.additive = true;
        break;
    case ParciPreset::Explosion:
        pc.emitShape = ParciEmitShape::Sphere;
        pc.particleShape = ParciParticleShape::SoftGlow;
        pc.shapeRadius = 0.35f;
        pc.coneAngleDeg = 180.0f;
        pc.emitRate = 0.0f;
        pc.burstCount = 160;
        pc.lifetimeMin = 0.45f;
        pc.lifetimeMax = 1.65f;
        pc.speedMin = 3.5f;
        pc.speedMax = 14.0f;
        pc.sizeStart = 0.72f;
        pc.sizeEnd = 2.35f;
        pc.colorStart = {4.4f, 1.45f, 0.26f, 0.92f};
        pc.colorEnd = {0.16f, 0.10f, 0.09f, 0.0f};
        pc.gravity = 3.2f;
        pc.drag = 2.2f;
        pc.turbulence = 3.6f;
        pc.bounce = 0.25f;
        pc.stretch = 0.0f;
        pc.additive = true;
        break;
    case ParciPreset::Fountain:
        pc.emitShape = ParciEmitShape::Cone;
        pc.particleShape = ParciParticleShape::SoftGlow;
        pc.shapeRadius = 0.20f;
        pc.coneAngleDeg = 16.0f;
        pc.emitRate = 120.0f;
        pc.burstCount = 60;
        pc.lifetimeMin = 1.4f;
        pc.lifetimeMax = 2.0f;
        pc.speedMin = 6.2f;
        pc.speedMax = 8.4f;
        pc.sizeStart = 0.28f;
        pc.sizeEnd = 0.55f;
        pc.colorStart = {0.42f, 0.78f, 1.45f, 0.78f};
        pc.colorEnd = {0.72f, 0.90f, 1.25f, 0.0f};
        pc.gravity = 9.81f;
        pc.drag = 0.22f;
        pc.turbulence = 0.5f;
        pc.bounce = 0.45f;
        pc.stretch = 0.03f;
        pc.additive = false;
        break;
    case ParciPreset::Custom:
    default:
        break;
    }
}

void ParciEngine::EmitOne(const ParciSpawnDesc& desc) {
    if (particles_.size() >= kMaxParticles) {
        particles_.erase(particles_.begin());
    }
    ParciParticle p{};
    p.px = desc.position[0]; p.py = desc.position[1]; p.pz = desc.position[2];
    p.vx = desc.velocity[0]; p.vy = desc.velocity[1]; p.vz = desc.velocity[2];
    p.c0r = desc.colorStart[0]; p.c0g = desc.colorStart[1]; p.c0b = desc.colorStart[2]; p.c0a = desc.colorStart[3];
    p.c1r = desc.colorEnd[0];   p.c1g = desc.colorEnd[1];   p.c1b = desc.colorEnd[2];   p.c1a = desc.colorEnd[3];
    p.size0 = std::max(0.01f, desc.sizeStart);
    p.size1 = std::max(0.01f, desc.sizeEnd);
    p.age = 0.0f;
    p.life = std::max(0.05f, desc.lifeSec);
    p.gravity = desc.gravity;
    p.drag = std::max(0.0f, desc.drag);
    p.turbulence = std::max(0.0f, desc.turbulence);
    p.bounce = std::clamp(desc.bounce, 0.0f, 0.98f);
    p.stretch = std::max(0.0f, desc.stretch);
    p.angle = RandRange(0.0f, 2.0f * kPi);
    p.rotSpeed = desc.rotSpeed;
    p.additive = desc.additive;
    p.shape = static_cast<uint8_t>(desc.shape);
    particles_.push_back(p);
}

void ParciEngine::EmitFromEntity(const Entity& entity, const TransformComponent* worldTransformOverride) {
    const TransformComponent& tf = worldTransformOverride ? *worldTransformOverride : entity.transform;
    const ParciEmitterComponent& pc = entity.parci;
    const float r = std::max(0.0f, pc.shapeRadius);

    std::array<float, 3> localPos{0.0f, 0.0f, 0.0f};
    std::array<float, 3> localDir{0.0f, 1.0f, 0.0f};

    switch (pc.emitShape) {
    case ParciEmitShape::Point:
        localPos = {0.0f, 0.0f, 0.0f};
        localDir = {RandRange(-0.2f, 0.2f), 1.0f, RandRange(-0.2f, 0.2f)};
        break;
    case ParciEmitShape::Sphere: {
        const float u = RandRange(-1.0f, 1.0f);
        const float theta = RandRange(0.0f, 2.0f * kPi);
        const float radXZ = std::sqrt(std::max(0.0f, 1.0f - u * u));
        const float rr = r * std::cbrt(Rand01());
        localDir = {radXZ * std::cos(theta), u, radXZ * std::sin(theta)};
        localPos = {localDir[0] * rr, localDir[1] * rr, localDir[2] * rr};
        break;
    }
    case ParciEmitShape::Box:
        localPos = {RandRange(-r, r), RandRange(-0.25f, 0.25f), RandRange(-r, r)};
        localDir = {RandRange(-0.15f, 0.15f), -1.0f, RandRange(-0.15f, 0.15f)};
        break;
    case ParciEmitShape::Cone: {
        const float coneRad = std::clamp(pc.coneAngleDeg, 0.0f, 89.0f) * kDegToRad;
        const float phi = RandRange(0.0f, 2.0f * kPi);
        const float cosA = RandRange(std::cos(coneRad), 1.0f);
        const float sinA = std::sqrt(std::max(0.0f, 1.0f - cosA * cosA));
        localDir = {sinA * std::cos(phi), cosA, sinA * std::sin(phi)};
        const float rr = r * std::sqrt(Rand01());
        localPos = {std::cos(phi) * rr, 0.0f, std::sin(phi) * rr};
        break;
    }
    case ParciEmitShape::Ring: {
        const float phi = RandRange(0.0f, 2.0f * kPi);
        localPos = {std::cos(phi) * r, 0.0f, std::sin(phi) * r};
        // Tangential swirl + upward lift for magic vortex feel
        localDir = {-std::sin(phi) * 0.85f, 0.65f, std::cos(phi) * 0.85f};
        break;
    }
    }

    const float dirLen = std::sqrt(localDir[0]*localDir[0] + localDir[1]*localDir[1] + localDir[2]*localDir[2]);
    if (dirLen > 1e-5f) {
        localDir[0] /= dirLen; localDir[1] /= dirLen; localDir[2] /= dirLen;
    }

    const float spd = RandRange(pc.speedMin, pc.speedMax);
    const std::array<float, 3> worldOff = RotateVec(localPos, tf.rotationDeg);
    const std::array<float, 3> worldDir = RotateVec(localDir, tf.rotationDeg);

    ParciSpawnDesc desc{};
    desc.position = {
        tf.position[0] + worldOff[0],
        tf.position[1] + worldOff[1],
        tf.position[2] + worldOff[2]
    };
    desc.velocity = {worldDir[0] * spd, worldDir[1] * spd, worldDir[2] * spd};
    desc.colorStart = pc.colorStart;
    desc.colorEnd = pc.colorEnd;
    desc.sizeStart = pc.sizeStart * RandRange(0.82f, 1.18f);
    desc.sizeEnd = pc.sizeEnd * RandRange(0.85f, 1.22f);
    desc.lifeSec = RandRange(pc.lifetimeMin, pc.lifetimeMax);
    desc.gravity = pc.gravity;
    desc.drag = pc.drag;
    desc.turbulence = pc.turbulence;
    desc.bounce = pc.bounce;
    desc.stretch = pc.stretch;
    desc.rotSpeed = (pc.particleShape == ParciParticleShape::SmokePuff)
        ? RandRange(-0.85f, 0.85f)
        : RandRange(-2.8f, 2.8f);
    desc.additive = pc.additive;
    desc.shape = pc.particleShape;
    EmitOne(desc);
}

void ParciEngine::TriggerBurst(const Entity& entity, uint32_t count) {
    const uint32_t n = std::min<uint32_t>(count, 1024);
    for (uint32_t i = 0; i < n; ++i) {
        EmitFromEntity(entity);
    }
    // For Explosions, also add an expanding horizontal HDR shockwave RingWave!
    if (entity.parci.preset == ParciPreset::Explosion) {
        ParciSpawnDesc ring{};
        ring.position = {entity.transform.position[0], std::max(0.12f, entity.transform.position[1]), entity.transform.position[2]};
        ring.velocity = {0.0f, 0.08f, 0.0f};
        ring.colorStart = {6.5f, 2.3f, 0.55f, 0.98f};
        ring.colorEnd = {1.4f, 0.32f, 0.08f, 0.0f};
        ring.sizeStart = 1.0f;
        ring.sizeEnd = 10.5f;
        ring.lifeSec = 0.85f;
        ring.additive = true;
        ring.shape = ParciParticleShape::RingWave;
        EmitOne(ring);
    }
}

void ParciEngine::Step(const Scene& scene, float dtSec, bool isPlaying) {
    dtSec = std::clamp(dtSec, 0.0005f, 0.05f);
    simTime_ += dtSec;
    if (simTime_ > 10000.0f) simTime_ -= 10000.0f;

    // 1. Emit new particles from enabled Parci emitter entities
    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id) || !e.parci.enabled) continue;
        if (!isPlaying && !e.parci.playInEditMode) continue;
        if (e.parci.emitRate <= 0.01f) continue;

        float& accum = emitAccum_[e.id];
        accum += e.parci.emitRate * dtSec;
        const int spawnCount = std::min(static_cast<int>(accum), 120);
        accum -= static_cast<float>(spawnCount);
        if (spawnCount > 0) {
            const TransformComponent worldTf = scene.ComputeWorldTransform(e.id);
            for (int i = 0; i < spawnCount; ++i) {
                EmitFromEntity(e, &worldTf);
            }
        }
    }

    // 2. Integrate active particles (curl-like turbulence + gravity + drag + ground bounce)
    size_t writeIdx = 0;
    for (size_t i = 0; i < particles_.size(); ++i) {
        ParciParticle p = particles_[i];
        p.age += dtSec;
        if (p.age >= p.life) continue;

        if (p.turbulence > 0.01f) {
            const float f = 0.65f;
            const float t = simTime_ * 1.45f;
            const float tx = std::sin(p.py * f + t) * std::cos(p.pz * f * 0.8f - t * 0.6f);
            const float ty = std::sin(p.pz * f + t * 1.1f) * 0.35f;
            const float tz = std::cos(p.px * f - t * 0.9f) * std::sin(p.py * f * 0.7f + t * 0.5f);
            p.vx += tx * p.turbulence * dtSec;
            p.vy += ty * p.turbulence * dtSec;
            p.vz += tz * p.turbulence * dtSec;
        }

        const float damp = std::max(0.0f, 1.0f - p.drag * dtSec);
        p.vx *= damp;
        p.vy = p.vy * damp - p.gravity * dtSec;
        p.vz *= damp;

        p.px += p.vx * dtSec;
        p.py += p.vy * dtSec;
        p.pz += p.vz * dtSec;
        p.angle += p.rotSpeed * dtSec;

        if (p.bounce > 0.01f && p.py < 0.03f && p.vy < 0.0f) {
            p.py = 0.03f;
            p.vy = -p.vy * p.bounce;
            p.vx *= 0.78f;
            p.vz *= 0.78f;
        }

        particles_[writeIdx++] = p;
    }
    particles_.resize(writeIdx);
}

void ParciEngine::BuildRenderBatches(
    const std::array<float, 3>& camPos,
    const std::array<float, 3>& camTgt,
    std::vector<ParciVertex>& outAlpha,
    std::vector<ParciVertex>& outAdditive) const {
    outAlpha.clear();
    outAdditive.clear();
    if (particles_.empty()) return;

    const DirectX::XMVECTOR fwd = DirectX::XMVector3Normalize(DirectX::XMVectorSet(
        camTgt[0] - camPos[0], camTgt[1] - camPos[1], camTgt[2] - camPos[2], 0.0f));
    DirectX::XMVECTOR upRef = DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    DirectX::XMVECTOR rightV = DirectX::XMVector3Cross(upRef, fwd);
    if (DirectX::XMVectorGetX(DirectX::XMVector3LengthSq(rightV)) < 1e-6f) {
        upRef = DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
        rightV = DirectX::XMVector3Cross(upRef, fwd);
    }
    rightV = DirectX::XMVector3Normalize(rightV);
    const DirectX::XMVECTOR upV = DirectX::XMVector3Cross(fwd, rightV);
    DirectX::XMFLOAT3 rBase{}, uBase{}, fBase{};
    DirectX::XMStoreFloat3(&rBase, rightV);
    DirectX::XMStoreFloat3(&uBase, upV);
    DirectX::XMStoreFloat3(&fBase, fwd);

    outAlpha.reserve(particles_.size() * 6);
    outAdditive.reserve(particles_.size() * 6);

    // Depth-sort alpha-blended particles back-to-front for artifact-free SmokePuff layering
    std::vector<size_t> alphaOrder;
    std::vector<size_t> addOrder;
    alphaOrder.reserve(particles_.size());
    addOrder.reserve(particles_.size());
    for (size_t i = 0; i < particles_.size(); ++i) {
        if (particles_[i].additive) addOrder.push_back(i);
        else alphaOrder.push_back(i);
    }
    auto distSqToCam = [&](size_t idx) {
        const auto& p = particles_[idx];
        const float dx = p.px - camPos[0], dy = p.py - camPos[1], dz = p.pz - camPos[2];
        return dx * dx + dy * dy + dz * dz;
    };
    std::sort(alphaOrder.begin(), alphaOrder.end(), [&](size_t a, size_t b) {
        return distSqToCam(a) > distSqToCam(b);
    });

    auto emitQuad = [&](const ParciParticle& p, std::vector<ParciVertex>& dst) {
        const float t = std::clamp(p.age / std::max(p.life, 0.001f), 0.0f, 1.0f);
        const float hs = 0.5f * (p.size0 + (p.size1 - p.size0) * t);
        const float cr = p.c0r + (p.c1r - p.c0r) * t;
        const float cg = p.c0g + (p.c1g - p.c0g) * t;
        const float cb = p.c0b + (p.c1b - p.c0b) * t;
        const float ca = p.c0a + (p.c1a - p.c0a) * t;
        const float sh = static_cast<float>(p.shape);

        float rx, ry, rz, ux, uy, uz;
        if (p.shape == static_cast<uint8_t>(ParciParticleShape::RingWave)) {
            // Orient shockwave rings flat along XZ plane so they sweep outward across the ground
            const float ca0 = std::cos(p.angle) * hs;
            const float sa0 = std::sin(p.angle) * hs;
            rx = ca0;  ry = 0.0f; rz = sa0;
            ux = -sa0; uy = 0.0f; uz = ca0;
        } else if (p.stretch > 0.005f) {
            const float spdSq = p.vx * p.vx + p.vy * p.vy + p.vz * p.vz;
            if (spdSq > 0.05f) {
                const float spd = std::sqrt(spdSq);
                const float ax = p.vx / spd, ay = p.vy / spd, az = p.vz / spd;
                // Side vector perpendicular to velocity & camera forward
                float sx = ay * fBase.z - az * fBase.y;
                float sy = az * fBase.x - ax * fBase.z;
                float sz = ax * fBase.y - ay * fBase.x;
                const float sl = std::sqrt(sx * sx + sy * sy + sz * sz);
                if (sl > 1e-4f) { sx /= sl; sy /= sl; sz /= sl; }
                else { sx = rBase.x; sy = rBase.y; sz = rBase.z; }
                const float stretchLen = std::max(hs, hs + spd * p.stretch);
                ux = ax * stretchLen; uy = ay * stretchLen; uz = az * stretchLen;
                rx = sx * hs; ry = sy * hs; rz = sz * hs;
            } else {
                rx = rBase.x * hs; ry = rBase.y * hs; rz = rBase.z * hs;
                ux = uBase.x * hs; uy = uBase.y * hs; uz = uBase.z * hs;
            }
        } else {
            const float ca0 = std::cos(p.angle) * hs;
            const float sa0 = std::sin(p.angle) * hs;
            rx = rBase.x * ca0 + uBase.x * sa0;
            ry = rBase.y * ca0 + uBase.y * sa0;
            rz = rBase.z * ca0 + uBase.z * sa0;
            ux = -rBase.x * sa0 + uBase.x * ca0;
            uy = -rBase.y * sa0 + uBase.y * ca0;
            uz = -rBase.z * sa0 + uBase.z * ca0;
        }

        const ParciVertex v0{p.px - rx + ux, p.py - ry + uy, p.pz - rz + uz, 0.0f, 0.0f, cr, cg, cb, ca, sh};
        const ParciVertex v1{p.px + rx + ux, p.py + ry + uy, p.pz + rz + uz, 1.0f, 0.0f, cr, cg, cb, ca, sh};
        const ParciVertex v2{p.px + rx - ux, p.py + ry - uy, p.pz + rz - uz, 1.0f, 1.0f, cr, cg, cb, ca, sh};
        const ParciVertex v3{p.px - rx - ux, p.py - ry - uy, p.pz - rz - uz, 0.0f, 1.0f, cr, cg, cb, ca, sh};

        dst.push_back(v0); dst.push_back(v1); dst.push_back(v2);
        dst.push_back(v0); dst.push_back(v2); dst.push_back(v3);
    };

    for (size_t idx : alphaOrder) emitQuad(particles_[idx], outAlpha);
    for (size_t idx : addOrder)   emitQuad(particles_[idx], outAdditive);
}

void ParciEngine::Clear() {
    particles_.clear();
    emitAccum_.clear();
}

} // namespace Pi
