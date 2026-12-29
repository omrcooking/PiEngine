#include "Core/TransformGizmo.hpp"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Pi {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

float Dot(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

std::array<float, 3> Sub(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

std::array<float, 3> Cross(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return {
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0]
    };
}

std::array<float, 3> Normalize(const std::array<float, 3>& v) {
    const float len = std::sqrt(Dot(v, v));
    if (len <= 1e-6f) return {0.0f, 1.0f, 0.0f};
    return {v[0] / len, v[1] / len, v[2] / len};
}

float DistPointToSegment2D(float px, float py, float ax, float ay, float bx, float by) {
    const float abx = bx - ax;
    const float aby = by - ay;
    const float lenSq = abx * abx + aby * aby;
    if (lenSq <= 1e-5f) {
        return std::hypot(px - ax, py - ay);
    }
    const float t = std::clamp(((px - ax) * abx + (py - ay) * aby) / lenSq, 0.0f, 1.0f);
    const float cx = ax + abx * t;
    const float cy = ay + aby * t;
    return std::hypot(px - cx, py - cy);
}

bool RayPlaneIntersect(
    const std::array<float, 3>& rayOrig,
    const std::array<float, 3>& rayDir,
    const std::array<float, 3>& planePoint,
    const std::array<float, 3>& planeNormal,
    std::array<float, 3>& outHit) {
    const float denom = Dot(rayDir, planeNormal);
    if (std::fabs(denom) < 1e-5f) {
        return false;
    }
    const float t = Dot(Sub(planePoint, rayOrig), planeNormal) / denom;
    if (t < 0.0f) {
        return false;
    }
    outHit = {
        rayOrig[0] + rayDir[0] * t,
        rayOrig[1] + rayDir[1] * t,
        rayOrig[2] + rayDir[2] * t
    };
    return true;
}

} // namespace

std::array<float, 3> TransformGizmo::AxisDirection(GizmoAxis axis) {
    switch (axis) {
    case GizmoAxis::X: return {1.0f, 0.0f, 0.0f};
    case GizmoAxis::Y: return {0.0f, 1.0f, 0.0f};
    case GizmoAxis::Z: return {0.0f, 0.0f, 1.0f};
    default:           return {0.0f, 0.0f, 0.0f};
    }
}

float TransformGizmo::ComputeWorldRadius(const Camera& camera, const std::array<float, 3>& origin) {
    const auto camPos = camera.GetPosition();
    const auto diff = Sub(origin, camPos);
    const float dist = std::sqrt(Dot(diff, diff));
    return std::clamp(dist * 0.17f, 0.55f, 8.0f);
}

