#include "Core/Mesh.hpp"

#include <cmath>

namespace Pi {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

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

float Dot(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

std::array<float, 3> Normalize(const std::array<float, 3>& v) {
    const float len = std::sqrt(Dot(v, v));
    if (len <= 1e-8f) {
        return {0.0f, 1.0f, 0.0f};
    }
    return {v[0] / len, v[1] / len, v[2] / len};
}

// Adds a triangle with LH clockwise front-face winding verified against desired outward normal.
void AddTriangleChecked(
    MeshData& mesh,
    const std::array<float, 3>& p0,
    const std::array<float, 3>& p1,
    const std::array<float, 3>& p2,
    const std::array<float, 3>& n0,
    const std::array<float, 3>& n1,
    const std::array<float, 3>& n2,
    const std::array<float, 2>& uv0,
    const std::array<float, 2>& uv1,
    const std::array<float, 2>& uv2) {
    const std::array<float, 3> geoNormal = Cross(Sub(p1, p0), Sub(p2, p0));
    const std::array<float, 3> avgNormal{
        n0[0] + n1[0] + n2[0],
        n0[1] + n1[1] + n2[1],
        n0[2] + n1[2] + n2[2]
    };

    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({p0, Normalize(n0), uv0});
    mesh.vertices.push_back({p1, Normalize(n1), uv1});
    mesh.vertices.push_back({p2, Normalize(n2), uv2});

    if (Dot(geoNormal, avgNormal) >= 0.0f) {
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 1);
        mesh.indices.push_back(base + 2);
    } else {
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 1);
    }
}

void AddQuadFlat(
    MeshData& mesh,
    const std::array<float, 3>& p0,
    const std::array<float, 3>& p1,
    const std::array<float, 3>& p2,
    const std::array<float, 3>& p3,
    const std::array<float, 3>& normal) {
    const std::array<float, 2> uv0{0.0f, 0.0f};
    const std::array<float, 2> uv1{1.0f, 0.0f};
    const std::array<float, 2> uv2{1.0f, 1.0f};
    const std::array<float, 2> uv3{0.0f, 1.0f};
    AddTriangleChecked(mesh, p0, p1, p2, normal, normal, normal, uv0, uv1, uv2);
    AddTriangleChecked(mesh, p0, p2, p3, normal, normal, normal, uv0, uv2, uv3);
}

void ComputeBounds(MeshData& mesh) {
    if (mesh.vertices.empty()) {
        mesh.boundsMin = {0.0f, 0.0f, 0.0f};
        mesh.boundsMax = {0.0f, 0.0f, 0.0f};
        return;
    }
    mesh.boundsMin = mesh.vertices[0].position;
    mesh.boundsMax = mesh.vertices[0].position;
    for (const auto& v : mesh.vertices) {
        for (int i = 0; i < 3; ++i) {
            if (v.position[i] < mesh.boundsMin[i]) mesh.boundsMin[i] = v.position[i];
            if (v.position[i] > mesh.boundsMax[i]) mesh.boundsMax[i] = v.position[i];
        }
    }
}

} // namespace

MeshData MeshGenerator::CreatePrimitive(PrimitiveType type) {
    switch (type) {
    case PrimitiveType::Cube:    return CreateCube();
    case PrimitiveType::Sphere:  return CreateSphere();
    case PrimitiveType::Pyramid:  return CreatePyramid();
    case PrimitiveType::Plane:    return CreatePlane();
    case PrimitiveType::Capsule:  return CreateCapsule();
    case PrimitiveType::Cylinder: return CreateCylinder();
    default:                      return CreateCube();
    }
}

