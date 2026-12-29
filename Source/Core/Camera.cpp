#include "Core/Camera.hpp"
#include "Core/ModelLoader.hpp"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Pi {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

DirectX::XMMATRIX BuildEntityWorld(const TransformComponent& t) {
    const auto S = DirectX::XMMatrixScaling(t.scale[0], t.scale[1], t.scale[2]);
    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
        t.rotationDeg[0] * kDegToRad,
        t.rotationDeg[1] * kDegToRad,
        t.rotationDeg[2] * kDegToRad);
    const auto T = DirectX::XMMatrixTranslation(t.position[0], t.position[1], t.position[2]);
    return S * R * T;
}

const Entity* FindByName(const Scene& scene, const std::string& name) {
    if (name.empty()) return nullptr;
    for (const Entity& e : scene.Entities()) {
        if (e.name == name) return &e;
    }
    return nullptr;
}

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

std::array<float, 3> LerpVec(const std::array<float, 3>& a, const std::array<float, 3>& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {
        a[0] + (b[0] - a[0]) * t,
        a[1] + (b[1] - a[1]) * t,
        a[2] + (b[2] - a[2]) * t
    };
}

bool RayIntersectsLocalAABB(
    DirectX::XMVECTOR rayOrigin,
    DirectX::XMVECTOR rayDir,
    DirectX::XMFLOAT3 bmin,
    DirectX::XMFLOAT3 bmax,
    float& outT) {
    DirectX::XMFLOAT3 orig{};
    DirectX::XMFLOAT3 dir{};
    DirectX::XMStoreFloat3(&orig, rayOrigin);
    DirectX::XMStoreFloat3(&dir, rayDir);

    const float o[3]{orig.x, orig.y, orig.z};
    const float d[3]{dir.x, dir.y, dir.z};
    const float mn[3]{bmin.x, bmin.y, bmin.z};
    const float mx[3]{bmax.x, bmax.y, bmax.z};

    float tmin = 0.0f;
    float tmax = std::numeric_limits<float>::max();

    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-6f) {
            if (o[i] < mn[i] || o[i] > mx[i]) {
                return false;
            }
        } else {
            float invD = 1.0f / d[i];
            float t1 = (mn[i] - o[i]) * invD;
            float t2 = (mx[i] - o[i]) * invD;
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) {
                return false;
            }
        }
    }

    outT = tmin;
    return tmin >= 0.0f;
}

} // namespace

Camera::Camera() {
    Reset();
}

void Camera::Reset() {
    useDirectPose_ = false;
    target_ = {0.0f, 1.2f, 0.0f};
    yawDeg_ = -34.0f;
    pitchDeg_ = 22.0f;
    distance_ = 8.8f;
    fovDeg_ = 52.0f;
    nearPlane_ = 0.1f;
    farPlane_ = 200.0f;
}

void Camera::Orbit(float deltaYawDeg, float deltaPitchDeg) {
    useDirectPose_ = false;
    yawDeg_ += deltaYawDeg;
    pitchDeg_ = std::clamp(pitchDeg_ + deltaPitchDeg, -85.0f, 85.0f);
}

void Camera::FlyLook(float deltaYawDeg, float deltaPitchDeg) {
    // Capture current eye position (excluding shake) before rotating forward around it.
    std::array<float, 3> eye{};
    if (useDirectPose_) {
        eye = directPosition_;
        const float ox = directPosition_[0] - target_[0];
        const float oy = directPosition_[1] - target_[1];
        const float oz = directPosition_[2] - target_[2];
        const float len = std::sqrt(ox * ox + oy * oy + oz * oz);
        if (len > 1e-4f) {
            distance_ = std::clamp(len, 0.8f, 5000.0f);
            pitchDeg_ = std::clamp(std::asin(std::clamp(oy / len, -1.0f, 1.0f)) / kDegToRad, -85.0f, 85.0f);
            yawDeg_ = std::atan2(ox, -oz) / kDegToRad;
        }
    } else {
        const float yaw0 = yawDeg_ * kDegToRad;
        const float pitch0 = pitchDeg_ * kDegToRad;
        const float cp0 = std::cos(pitch0);
        eye = {
            target_[0] + distance_ * cp0 * std::sin(yaw0),
            target_[1] + distance_ * std::sin(pitch0),
            target_[2] - distance_ * cp0 * std::cos(yaw0)
        };
    }

    useDirectPose_ = false;
    yawDeg_ += deltaYawDeg;
    pitchDeg_ = std::clamp(pitchDeg_ + deltaPitchDeg, -85.0f, 85.0f);

    const float yaw = yawDeg_ * kDegToRad;
    const float pitch = pitchDeg_ * kDegToRad;
    const float cp = std::cos(pitch);
    const std::array<float, 3> fwd{-cp * std::sin(yaw), -std::sin(pitch), cp * std::cos(yaw)};
    target_ = {
        eye[0] + fwd[0] * distance_,
        eye[1] + fwd[1] * distance_,
        eye[2] + fwd[2] * distance_
    };
}