bool TransformGizmo::ProjectToScreen(
    const Camera& camera,
    const std::array<float, 3>& worldPos,
    float viewWidth,
    float viewHeight,
    float& outX,
    float& outY) {
    if (viewWidth <= 1.0f || viewHeight <= 1.0f) return false;

    const auto pos = camera.GetPosition();
    const auto target = camera.GetTarget();
    const auto view = DirectX::XMMatrixLookAtLH(
        DirectX::XMVectorSet(pos[0], pos[1], pos[2], 1.0f),
        DirectX::XMVectorSet(target[0], target[1], target[2], 1.0f),
        DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    const auto proj = DirectX::XMMatrixPerspectiveFovLH(
        camera.GetFovDeg() * kDegToRad,
        viewWidth / viewHeight,
        camera.GetNearPlane(),
        camera.GetFarPlane());
    const auto clip = DirectX::XMVector4Transform(
        DirectX::XMVectorSet(worldPos[0], worldPos[1], worldPos[2], 1.0f),
        view * proj);

    const float w = DirectX::XMVectorGetW(clip);
    if (w <= 0.001f) return false;
    const float ndcX = DirectX::XMVectorGetX(clip) / w;
    const float ndcY = DirectX::XMVectorGetY(clip) / w;

    outX = (ndcX * 0.5f + 0.5f) * viewWidth;
    outY = (0.5f - ndcY * 0.5f) * viewHeight;
    return true;
}

void TransformGizmo::ScreenToRay(
    const Camera& camera,
    float screenX,
    float screenY,
    float viewWidth,
    float viewHeight,
    std::array<float, 3>& outOrigin,
    std::array<float, 3>& outDir) {
    const float ndcX = (2.0f * screenX / std::max(1.0f, viewWidth)) - 1.0f;
    const float ndcY = 1.0f - (2.0f * screenY / std::max(1.0f, viewHeight));

    const auto pos = camera.GetPosition();
    const auto target = camera.GetTarget();
    const auto view = DirectX::XMMatrixLookAtLH(
        DirectX::XMVectorSet(pos[0], pos[1], pos[2], 1.0f),
        DirectX::XMVectorSet(target[0], target[1], target[2], 1.0f),
        DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    const auto proj = DirectX::XMMatrixPerspectiveFovLH(
        camera.GetFovDeg() * kDegToRad,
        std::max(1.0f, viewWidth) / std::max(1.0f, viewHeight),
        camera.GetNearPlane(),
        camera.GetFarPlane());
    const auto invViewProj = DirectX::XMMatrixInverse(nullptr, view * proj);

    const auto nearPt = DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(ndcX, ndcY, 0.0f, 1.0f), invViewProj);
    const auto farPt = DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(ndcX, ndcY, 1.0f, 1.0f), invViewProj);
    const auto dir = DirectX::XMVector3Normalize(DirectX::XMVectorSubtract(farPt, nearPt));

    DirectX::XMFLOAT3 o{}, d{};
    DirectX::XMStoreFloat3(&o, nearPt);
    DirectX::XMStoreFloat3(&d, dir);
    outOrigin = {o.x, o.y, o.z};
    outDir = {d.x, d.y, d.z};
}

GizmoAxis TransformGizmo::HitTest(
    const Camera& camera,
    const Entity& entity,
    GizmoMode mode,
    float screenX,
    float screenY,
    float viewWidth,
    float viewHeight) {
    return HitTestAtPoint(camera, entity.transform.position, mode, screenX, screenY, viewWidth, viewHeight);
}

GizmoAxis TransformGizmo::HitTestAtPoint(
    const Camera& camera,
    const std::array<float, 3>& origin,
    GizmoMode mode,
    float screenX,
    float screenY,
    float viewWidth,
    float viewHeight) {
    const float radius = ComputeWorldRadius(camera, origin);
    const GizmoAxis axes[3]{GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z};

    float bestDist = 11.0f;
    GizmoAxis bestAxis = GizmoAxis::None;

    if (mode == GizmoMode::Translate || mode == GizmoMode::Scale) {
        float ox = 0.0f, oy = 0.0f;
        if (!ProjectToScreen(camera, origin, viewWidth, viewHeight, ox, oy)) {
            return GizmoAxis::None;
        }
        for (GizmoAxis axis : axes) {
            const auto d = AxisDirection(axis);
            const std::array<float, 3> tip{
                origin[0] + d[0] * radius,
                origin[1] + d[1] * radius,
                origin[2] + d[2] * radius
            };
            float tx = 0.0f, ty = 0.0f;
            if (!ProjectToScreen(camera, tip, viewWidth, viewHeight, tx, ty)) continue;
            const float dist = DistPointToSegment2D(screenX, screenY, ox, oy, tx, ty);
            // Ignore tiny central deadzone so clicking directly on pivot feels clean.
            const float distToTip = std::hypot(screenX - tx, screenY - ty);
            const float effectiveDist = std::min(dist, distToTip * 0.85f);
            if (effectiveDist < bestDist) {
                bestDist = effectiveDist;
                bestAxis = axis;
            }
        }
        return bestAxis;
    }

    // Rotate mode: sample 3D rings for each axis and find closest segment in screen space.
    constexpr int kSegments = 40;
    for (GizmoAxis axis : axes) {
        std::array<float, 3> u{}, v{};
        if (axis == GizmoAxis::X)      { u = {0, 1, 0}; v = {0, 0, 1}; }
        else if (axis == GizmoAxis::Y) { u = {1, 0, 0}; v = {0, 0, 1}; }
        else                           { u = {1, 0, 0}; v = {0, 1, 0}; }

        for (int i = 0; i < kSegments; ++i) {
            const float a0 = (static_cast<float>(i) / kSegments) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / kSegments) * kTwoPi;
            const std::array<float, 3> p0{
                origin[0] + (u[0] * std::cos(a0) + v[0] * std::sin(a0)) * radius,
                origin[1] + (u[1] * std::cos(a0) + v[1] * std::sin(a0)) * radius,
                origin[2] + (u[2] * std::cos(a0) + v[2] * std::sin(a0)) * radius
            };
            const std::array<float, 3> p1{
                origin[0] + (u[0] * std::cos(a1) + v[0] * std::sin(a1)) * radius,
                origin[1] + (u[1] * std::cos(a1) + v[1] * std::sin(a1)) * radius,
                origin[2] + (u[2] * std::cos(a1) + v[2] * std::sin(a1)) * radius
            };
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            if (!ProjectToScreen(camera, p0, viewWidth, viewHeight, x0, y0) ||
                !ProjectToScreen(camera, p1, viewWidth, viewHeight, x1, y1)) {
                continue;
            }
            const float dist = DistPointToSegment2D(screenX, screenY, x0, y0, x1, y1);
            if (dist < bestDist) {
                bestDist = dist;
                bestAxis = axis;
            }
        }
    }
    return bestAxis;
}