MeshData MeshGenerator::CreateCube() {
    MeshData mesh;
    const float h = 0.5f;

    AddQuadFlat(mesh, {-h, +h, -h}, {+h, +h, -h}, {+h, -h, -h}, {-h, -h, -h}, {0.0f, 0.0f, -1.0f});
    AddQuadFlat(mesh, {+h, +h, +h}, {-h, +h, +h}, {-h, -h, +h}, {+h, -h, +h}, {0.0f, 0.0f, +1.0f});
    AddQuadFlat(mesh, {-h, +h, +h}, {-h, +h, -h}, {-h, -h, -h}, {-h, -h, +h}, {-1.0f, 0.0f, 0.0f});
    AddQuadFlat(mesh, {+h, +h, -h}, {+h, +h, +h}, {+h, -h, +h}, {+h, -h, -h}, {+1.0f, 0.0f, 0.0f});
    AddQuadFlat(mesh, {-h, +h, +h}, {+h, +h, +h}, {+h, +h, -h}, {-h, +h, -h}, {0.0f, +1.0f, 0.0f});
    AddQuadFlat(mesh, {-h, -h, -h}, {+h, -h, -h}, {+h, -h, +h}, {-h, -h, +h}, {0.0f, -1.0f, 0.0f});

    ComputeBounds(mesh);
    return mesh;
}

MeshData MeshGenerator::CreateSphere(uint32_t slices, uint32_t stacks) {
    MeshData mesh;
    const float radius = 0.5f;

    for (uint32_t y = 0; y <= stacks; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(stacks);
        const float phi = v * kPi;
        const float sinPhi = std::sin(phi);
        const float cosPhi = std::cos(phi);

        for (uint32_t x = 0; x <= slices; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(slices);
            const float theta = u * 2.0f * kPi;
            const float sinTheta = std::sin(theta);
            const float cosTheta = std::cos(theta);

            const std::array<float, 3> normal{sinPhi * cosTheta, cosPhi, sinPhi * sinTheta};
            const std::array<float, 3> pos{normal[0] * radius, normal[1] * radius, normal[2] * radius};
            mesh.vertices.push_back({pos, normal, {u, v}});
        }
    }

    const uint32_t stride = slices + 1;
    for (uint32_t y = 0; y < stacks; ++y) {
        for (uint32_t x = 0; x < slices; ++x) {
            const uint32_t i0 = y * stride + x;
            const uint32_t i1 = i0 + 1;
            const uint32_t i2 = (y + 1) * stride + x;
            const uint32_t i3 = i2 + 1;

            auto emitChecked = [&mesh](uint32_t a, uint32_t b, uint32_t c) {
                const auto& va = mesh.vertices[a];
                const auto& vb = mesh.vertices[b];
                const auto& vc = mesh.vertices[c];
                const auto geoN = Cross(Sub(vb.position, va.position), Sub(vc.position, va.position));
                const std::array<float, 3> avgN{
                    va.normal[0] + vb.normal[0] + vc.normal[0],
                    va.normal[1] + vb.normal[1] + vc.normal[1],
                    va.normal[2] + vb.normal[2] + vc.normal[2]
                };
                if (Dot(geoN, avgN) >= 0.0f) {
                    mesh.indices.push_back(a);
                    mesh.indices.push_back(b);
                    mesh.indices.push_back(c);
                } else {
                    mesh.indices.push_back(a);
                    mesh.indices.push_back(c);
                    mesh.indices.push_back(b);
                }
            };

            if (y != 0) {
                emitChecked(i0, i1, i2);
            }
            if (y != stacks - 1) {
                emitChecked(i1, i3, i2);
            }
        }
    }

    mesh.boundsMin = {-radius, -radius, -radius};
    mesh.boundsMax = {+radius, +radius, +radius};
    return mesh;
}

MeshData MeshGenerator::CreatePyramid() {
    MeshData mesh;
    const float h = 0.5f;
    const std::array<float, 3> apex{0.0f, +h, 0.0f};
    const std::array<float, 3> fl{-h, -h, -h};
    const std::array<float, 3> fr{+h, -h, -h};
    const std::array<float, 3> br{+h, -h, +h};
    const std::array<float, 3> bl{-h, -h, +h};

    auto addSide = [&mesh](const std::array<float, 3>& a,
                           const std::array<float, 3>& b,
                           const std::array<float, 3>& c,
                           const std::array<float, 3>& outwardHint) {
        std::array<float, 3> n = Normalize(Cross(Sub(b, a), Sub(c, a)));
        if (Dot(n, outwardHint) < 0.0f) {
            n = {-n[0], -n[1], -n[2]};
        }
        AddTriangleChecked(mesh, a, b, c, n, n, n, {0.0f, 1.0f}, {0.5f, 0.0f}, {1.0f, 1.0f});
    };

    addSide(fl, apex, fr, {0.0f, 0.5f, -1.0f});
    addSide(fr, apex, br, {+1.0f, 0.5f, 0.0f});
    addSide(br, apex, bl, {0.0f, 0.5f, +1.0f});
    addSide(bl, apex, fl, {-1.0f, 0.5f, 0.0f});

    AddQuadFlat(mesh, fl, fr, br, bl, {0.0f, -1.0f, 0.0f});

    ComputeBounds(mesh);
    return mesh;
}

