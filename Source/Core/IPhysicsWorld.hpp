#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Pi {

class InputSystem;
class Scene;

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

// Backend-agnostic physics world interface (currently implemented solely by NVIDIA PhysX 5.13.0).
class IPhysicsWorld {
public:
    using CollisionCallback = std::function<void(const CollisionEvent&)>;

    virtual ~IPhysicsWorld() = default;

    virtual bool Start(Scene& scene, std::string& outError) = 0;
    virtual void Stop() = 0;
    virtual void Step(Scene& scene, float deltaTimeSec, const InputSystem* input = nullptr) = 0;
    virtual void SetGravity(const std::array<float, 3>& gravity) = 0;

    virtual bool ApplyImpulse(uint32_t entityId, const std::array<float, 3>& impulse) = 0;
    virtual bool ApplyAngularImpulse(uint32_t entityId, const std::array<float, 3>& impulse) = 0;
    virtual bool ApplyForce(uint32_t entityId, const std::array<float, 3>& force) = 0;
    virtual bool ApplyTorque(uint32_t entityId, const std::array<float, 3>& torque) = 0;
    virtual bool SetLinearVelocity(uint32_t entityId, const std::array<float, 3>& vel) = 0;
    virtual std::array<float, 3> GetLinearVelocity(uint32_t entityId) const = 0;
    virtual bool SetAngularVelocity(uint32_t entityId, const std::array<float, 3>& vel) = 0;
    virtual std::array<float, 3> GetAngularVelocity(uint32_t entityId) const = 0;

    virtual bool SetVehicleInput(uint32_t entityId, float throttle, float brake, float steer, bool handbrake) = 0;
    virtual VehicleTelemetry GetVehicleTelemetry(uint32_t entityId) const = 0;

    virtual bool SetCharacterInput(uint32_t entityId, const std::array<float, 2>& moveXZ, bool jump) = 0;
    virtual bool IsCharacterGrounded(uint32_t entityId) const = 0;

    virtual uint32_t GetSoftBodyVertexCount(uint32_t entityId) const = 0;
    virtual bool GetSoftBodyVertexPosition(uint32_t entityId, uint32_t vertexIdx, std::array<float, 3>& outPos) const = 0;

    virtual bool SpawnRagdoll(const std::array<float, 3>& origin) = 0;
    virtual uint32_t RagdollCount() const = 0;

    virtual RaycastHit Raycast(
        const std::array<float, 3>& origin,
        const std::array<float, 3>& direction,
        float maxDistance = 100.0f) const = 0;
    virtual std::vector<uint32_t> CollidePoint(const std::array<float, 3>& point) const = 0;
    virtual std::vector<uint32_t> OverlapSphere(const std::array<float, 3>& center, float radius) const = 0;

    virtual void SetCollisionCallback(CollisionCallback callback) = 0;

    virtual bool IsRunning() const = 0;
    virtual uint32_t BodyCount() const = 0;
    virtual uint32_t ActiveBodyCount() const = 0;
    virtual uint32_t VehicleCount() const = 0;
    virtual uint32_t CharacterCount() const = 0;
    virtual uint32_t SoftBodyCount() const = 0;
    virtual uint32_t ConstraintCount() const = 0;
};

} // namespace Pi
