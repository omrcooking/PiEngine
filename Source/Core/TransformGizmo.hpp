#pragma once

#include "Core/Camera.hpp"
#include "Core/Scene.hpp"

#include <array>
#include <cstdint>

namespace Pi {

enum class GizmoMode : uint8_t {
    Translate = 0,
    Rotate = 1,
    Scale = 2
};

enum class GizmoAxis : uint8_t {
    None = 0,
    X = 1,
    Y = 2,
    Z = 3
};

class TransformGizmo {
public:
    static float ComputeWorldRadius(const Camera& camera, const std::array<float, 3>& origin);
    static std::array<float, 3> AxisDirection(GizmoAxis axis);

    // Projects a 3D world point to logical screen pixels (returns false if behind camera).
    static bool ProjectToScreen(
        const Camera& camera,
        const std::array<float, 3>& worldPos,
        float viewWidth,
        float viewHeight,
        float& outX,
        float& outY);

    // Builds world ray (origin, unit dir) from logical screen pixel.
    static void ScreenToRay(
        const Camera& camera,
        float screenX,
        float screenY,
        float viewWidth,
        float viewHeight,
        std::array<float, 3>& outOrigin,
        std::array<float, 3>& outDir);

    static GizmoAxis HitTestAtPoint(
        const Camera& camera,
        const std::array<float, 3>& origin,
        GizmoMode mode,
        float screenX,
        float screenY,
        float viewWidth,
        float viewHeight);

    static GizmoAxis HitTest(
        const Camera& camera,
        const Entity& entity,
        GizmoMode mode,
        float screenX,
        float screenY,
        float viewWidth,
        float viewHeight);

    // Returns signed scalar position along the given axis from ray-plane intersection.
    static bool ComputeAxisProjection(
        const Camera& camera,
        const std::array<float, 3>& origin,
        GizmoAxis axis,
        float screenX,
        float screenY,
        float viewWidth,
        float viewHeight,
        float& outScalar);

    // Returns signed angle (degrees) in the plane perpendicular to the given axis.
    static bool ComputeAxisAngleDeg(
        const Camera& camera,
        const std::array<float, 3>& origin,
        GizmoAxis axis,
        float screenX,
        float screenY,
        float viewWidth,
        float viewHeight,
        float& outAngleDeg);
};

} // namespace Pi