MeshData MeshGenerator::CreatePlane() {
    MeshData mesh;
    const float h = 0.5f;
    AddQuadFlat(mesh, {-h, 0.0f, +h}, {+h, 0.0f, +h}, {+h, 0.0f, -h}, {-h, 0.0f, -h}, {0.0f, 1.0f, 0.0f});
    mesh.boundsMin = {-h, -0.02f, -h};
    mesh.boundsMax = {+h, +0.02f, +h};
    return mesh;
}

MeshData MeshGenerator::CreateCylinder(uint32_t segments) {
    segments = std::max<uint32_t>(8, segments);
    MeshData mesh;
    mesh.boundsMin = {-0.5f, -0.5f, -0.5f};
    mesh.boundsMax = { 0.5f,  0.5f,  0.5f};
    const float r = 0.5f, hy = 0.5f;

    for (uint32_t i = 0; i <= segments; ++i) {
        const float u = static_cast<float>(i) / segments;
        const float a = u * kTwoPi;
        const float cx = std::cos(a), cz = std::sin(a);
        mesh.vertices.push_back({{cx * r, -hy, cz * r}, {cx, 0.0f, cz}, {u, 1.0f}});
        mesh.vertices.push_back({{cx * r,  hy, cz * r}, {cx, 0.0f, cz}, {u, 0.0f}});
    }
    for (uint32_t i = 0; i < segments; ++i) {
        const uint32_t b = i * 2;
        mesh.indices.insert(mesh.indices.end(), {b, b + 1, b + 3, b, b + 3, b + 2});
    }

    const uint32_t topCenter = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({{0.0f, hy, 0.0f}, {0, 1, 0}, {0.5f, 0.5f}});
    for (uint32_t i = 0; i <= segments; ++i) {
        const float a = (static_cast<float>(i) / segments) * kTwoPi;
        const float cx = std::cos(a), cz = std::sin(a);
        mesh.vertices.push_back({{cx * r, hy, cz * r}, {0, 1, 0}, {cx * 0.5f + 0.5f, cz * 0.5f + 0.5f}});
    }
    for (uint32_t i = 0; i < segments; ++i) {
        mesh.indices.insert(mesh.indices.end(), {topCenter, topCenter + i + 2, topCenter + i + 1});
    }

    const uint32_t botCenter = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({{0.0f, -hy, 0.0f}, {0, -1, 0}, {0.5f, 0.5f}});
    for (uint32_t i = 0; i <= segments; ++i) {
        const float a = (static_cast<float>(i) / segments) * kTwoPi;
        const float cx = std::cos(a), cz = std::sin(a);
        mesh.vertices.push_back({{cx * r, -hy, cz * r}, {0, -1, 0}, {cx * 0.5f + 0.5f, cz * 0.5f + 0.5f}});
    }
    for (uint32_t i = 0; i < segments; ++i) {
        mesh.indices.insert(mesh.indices.end(), {botCenter, botCenter + i + 1, botCenter + i + 2});
    }
    return mesh;
}

