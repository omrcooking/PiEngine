#pragma once

#include "Core/InputSystem.hpp"
#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Pi {

struct CollisionEvent {
    uint32_t entityA = 0;
    uint32_t entityB = 0;
    float impactSpeed = 0.0f;
    bool isSensor = false;
};

struct RaycastHit {
    bool hit = false;
    uint32_t entityId = 0;
    float distance = 0.0f;
    std::array<float, 3> point{0.0f, 0.0f, 0.0f};
    std::array<float, 3> normal{0.0f, 1.0f, 0.0f};
};

struct VehicleTelemetry {
    bool valid = false;
    float speedKmh = 0.0f;
    float engineRpm = 0.0f;
    int gear = 0;
    int groundedWheels = 0;
};

class PhysicsWorld {
public:
    using CollisionCallback = std::function<void(const CollisionEvent&)>;

    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    bool Start(Scene& scene, std::string& outError);
    void Stop();
    void Step(Scene& scene, float deltaTimeSec, const InputSystem* input = nullptr);

    void SetGravity(const std::array<float, 3>& gravity);

    // Rigid body forces, torques, impulses, and velocities
    bool ApplyImpulse(uint32_t entityId, const std::array<float, 3>& impulse);
    bool ApplyAngularImpulse(uint32_t entityId, const std::array<float, 3>& impulse);
    bool ApplyForce(uint32_t entityId, const std::array<float, 3>& force);
    bool ApplyTorque(uint32_t entityId, const std::array<float, 3>& torque);
    bool SetLinearVelocity(uint32_t entityId, const std::array<float, 3>& vel);
    std::array<float, 3> GetLinearVelocity(uint32_t entityId) const;
    bool SetAngularVelocity(uint32_t entityId, const std::array<float, 3>& vel);
    std::array<float, 3> GetAngularVelocity(uint32_t entityId) const;

    // Wheeled Vehicle (NVIDIA PhysX 5 raycast suspension & tire controller)
    bool SetVehicleInput(uint32_t entityId, float throttle, float brake, float steer, bool handbrake);
    VehicleTelemetry GetVehicleTelemetry(uint32_t entityId) const;

    // Character Controller (NVIDIA PhysX 5 PxControllerManager / PxCapsuleController)
    bool SetCharacterInput(uint32_t entityId, const std::array<float, 2>& moveXZ, bool jump);
    bool IsCharacterGrounded(uint32_t entityId) const;

    // Soft Body (PBD/Verlet cloth grid colliding with NVIDIA PhysX 5 scene)
    uint32_t GetSoftBodyVertexCount(uint32_t entityId) const;
    bool GetSoftBodyVertexPosition(uint32_t entityId, uint32_t vertexIdx, std::array<float, 3>& outPos) const;

    // Ragdoll (NVIDIA PhysX 5 articulated 3-bone PxD6Joint chain)
    bool SpawnRagdoll(const std::array<float, 3>& origin);
    uint32_t RagdollCount() const;

    // Spatial Queries (RayCast, CollidePoint, OverlapSphere)
    RaycastHit Raycast(
        const std::array<float, 3>& origin,
        const std::array<float, 3>& direction,
        float maxDistance = 100.0f) const;
    std::vector<uint32_t> CollidePoint(const std::array<float, 3>& point) const;
    std::vector<uint32_t> OverlapSphere(const std::array<float, 3>& center, float radius) const;

    void SetCollisionCallback(CollisionCallback callback);

    bool IsRunning() const;
    uint32_t BodyCount() const;
    uint32_t ActiveBodyCount() const;
    uint32_t VehicleCount() const;
    uint32_t CharacterCount() const;
    uint32_t SoftBodyCount() const;
    uint32_t ConstraintCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
