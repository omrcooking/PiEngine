#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace Pi {

struct MeshVertex {
    std::array<float, 3> position;
    std::array<float, 3> normal;
    std::array<float, 2> uv{0.0f, 0.0f};
};

struct LineVertex {
    std::array<float, 3> position;
    std::array<float, 3> color;
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::array<float, 3> boundsMin{-0.5f, -0.5f, -0.5f};
    std::array<float, 3> boundsMax{0.5f, 0.5f, 0.5f};
};

class MeshGenerator {
public:
    static MeshData CreatePrimitive(PrimitiveType type);
    static MeshData CreateCube();
    static MeshData CreateSphere(uint32_t slices = 32, uint32_t stacks = 18);
    static MeshData CreatePyramid();
    static MeshData CreatePlane();
    static MeshData CreateCylinder(uint32_t segments = 24);
    static MeshData CreateCapsule(uint32_t segments = 20, uint32_t hemiRings = 6);
    static MeshData CreateCameraModel();

    static std::vector<LineVertex> CreateWorldGrid(int halfExtent = 16, float spacing = 1.0f);
    static std::vector<LineVertex> CreateUnitBoundsLines(
        const std::array<float, 3>& bmin,
        const std::array<float, 3>& bmax,
        const std::array<float, 3>& color);
};

} // namespace Pi