MeshData MeshGenerator::CreateCapsule(uint32_t segments, uint32_t hemiRings) {
    segments = std::max<uint32_t>(8, segments);
    hemiRings = std::max<uint32_t>(3, hemiRings);
    MeshData mesh;
    mesh.boundsMin = {-0.35f, -0.5f, -0.35f};
    mesh.boundsMax = { 0.35f,  0.5f,  0.35f};
    const float r = 0.35f, halfCyl = 0.15f;

    std::vector<std::pair<float, float>> profile;
    for (uint32_t i = 0; i <= hemiRings; ++i) {
        const float phi = -0.5f * kPi + (0.5f * kPi) * (static_cast<float>(i) / hemiRings);
        profile.push_back({-halfCyl + r * std::sin(phi), r * std::cos(phi)});
    }
    for (uint32_t i = 0; i <= hemiRings; ++i) {
        const float phi = (0.5f * kPi) * (static_cast<float>(i) / hemiRings);
        profile.push_back({halfCyl + r * std::sin(phi), r * std::cos(phi)});
    }
    const uint32_t ringCount = static_cast<uint32_t>(profile.size());
    for (uint32_t ri = 0; ri < ringCount; ++ri) {
        const float y = profile[ri].first, rr = profile[ri].second;
        const float cy = (y > halfCyl) ? halfCyl : (y < -halfCyl ? -halfCyl : y);
        const float ny0 = (rr < 1e-5f) ? (y >= 0.0f ? 1.0f : -1.0f) : ((y - cy) / r);
        const float v = 1.0f - (y + 0.5f);
        for (uint32_t si = 0; si <= segments; ++si) {
            const float u = static_cast<float>(si) / segments;
            const float a = u * kTwoPi;
            const float cx = std::cos(a), cz = std::sin(a);
            float nx = (rr < 1e-5f) ? 0.0f : cx * (rr / r);
            float nz = (rr < 1e-5f) ? 0.0f : cz * (rr / r);
            const float nl = std::max(std::sqrt(nx * nx + ny0 * ny0 + nz * nz), 1e-5f);
            mesh.vertices.push_back({{cx * rr, y, cz * rr}, {nx / nl, ny0 / nl, nz / nl}, {u, v}});
        }
    }
    const uint32_t stride = segments + 1;
    for (uint32_t ri = 0; ri + 1 < ringCount; ++ri) {
        for (uint32_t si = 0; si < segments; ++si) {
            const uint32_t a = ri * stride + si, b = a + stride;
            mesh.indices.insert(mesh.indices.end(), {a, b, b + 1, a, b + 1, a + 1});
        }
    }
    return mesh;
}

std::vector<LineVertex> MeshGenerator::CreateWorldGrid(int halfExtent, float spacing) {
    std::vector<LineVertex> lines;
    const float maxCoord = static_cast<float>(halfExtent) * spacing;
    const float y = 0.002f;

    for (int i = -halfExtent; i <= halfExtent; ++i) {
        const float pos = static_cast<float>(i) * spacing;
        const bool isMajor = (i % 4 == 0);
        const std::array<float, 3> color = isMajor
            ? std::array<float, 3>{0.36f, 0.40f, 0.46f}
            : std::array<float, 3>{0.21f, 0.24f, 0.28f};

        lines.push_back({{pos, y, -maxCoord}, color});
        lines.push_back({{pos, y, +maxCoord}, color});
        lines.push_back({{-maxCoord, y, pos}, color});
        lines.push_back({{+maxCoord, y, pos}, color});
    }

    return lines;
}

std::vector<LineVertex> MeshGenerator::CreateUnitBoundsLines(
    const std::array<float, 3>& bmin,
    const std::array<float, 3>& bmax,
    const std::array<float, 3>& color) {
    const std::array<float, 3> c[8]{
        {bmin[0], bmin[1], bmin[2]},
        {bmax[0], bmin[1], bmin[2]},
        {bmax[0], bmax[1], bmin[2]},
        {bmin[0], bmax[1], bmin[2]},
        {bmin[0], bmin[1], bmax[2]},
        {bmax[0], bmin[1], bmax[2]},
        {bmax[0], bmax[1], bmax[2]},
        {bmin[0], bmax[1], bmax[2]}
    };

    const int edges[12][2]{
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };

    std::vector<LineVertex> lines;
    lines.reserve(24);
    for (const auto& e : edges) {
        lines.push_back({c[e[0]], color});
        lines.push_back({c[e[1]], color});
    }
    return lines;
}

