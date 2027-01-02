#pragma once

#include "Core/IPhysicsWorld.hpp"
#include "Core/InputSystem.hpp"
#include "Core/Scene.hpp"

#include <memory>

namespace Pi {

class PhysicsWorld : public IPhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld() override;

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    bool Start(Scene& scene, std::string& outError) override;
    void Stop() override;
    void Step(Scene& scene, float deltaTimeSec, const InputSystem* input = nullptr) override;

    void SetGravity(const std::array<float, 3>& gravity) override;

    // Rigid body forces, torques, impulses, and velocities
    bool ApplyImpulse(uint32_t entityId, const std::array<float, 3>& impulse) override;
    bool ApplyAngularImpulse(uint32_t entityId, const std::array<float, 3>& impulse) override;
    bool ApplyForce(uint32_t entityId, const std::array<float, 3>& force) override;
    bool ApplyTorque(uint32_t entityId, const std::array<float, 3>& torque) override;
    bool SetLinearVelocity(uint32_t entityId, const std::array<float, 3>& vel) override;
    std::array<float, 3> GetLinearVelocity(uint32_t entityId) const override;
    bool SetAngularVelocity(uint32_t entityId, const std::array<float, 3>& vel) override;
    std::array<float, 3> GetAngularVelocity(uint32_t entityId) const override;

    // Wheeled Vehicle (NVIDIA PhysX 5 raycast suspension & tire controller)
    bool SetVehicleInput(uint32_t entityId, float throttle, float brake, float steer, bool handbrake) override;
    VehicleTelemetry GetVehicleTelemetry(uint32_t entityId) const override;

    // Character Controller (NVIDIA PhysX 5 PxControllerManager / PxCapsuleController)
    bool SetCharacterInput(uint32_t entityId, const std::array<float, 2>& moveXZ, bool jump) override;
    bool IsCharacterGrounded(uint32_t entityId) const override;

    // Soft Body (PBD/Verlet cloth grid colliding with NVIDIA PhysX 5 scene)
    uint32_t GetSoftBodyVertexCount(uint32_t entityId) const override;
    bool GetSoftBodyVertexPosition(uint32_t entityId, uint32_t vertexIdx, std::array<float, 3>& outPos) const override;

    // Ragdoll (NVIDIA PhysX 5 articulated 3-bone PxD6Joint chain)
    bool SpawnRagdoll(const std::array<float, 3>& origin) override;
    uint32_t RagdollCount() const override;

    // Spatial Queries (RayCast, CollidePoint, OverlapSphere)
    RaycastHit Raycast(
        const std::array<float, 3>& origin,
        const std::array<float, 3>& direction,
        float maxDistance = 100.0f) const override;
    std::vector<uint32_t> CollidePoint(const std::array<float, 3>& point) const override;
    std::vector<uint32_t> OverlapSphere(const std::array<float, 3>& center, float radius) const override;

    void SetCollisionCallback(CollisionCallback callback) override;

    bool IsRunning() const override;
    uint32_t BodyCount() const override;
    uint32_t ActiveBodyCount() const override;
    uint32_t VehicleCount() const override;
    uint32_t CharacterCount() const override;
    uint32_t SoftBodyCount() const override;
    uint32_t ConstraintCount() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