void Camera::Pan(float deltaRight, float deltaUp) {
    useDirectPose_ = false;
    const auto r = GetRight();
    const auto u = GetUp();
    const float scale = distance_ * 0.0018f;
    for (int i = 0; i < 3; ++i) {
        target_[i] += (r[i] * deltaRight + u[i] * deltaUp) * scale;
    }
}

void Camera::Zoom(float delta) {
    if (delta > 0.0f && distance_ <= 1.15f) {
        MoveLocal(delta * 1.25f, 0.0f, 0.0f);
        return;
    }
    useDirectPose_ = false;
    const float factor = std::pow(0.88f, delta);
    distance_ = std::clamp(distance_ * factor, 0.8f, 5000.0f);
}

void Camera::MoveLocal(float forward, float right, float up) {
    const auto f = GetForward();
    const auto r = GetRight();
    const float dx = f[0] * forward + r[0] * right;
    const float dy = f[1] * forward + r[1] * right + up;
    const float dz = f[2] * forward + r[2] * right;
    if (useDirectPose_) {
        directPosition_[0] += dx;
        directPosition_[1] += dy;
        directPosition_[2] += dz;
        target_[0] += dx;
        target_[1] += dy;
        target_[2] += dz;
        return;
    }
    target_[0] += dx;
    target_[1] += dy;
    target_[2] += dz;
}

void Camera::FocusOn(const std::array<float, 3>& target, float distance) {
    useDirectPose_ = false;
    target_ = target;
    distance_ = std::clamp(distance, 1.0f, 80.0f);
}

void Camera::LookAtPoint(const std::array<float, 3>& worldTarget) {
    std::array<float, 3> eye{};
    if (useDirectPose_) {
        eye = directPosition_;
    } else {
        const float yaw = yawDeg_ * kDegToRad;
        const float pitch = pitchDeg_ * kDegToRad;
        const float cosPitch = std::cos(pitch);
        eye = {
            target_[0] + distance_ * cosPitch * std::sin(yaw),
            target_[1] + distance_ * std::sin(pitch),
            target_[2] - distance_ * cosPitch * std::cos(yaw)
        };
    }
    SetDirectPose(eye, worldTarget);
}

std::array<float, 3> Camera::ComputeLookAtEulerDeg(
    const std::array<float, 3>& fromPos,
    const std::array<float, 3>& toPos) {
    const float dx = toPos[0] - fromPos[0];
    const float dy = toPos[1] - fromPos[1];
    const float dz = toPos[2] - fromPos[2];
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-5f) {
        return {0.0f, 0.0f, 0.0f};
    }
    const float nx = dx / len;
    const float ny = dy / len;
    const float nz = dz / len;
    const float pitchDeg = std::asin(std::clamp(-ny, -1.0f, 1.0f)) * kRadToDeg;
    const float yawDeg = std::atan2(nx, nz) * kRadToDeg;
    return {pitchDeg, yawDeg, 0.0f};
}