bool TransformGizmo::ComputeAxisProjection(
    const Camera& camera,
    const std::array<float, 3>& origin,
    GizmoAxis axis,
    float screenX,
    float screenY,
    float viewWidth,
    float viewHeight,
    float& outScalar) {
    const auto axisDir = AxisDirection(axis);
    const auto camFwd = camera.GetForward();

    // Pick a plane containing axisDir that faces most directly toward the camera.
    auto perp = Cross(axisDir, camFwd);
    if (Dot(perp, perp) < 1e-4f) {
        perp = Cross(axisDir, camera.GetUp());
    }
    const auto planeNormal = Normalize(Cross(perp, axisDir));

    std::array<float, 3> rayOrig{}, rayDir{}, hit{};
    ScreenToRay(camera, screenX, screenY, viewWidth, viewHeight, rayOrig, rayDir);
    if (!RayPlaneIntersect(rayOrig, rayDir, origin, planeNormal, hit)) {
        return false;
    }

    outScalar = Dot(Sub(hit, origin), axisDir);
    return true;
}

bool TransformGizmo::ComputeAxisAngleDeg(
    const Camera& camera,
    const std::array<float, 3>& origin,
    GizmoAxis axis,
    float screenX,
    float screenY,
    float viewWidth,
    float viewHeight,
    float& outAngleDeg) {
    const auto axisDir = AxisDirection(axis);
    std::array<float, 3> u{}, v{};
    if (axis == GizmoAxis::X)      { u = {0, 1, 0}; v = {0, 0, 1}; }
    else if (axis == GizmoAxis::Y) { u = {1, 0, 0}; v = {0, 0, 1}; }
    else                           { u = {1, 0, 0}; v = {0, 1, 0}; }

    std::array<float, 3> rayOrig{}, rayDir{}, hit{};
    ScreenToRay(camera, screenX, screenY, viewWidth, viewHeight, rayOrig, rayDir);
    if (!RayPlaneIntersect(rayOrig, rayDir, origin, axisDir, hit)) {
        return false;
    }

    const auto rel = Sub(hit, origin);
    outAngleDeg = std::atan2(Dot(rel, v), Dot(rel, u)) * kRadToDeg;
    return true;
}

} // namespace Pi
