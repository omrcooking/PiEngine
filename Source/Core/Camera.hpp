#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>

namespace Pi {

class Camera {
public:
    Camera();

    void Reset();
    void Orbit(float deltaYawDeg, float deltaPitchDeg);
    void FlyLook(float deltaYawDeg, float deltaPitchDeg);
    void Pan(float deltaRight, float deltaUp);
    void Zoom(float delta);
    void MoveLocal(float forward, float right, float up);
    void FocusOn(const std::array<float, 3>& target, float distance = 4.2f);
    void LookAtPoint(const std::array<float, 3>& worldTarget);

    // Computes LH RollPitchYaw Euler degrees (pitch, yaw, 0) pointing +Z from fromPos toward toPos.
    static std::array<float, 3> ComputeLookAtEulerDeg(
        const std::array<float, 3>& fromPos,
        const std::array<float, 3>& toPos);

    // Updates rotationDeg of all CameraMode::LookAt entities in the scene to face their target world positions.
    static void SyncLookAtEntities(Scene& scene);

    void SetFovDeg(float fovDeg);
    void SetClipPlanes(float nearPlane, float farPlane);

    // Direct world-space placement used by FollowChase / FirstPerson / LookAt runtime cameras.
    void SetDirectPose(const std::array<float, 3>& position, const std::array<float, 3>& target);
    void ClearDirectPose();
    bool IsUsingDirectPose() const { return useDirectPose_; }

    // Trauma-based multi-frequency camera shake (never drifts base pose).
    void AddShake(float trauma, float frequency = 22.0f, float durationSec = 0.6f);
    void StepShake(float deltaTimeSec);
    void ClearShake();

    // Evaluates a CameraComponent against the scene (smooth chase / first person / look-at).
    bool UpdateFromComponent(
        const Scene& scene,
        const Entity& cameraEntity,
        float deltaTimeSec);

    std::array<float, 3> GetPosition() const;
    std::array<float, 3> GetTarget() const {
        return {target_[0] + shakeTgtOffset_[0], target_[1] + shakeTgtOffset_[1], target_[2] + shakeTgtOffset_[2]};
    }
    std::array<float, 3> GetForward() const;
    std::array<float, 3> GetRight() const;
    std::array<float, 3> GetUp() const;

    float GetFovDeg() const { return fovDeg_; }
    float GetNearPlane() const { return nearPlane_; }
    float GetFarPlane() const { return farPlane_; }
    float GetDistance() const { return distance_; }

    // Returns entity ID hit by normalized screen ray (screenX/Y in pixels), or 0 if none.
    uint32_t PickEntity(const Scene& scene, float screenX, float screenY, float width, float height) const;

private:
    std::array<float, 3> target_{0.0f, 0.5f, 0.0f};
    std::array<float, 3> directPosition_{0.0f, 3.0f, -8.0f};
    bool useDirectPose_ = false;
    float yawDeg_ = -36.0f;
    float pitchDeg_ = 26.0f;
    float distance_ = 6.2f;
    float fovDeg_ = 52.0f;
    float nearPlane_ = 0.1f;
    float farPlane_ = 200.0f;
    float shakeTrauma_ = 0.0f;
    float shakeDecay_ = 1.6f;
    float shakeFreq_ = 22.0f;
    float shakeTime_ = 0.0f;
    std::array<float, 3> shakePosOffset_{0.0f, 0.0f, 0.0f};
    std::array<float, 3> shakeTgtOffset_{0.0f, 0.0f, 0.0f};
};

} // namespace Pi