void Camera::SyncLookAtEntities(Scene& scene) {
    for (Entity& e : scene.EntitiesMutable()) {
        if (!e.camera.enabled || e.camera.mode != CameraMode::LookAt || e.camera.targetEntityName.empty()) {
            continue;
        }
        const Entity* targetEntity = FindByName(scene, e.camera.targetEntityName);
        if (!targetEntity || targetEntity->id == e.id) {
            continue;
        }
        const std::array<float, 3> camWorld = scene.ComputeWorldTransform(e.id).position;
        const std::array<float, 3> tgtBase = scene.ComputeWorldTransform(targetEntity->id).position;
        const std::array<float, 3> tgtWorld{
            tgtBase[0] + e.camera.lookAtOffset[0],
            tgtBase[1] + e.camera.lookAtOffset[1],
            tgtBase[2] + e.camera.lookAtOffset[2]
        };
        const std::array<float, 3> worldEuler = ComputeLookAtEulerDeg(camWorld, tgtWorld);
        if (e.parentId == 0) {
            e.transform.rotationDeg = worldEuler;
        } else {
            const std::array<float, 3> parentRot = scene.ComputeWorldTransform(e.parentId).rotationDeg;
            const auto Rw = DirectX::XMMatrixRotationRollPitchYaw(
                worldEuler[0] * kDegToRad, worldEuler[1] * kDegToRad, worldEuler[2] * kDegToRad);
            const auto Rp = DirectX::XMMatrixRotationRollPitchYaw(
                parentRot[0] * kDegToRad, parentRot[1] * kDegToRad, parentRot[2] * kDegToRad);
            const auto Rlocal = Rw * DirectX::XMMatrixTranspose(Rp);
            DirectX::XMFLOAT4X4 m{};
            DirectX::XMStoreFloat4x4(&m, Rlocal);
            const float sinP = std::clamp(-m._32, -1.0f, 1.0f);
            const float pitch = std::asin(sinP);
            float yaw = 0.0f, roll = 0.0f;
            if (std::fabs(sinP) < 0.9999f) {
                yaw = std::atan2(m._31, m._33);
                roll = std::atan2(m._12, m._22);
            } else {
                yaw = std::atan2(-m._13, m._11);
                roll = 0.0f;
            }
            e.transform.rotationDeg = {pitch * kRadToDeg, yaw * kRadToDeg, roll * kRadToDeg};
        }
    }
}

void Camera::SetFovDeg(float fovDeg) {
    fovDeg_ = std::clamp(fovDeg, 20.0f, 120.0f);
}

void Camera::SetClipPlanes(float nearPlane, float farPlane) {
    nearPlane_ = std::max(0.01f, nearPlane);
    farPlane_ = std::max(nearPlane_ + 1.0f, farPlane);
}

void Camera::SetDirectPose(const std::array<float, 3>& position, const std::array<float, 3>& target) {
    useDirectPose_ = true;
    directPosition_ = position;
    target_ = target;

    const float ox = position[0] - target[0];
    const float oy = position[1] - target[1];
    const float oz = position[2] - target[2];
    const float len = std::sqrt(ox * ox + oy * oy + oz * oz);
    if (len > 1e-4f) {
        distance_ = std::clamp(len, 0.8f, 5000.0f);
        pitchDeg_ = std::clamp(std::asin(std::clamp(oy / len, -1.0f, 1.0f)) / kDegToRad, -85.0f, 85.0f);
        yawDeg_ = std::atan2(ox, -oz) / kDegToRad;
    }
}

void Camera::ClearDirectPose() {
    useDirectPose_ = false;
}

void Camera::AddShake(float trauma, float frequency, float durationSec) {
    shakeTrauma_ = std::clamp(shakeTrauma_ + std::max(0.0f, trauma), 0.0f, 1.0f);
    shakeFreq_ = std::max(2.0f, frequency);
    shakeDecay_ = 1.0f / std::max(0.05f, durationSec);
}