MeshData MeshGenerator::CreateCameraModel() {
    MeshData mesh;

    auto addBox = [&](float cx, float cy, float cz, float sx, float sy, float sz) {
        const float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
        const float x0 = cx - hx, x1 = cx + hx;
        const float y0 = cy - hy, y1 = cy + hy;
        const float z0 = cz - hz, z1 = cz + hz;
        AddQuadFlat(mesh, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, {x0, y0, z0}, {0.0f, 0.0f, -1.0f});
        AddQuadFlat(mesh, {x1, y1, z1}, {x0, y1, z1}, {x0, y0, z1}, {x1, y0, z1}, {0.0f, 0.0f,  1.0f});
        AddQuadFlat(mesh, {x0, y1, z1}, {x0, y1, z0}, {x0, y0, z0}, {x0, y0, z1}, {-1.0f, 0.0f, 0.0f});
        AddQuadFlat(mesh, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, {x1, y0, z0}, { 1.0f, 0.0f, 0.0f});
        AddQuadFlat(mesh, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}, {0.0f,  1.0f, 0.0f});
        AddQuadFlat(mesh, {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, {0.0f, -1.0f, 0.0f});
    };

    auto addCylZ = [&](float cx, float cy, float z0, float z1, float r0, float r1, uint32_t segs) {
        for (uint32_t i = 0; i < segs; ++i) {
            const float a0 = (static_cast<float>(i) / segs) * 2.0f * kPi;
            const float a1 = (static_cast<float>(i + 1) / segs) * 2.0f * kPi;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            const std::array<float, 3> p0{cx + c0 * r0, cy + s0 * r0, z0};
            const std::array<float, 3> p1{cx + c1 * r0, cy + s1 * r0, z0};
            const std::array<float, 3> p2{cx + c1 * r1, cy + s1 * r1, z1};
            const std::array<float, 3> p3{cx + c0 * r1, cy + s0 * r1, z1};
            const std::array<float, 3> n0{c0, s0, 0.0f};
            const std::array<float, 3> n1{c1, s1, 0.0f};
            AddTriangleChecked(mesh, p0, p1, p2, n0, n1, n1, {0,0}, {1,0}, {1,1});
            AddTriangleChecked(mesh, p0, p2, p3, n0, n1, n0, {0,0}, {1,1}, {0,1});
            if (r1 > 1e-4f) {
                AddTriangleChecked(mesh, {cx, cy, z1}, p3, p2, {0,0,1}, {0,0,1}, {0,0,1}, {0.5f,0.5f}, {0,0}, {1,0});
            }
            if (r0 > 1e-4f) {
                AddTriangleChecked(mesh, {cx, cy, z0}, p0, p1, {0,0,-1}, {0,0,-1}, {0,0,-1}, {0.5f,0.5f}, {0,0}, {1,0});
            }
        }
    };

    auto addCylX = [&](float x0, float x1, float cy, float cz, float r, uint32_t segs) {
        for (uint32_t i = 0; i < segs; ++i) {
            const float a0 = (static_cast<float>(i) / segs) * 2.0f * kPi;
            const float a1 = (static_cast<float>(i + 1) / segs) * 2.0f * kPi;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            const std::array<float, 3> p0{x0, cy + s0 * r, cz + c0 * r};
            const std::array<float, 3> p1{x0, cy + s1 * r, cz + c1 * r};
            const std::array<float, 3> p2{x1, cy + s1 * r, cz + c1 * r};
            const std::array<float, 3> p3{x1, cy + s0 * r, cz + c0 * r};
            const std::array<float, 3> n0{0.0f, s0, c0};
            const std::array<float, 3> n1{0.0f, s1, c1};
            AddTriangleChecked(mesh, p0, p1, p2, n0, n1, n1, {0,0}, {1,0}, {1,1});
            AddTriangleChecked(mesh, p0, p2, p3, n0, n1, n0, {0,0}, {1,1}, {0,1});
            AddTriangleChecked(mesh, {x0, cy, cz}, p0, p1, {-1,0,0}, {-1,0,0}, {-1,0,0}, {0.5f,0.5f}, {0,0}, {1,0});
            AddTriangleChecked(mesh, {x1, cy, cz}, p3, p2, { 1,0,0}, { 1,0,0}, { 1,0,0}, {0.5f,0.5f}, {0,0}, {1,0});
        }
    };

    // Main cinema camera body chassis (+Z forward)
    addBox(0.0f, 0.0f, -0.05f, 0.44f, 0.34f, 0.56f);
    // Beveled top bridge
    addBox(0.0f, 0.19f, -0.04f, 0.34f, 0.06f, 0.44f);
    // Rear battery pack module
    addBox(0.0f, -0.01f, -0.39f, 0.32f, 0.28f, 0.12f);
    // Bottom tripod quick-release plate
    addBox(0.0f, -0.205f, -0.04f, 0.30f, 0.05f, 0.46f);
    // Carrying handle bar
    addBox(0.0f, 0.27f, -0.04f, 0.10f, 0.04f, 0.32f);
    addBox(0.0f, 0.23f, -0.18f, 0.10f, 0.07f, 0.05f);
    addBox(0.0f, 0.23f,  0.10f, 0.10f, 0.07f, 0.05f);

    // Side optical viewfinder + eyepiece
    addBox(-0.27f, 0.06f, -0.12f, 0.11f, 0.10f, 0.24f);
    addCylZ(-0.27f, 0.06f, -0.34f, -0.24f, 0.052f, 0.038f, 16);

    // Side monitor flip panel (right side accent)
    addBox(0.25f, 0.02f, -0.08f, 0.04f, 0.18f, 0.26f);

    // Iconic twin cinema film reels / magazines on top
    addCylX(-0.075f, 0.075f, 0.36f, -0.18f, 0.145f, 24);
    addCylX(-0.075f, 0.075f, 0.36f,  0.11f, 0.145f, 24);

    // Multi-stage stepped telephoto lens barrel (+Z)
    addCylZ(0.0f, 0.0f, 0.23f, 0.30f, 0.150f, 0.142f, 24); // mount collar
    addCylZ(0.0f, 0.0f, 0.30f, 0.44f, 0.128f, 0.128f, 24); // barrel
    addCylZ(0.0f, 0.0f, 0.44f, 0.51f, 0.140f, 0.140f, 24); // focus ring
    addCylZ(0.0f, 0.0f, 0.51f, 0.60f, 0.132f, 0.136f, 24); // front barrel

    // Flared rectangular cinema matte box / lens hood (+Z)
    const float zB = 0.58f, zF = 0.78f;
    const float bx = 0.17f, by = 0.14f;
    const float fx = 0.28f, fy = 0.22f;
    const float tx = 0.24f, ty = 0.18f;
    // Outer hood walls
    AddQuadFlat(mesh, {-fx, fy, zF}, { fx, fy, zF}, { bx, by, zB}, {-bx, by, zB}, {0.0f,  0.94f, -0.34f});
    AddQuadFlat(mesh, {-bx, -by, zB}, { bx, -by, zB}, { fx, -fy, zF}, {-fx, -fy, zF}, {0.0f, -0.94f, -0.34f});
    AddQuadFlat(mesh, {-fx, -fy, zF}, {-bx, -by, zB}, {-bx, by, zB}, {-fx, fy, zF}, {-0.92f, 0.0f, -0.38f});
    AddQuadFlat(mesh, { bx, -by, zB}, { fx, -fy, zF}, { fx, fy, zF}, { bx, by, zB}, { 0.92f, 0.0f, -0.38f});
    // Hood front lip ring
    AddQuadFlat(mesh, {-fx,  fy, zF}, { fx,  fy, zF}, { tx,  ty, zF}, {-tx,  ty, zF}, {0.0f, 0.0f, 1.0f});
    AddQuadFlat(mesh, {-tx, -ty, zF}, { tx, -ty, zF}, { fx, -fy, zF}, {-fx, -fy, zF}, {0.0f, 0.0f, 1.0f});
    AddQuadFlat(mesh, {-fx, -fy, zF}, {-tx, -ty, zF}, {-tx,  ty, zF}, {-fx,  fy, zF}, {0.0f, 0.0f, 1.0f});
    AddQuadFlat(mesh, { tx, -ty, zF}, { fx, -fy, zF}, { fx,  fy, zF}, { tx,  ty, zF}, {0.0f, 0.0f, 1.0f});
    // Recessed front glass lens disc
    AddQuadFlat(mesh, { tx,  ty, zB + 0.03f}, {-tx,  ty, zB + 0.03f}, {-tx, -ty, zB + 0.03f}, { tx, -ty, zB + 0.03f}, {0.0f, 0.0f, 1.0f});

    // Small recording indicator button on top front
    addBox(0.14f, 0.23f, 0.14f, 0.05f, 0.04f, 0.05f);

    ComputeBounds(mesh);
    return mesh;
}

} // namespace Pi