void Camera::StepShake(float deltaTimeSec) {
    if (shakeTrauma_ <= 0.0f) {
        shakePosOffset_ = {0.0f, 0.0f, 0.0f};
        shakeTgtOffset_ = {0.0f, 0.0f, 0.0f};
        return;
    }
    shakeTime_ += deltaTimeSec;
    shakeTrauma_ = std::max(0.0f, shakeTrauma_ - shakeDecay_ * deltaTimeSec);
    const float mag = shakeTrauma_ * shakeTrauma_ * 0.45f;
    const float t = shakeTime_ * shakeFreq_;
    shakePosOffset_ = {
        std::sin(t * 1.13f) * mag,
        std::cos(t * 1.47f) * mag * 0.85f,
        std::sin(t * 0.89f + 1.3f) * mag * 0.5f
    };
    shakeTgtOffset_ = {
        std::cos(t * 1.29f + 0.7f) * mag * 0.65f,
        std::sin(t * 1.63f + 2.1f) * mag * 0.55f,
        0.0f
    };
}

void Camera::ClearShake() {
    shakeTrauma_ = 0.0f;
    shakePosOffset_ = {0.0f, 0.0f, 0.0f};
    shakeTgtOffset_ = {0.0f, 0.0f, 0.0f};
}

bool Camera::UpdateFromComponent(const Scene& scene, const Entity& cameraEntity, float deltaTimeSec) {
    const CameraComponent& cc = cameraEntity.camera;
    if (!cc.enabled) {
        return false;
    }

    SetFovDeg(cc.fovDeg);
    SetClipPlanes(cc.nearPlane, cc.farPlane);

    const TransformComponent camWorldTf = scene.ComputeWorldTransform(cameraEntity.id);
    const auto camFwd = RotateVec({0.0f, 0.0f, 10.0f}, camWorldTf.rotationDeg);
    const std::array<float, 3> camPos = camWorldTf.position;
    const std::array<float, 3> camForwardTarget{
        camPos[0] + camFwd[0],
        camPos[1] + camFwd[1],
        camPos[2] + camFwd[2]
    };

    // Transform mode (CameraMode::FreeOrbit): render directly from the camera entity's position & rotation.
    if (cc.mode == CameraMode::FreeOrbit) {
        directPosition_ = camPos;
        target_ = camForwardTarget;
        useDirectPose_ = true;
        return true;
    }

    const Entity* targetEntity = FindByName(scene, cc.targetEntityName);
    const float blend = 1.0f - std::exp(-std::max(0.1f, cc.smoothSpeed) * std::clamp(deltaTimeSec, 0.001f, 0.1f));

    if (cc.mode == CameraMode::LookAt) {
        const Entity* lookTarget = targetEntity;
        if (!lookTarget && cameraEntity.parentId != 0) {
            lookTarget = scene.FindEntity(cameraEntity.parentId);
        }
        const std::array<float, 3> targetWorldPos = lookTarget
            ? scene.ComputeWorldTransform(lookTarget->id).position
            : std::array<float, 3>{0.0f, 0.0f, 0.0f};
        const std::array<float, 3> desiredPos = camPos;
        const std::array<float, 3> desiredTarget = lookTarget
            ? std::array<float, 3>{
                targetWorldPos[0] + cc.lookAtOffset[0],
                targetWorldPos[1] + cc.lookAtOffset[1],
                targetWorldPos[2] + cc.lookAtOffset[2]
            }
            : std::array<float, 3>{
                camForwardTarget[0] + cc.lookAtOffset[0],
                camForwardTarget[1] + cc.lookAtOffset[1],
                camForwardTarget[2] + cc.lookAtOffset[2]
            };
        if (!useDirectPose_) {
            directPosition_ = desiredPos;
            target_ = desiredTarget;
        } else {
            directPosition_ = LerpVec(directPosition_, desiredPos, blend);
            target_ = LerpVec(target_, desiredTarget, blend);
        }
        useDirectPose_ = true;
        return true;
    }

    // FollowChase / FirstPerson: if Target is empty, fall back to parent entity (if child) or self (e.g. Car with Camera component).
    const Entity* effectiveTarget = targetEntity;
    if (!effectiveTarget && cameraEntity.parentId != 0) {
        effectiveTarget = scene.FindEntity(cameraEntity.parentId);
    }
    if (!effectiveTarget) {
        effectiveTarget = &cameraEntity;
    }

    const TransformComponent targetWorldTf = scene.ComputeWorldTransform(effectiveTarget->id);
    const std::array<float, 3> targetWorldPos = targetWorldTf.position;
    const std::array<float, 3> rotOffset = RotateVec(cc.followOffset, targetWorldTf.rotationDeg);
    const std::array<float, 3> rotLookAt = RotateVec(cc.lookAtOffset, targetWorldTf.rotationDeg);
    const std::array<float, 3> desiredPos{
        targetWorldPos[0] + rotOffset[0],
        targetWorldPos[1] + rotOffset[1],
        targetWorldPos[2] + rotOffset[2]
    };

    std::array<float, 3> desiredTarget{};
    if (cc.mode == CameraMode::FirstPerson) {
        const auto fwd = RotateVec({0.0f, 0.0f, 10.0f}, targetWorldTf.rotationDeg);
        desiredTarget = {
            desiredPos[0] + fwd[0] + rotLookAt[0],
            desiredPos[1] + fwd[1] + rotLookAt[1],
            desiredPos[2] + fwd[2] + rotLookAt[2]
        };
    } else {
        // FollowChase
        desiredTarget = {
            targetWorldPos[0] + rotLookAt[0],
            targetWorldPos[1] + rotLookAt[1],
            targetWorldPos[2] + rotLookAt[2]
        };
    }

    if (!useDirectPose_ || cc.mode == CameraMode::FirstPerson) {
        directPosition_ = desiredPos;
        target_ = desiredTarget;
    } else {
        directPosition_ = LerpVec(directPosition_, desiredPos, blend);
        target_ = LerpVec(target_, desiredTarget, blend);
    }
    useDirectPose_ = true;
    return true;
}

std::array<float, 3> Camera::GetPosition() const {
    std::array<float, 3> base{};
    if (useDirectPose_) {
        base = directPosition_;
    } else {
        const float yaw = yawDeg_ * kDegToRad;
        const float pitch = pitchDeg_ * kDegToRad;
        const float cosPitch = std::cos(pitch);
        base = {
            target_[0] + distance_ * cosPitch * std::sin(yaw),
            target_[1] + distance_ * std::sin(pitch),
            target_[2] - distance_ * cosPitch * std::cos(yaw)
        };
    }
    return {
        base[0] + shakePosOffset_[0],
        base[1] + shakePosOffset_[1],
        base[2] + shakePosOffset_[2]
    };
}

std::array<float, 3> Camera::GetForward() const {
    const auto pos = GetPosition();
    DirectX::XMVECTOR f = DirectX::XMVector3Normalize(DirectX::XMVectorSet(
        target_[0] - pos[0],
        target_[1] - pos[1],
        target_[2] - pos[2],
        0.0f));
    DirectX::XMFLOAT3 out{};
    DirectX::XMStoreFloat3(&out, f);
    return {out.x, out.y, out.z};
}

std::array<float, 3> Camera::GetRight() const {
    const auto f = GetForward();
    const DirectX::XMVECTOR fv = DirectX::XMVectorSet(f[0], f[1], f[2], 0.0f);
    const DirectX::XMVECTOR worldUp = DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    DirectX::XMVECTOR r = DirectX::XMVector3Normalize(DirectX::XMVector3Cross(worldUp, fv));
    DirectX::XMFLOAT3 out{};
    DirectX::XMStoreFloat3(&out, r);
    return {out.x, out.y, out.z};
}

std::array<float, 3> Camera::GetUp() const {
    const auto f = GetForward();
    const auto r = GetRight();
    const DirectX::XMVECTOR fv = DirectX::XMVectorSet(f[0], f[1], f[2], 0.0f);
    const DirectX::XMVECTOR rv = DirectX::XMVectorSet(r[0], r[1], r[2], 0.0f);
    DirectX::XMVECTOR u = DirectX::XMVector3Normalize(DirectX::XMVector3Cross(fv, rv));
    DirectX::XMFLOAT3 out{};
    DirectX::XMStoreFloat3(&out, u);
    return {out.x, out.y, out.z};
}

uint32_t Camera::PickEntity(const Scene& scene, float screenX, float screenY, float width, float height) const {
    if (width <= 1.0f || height <= 1.0f) {
        return 0;
    }

    const float ndcX = (2.0f * screenX / width) - 1.0f;
    const float ndcY = 1.0f - (2.0f * screenY / height);

    const auto pos = GetPosition();
    const auto eye = DirectX::XMVectorSet(pos[0], pos[1], pos[2], 1.0f);
    const auto at = DirectX::XMVectorSet(target_[0], target_[1], target_[2], 1.0f);
    const auto up = DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    const auto view = DirectX::XMMatrixLookAtLH(eye, at, up);
    const auto proj = DirectX::XMMatrixPerspectiveFovLH(
        fovDeg_ * kDegToRad,
        width / height,
        nearPlane_,
        farPlane_);
    const auto invViewProj = DirectX::XMMatrixInverse(nullptr, view * proj);

    DirectX::XMVECTOR nearPt = DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(ndcX, ndcY, 0.0f, 1.0f), invViewProj);
    DirectX::XMVECTOR farPt = DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(ndcX, ndcY, 1.0f, 1.0f), invViewProj);
    DirectX::XMVECTOR rayDir = DirectX::XMVector3Normalize(DirectX::XMVectorSubtract(farPt, nearPt));

    uint32_t bestId = 0;
    float bestDist = std::numeric_limits<float>::max();

    for (const Entity& entity : scene.Entities()) {
        if (!scene.IsWorldVisible(entity.id)) {
            continue;
        }
        const bool isCamIcon = (entity.primitive == PrimitiveType::Empty) &&
            (entity.camera.enabled || entity.name.find("Camera") != std::string::npos);
        DirectX::XMMATRIX world;
        if (isCamIcon) {
            TransformComponent pickTf = scene.ComputeWorldTransform(entity.id);
            pickTf.scale = {1.0f, 1.0f, 1.0f};
            world = BuildEntityWorld(pickTf);
        } else {
            const std::array<float, 16> wm = scene.ComputeWorldMatrix(entity.id);
            const DirectX::XMFLOAT4X4 wmf(wm.data());
            world = DirectX::XMLoadFloat4x4(&wmf);
        }
        DirectX::XMVECTOR det{};
        const auto invWorld = DirectX::XMMatrixInverse(&det, world);
        if (std::fabs(DirectX::XMVectorGetX(det)) < 1e-8f) {
            continue;
        }

        const auto localOrigin = DirectX::XMVector3TransformCoord(nearPt, invWorld);
        const auto localDir = DirectX::XMVector3TransformNormal(rayDir, invWorld);

        DirectX::XMFLOAT3 bmin{-0.5f, -0.5f, -0.5f};
        DirectX::XMFLOAT3 bmax{0.5f, 0.5f, 0.5f};
        if (isCamIcon) {
            bmin = {-0.42f, -0.26f, -0.48f};
            bmax = {0.42f, 0.52f, 0.80f};
        } else if (entity.primitive == PrimitiveType::Plane) {
            bmin = {-0.5f, -0.05f, -0.5f};
            bmax = {0.5f, 0.05f, 0.5f};
        } else if (entity.primitive == PrimitiveType::CustomMesh && !entity.meshPath.empty()) {
            std::string err;
            if (auto mesh = ModelLoader::LoadCached(entity.meshPath, err)) {
                bmin = {mesh->boundsMin[0], mesh->boundsMin[1], mesh->boundsMin[2]};
                bmax = {mesh->boundsMax[0], mesh->boundsMax[1], mesh->boundsMax[2]};
            }
        }

        float tLocal = 0.0f;
        if (RayIntersectsLocalAABB(localOrigin, localDir, bmin, bmax, tLocal)) {
            const auto hitLocal = DirectX::XMVectorAdd(localOrigin, DirectX::XMVectorScale(localDir, tLocal));
            const auto hitWorld = DirectX::XMVector3TransformCoord(hitLocal, world);
            const float worldDist = DirectX::XMVectorGetX(DirectX::XMVector3Length(DirectX::XMVectorSubtract(hitWorld, nearPt)));
            if (worldDist < bestDist) {
                bestDist = worldDist;
                bestId = entity.id;
            }
        }
    }

    return bestId;
}

} // namespace Pi
