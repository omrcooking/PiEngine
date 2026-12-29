#include "Core/SplineMeshGenerator.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Spline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string_view>
#include <vector>

namespace Pi {

namespace {

using Vec3 = std::array<float, 3>;

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

Vec3 Add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Scale(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec3 Normalize(const Vec3& v, const Vec3& fallback = {0.0f, 1.0f, 0.0f}) {
    const float len = std::sqrt(Dot(v, v));
    return (len > 1e-6f) ? Vec3{v[0] / len, v[1] / len, v[2] / len} : fallback;
}

float Hash2D(int x, int z, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u
               ^ static_cast<uint32_t>(z) * 668265263u
               ^ seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
}

struct HeightSampler {
    bool valid = false;
    uint32_t w = 0;
    uint32_t h = 0;
    float halfExt = 60.0f;
    float minY = 0.0f;
    float maxY = 24.0f;
    std::vector<float> grid;

    float Sample(float wx, float wz) const {
        if (!valid || w < 2 || h < 2) return 0.0f;
        const float u = std::clamp((wx + halfExt) / (2.0f * halfExt), 0.0f, 1.0f);
        const float v = std::clamp((wz + halfExt) / (2.0f * halfExt), 0.0f, 1.0f);
        const float fx = u * static_cast<float>(w - 1);
        const float fz = v * static_cast<float>(h - 1);
        const uint32_t x0 = static_cast<uint32_t>(std::floor(fx));
        const uint32_t z0 = static_cast<uint32_t>(std::floor(fz));
        const uint32_t x1 = std::min(x0 + 1u, w - 1u);
        const uint32_t z1 = std::min(z0 + 1u, h - 1u);
        const float tx = fx - static_cast<float>(x0);
        const float tz = fz - static_cast<float>(z0);
        const float h00 = grid[static_cast<size_t>(z0) * w + x0];
        const float h10 = grid[static_cast<size_t>(z0) * w + x1];
        const float h01 = grid[static_cast<size_t>(z1) * w + x0];
        const float h11 = grid[static_cast<size_t>(z1) * w + x1];
        const float a = h00 + (h10 - h00) * tx;
        const float b = h01 + (h11 - h01) * tx;
        return a + (b - a) * tz;
    }
};

struct Vert {
    Vec3 p;
    Vec3 n;
    std::array<float, 2> uv;
};

struct Tri {
    uint32_t a, b, c; // stored in LH CW front-facing order; emitted (a, c, b) for LoadObj flip
};

class MeshBuilder {
public:
    std::vector<Vert> verts;
    std::vector<Tri> tris;

    uint32_t AddVert(const Vec3& p, const Vec3& n, float u, float v) {
        verts.push_back({p, Normalize(n), {u, v}});
        return static_cast<uint32_t>(verts.size() - 1u);
    }

    // Guarantees LH DX12 CW front-facing winding matching desiredOutNormal!
    void EmitOrientedTri(uint32_t i0, uint32_t i1, uint32_t i2, const Vec3& outNormal) {
        const Vec3 e1 = Sub(verts[i1].p, verts[i0].p);
        const Vec3 e2 = Sub(verts[i2].p, verts[i0].p);
        const Vec3 geoN = Cross(e1, e2);
        if (Dot(geoN, outNormal) >= 0.0f) {
            tris.push_back({i0, i1, i2});
        } else {
            tris.push_back({i0, i2, i1});
        }
    }

    void AddQuad(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3,
                 float u0, float v0, float u1, float v1, const Vec3& outNormal) {
        const uint32_t i0 = AddVert(p0, outNormal, u0, v0);
        const uint32_t i1 = AddVert(p1, outNormal, u1, v0);
        const uint32_t i2 = AddVert(p2, outNormal, u1, v1);
        const uint32_t i3 = AddVert(p3, outNormal, u0, v1);
        EmitOrientedTri(i0, i1, i2, outNormal);
        EmitOrientedTri(i0, i2, i3, outNormal);
    }

    void AddBox(const Vec3& center, const Vec3& right, const Vec3& up, const Vec3& fwd,
                float hx, float hy, float hz, float uvScale) {
        auto pt = [&](float sx, float sy, float sz) {
            return Add(Add(center, Scale(right, sx * hx)), Add(Scale(up, sy * hy), Scale(fwd, sz * hz)));
        };
        const Vec3 rN = Normalize(right), lN = Scale(rN, -1.0f);
        const Vec3 uN = Normalize(up), dN = Scale(uN, -1.0f);
        const Vec3 fN = Normalize(fwd), bN = Scale(fN, -1.0f);
        const float us = std::max(0.25f, uvScale);
        // +Y top
        AddQuad(pt(-1, 1, -1), pt(1, 1, -1), pt(1, 1, 1), pt(-1, 1, 1), 0, 0, hx * 2 / us, hz * 2 / us, uN);
        // -Y bottom
        AddQuad(pt(-1, -1, 1), pt(1, -1, 1), pt(1, -1, -1), pt(-1, -1, -1), 0, 0, hx * 2 / us, hz * 2 / us, dN);
        // +X right
        AddQuad(pt(1, -1, -1), pt(1, 1, -1), pt(1, 1, 1), pt(1, -1, 1), 0, 0, hy * 2 / us, hz * 2 / us, rN);
        // -X left
        AddQuad(pt(-1, -1, 1), pt(-1, 1, 1), pt(-1, 1, -1), pt(-1, -1, -1), 0, 0, hy * 2 / us, hz * 2 / us, lN);
        // +Z front
        AddQuad(pt(-1, -1, 1), pt(-1, 1, 1), pt(1, 1, 1), pt(1, -1, 1), 0, 0, hx * 2 / us, hy * 2 / us, fN);
        // -Z back
        AddQuad(pt(1, -1, -1), pt(1, 1, -1), pt(-1, 1, -1), pt(-1, -1, -1), 0, 0, hx * 2 / us, hy * 2 / us, bN);
    }
};

struct ProfilePoint {
    float x;
    float y;
    float u;
};

void BuildCrossSection(SplineMeshProfile profile, float width, float thickness, std::vector<ProfilePoint>& outPts) {
    outPts.clear();
    const float w = std::max(0.4f, width);
    const float hw = w * 0.5f;
    const float th = std::max(0.15f, thickness);
    switch (profile) {
    case SplineMeshProfile::Road:
        outPts = {
            {-hw * 1.16f, -th * 1.45f, 0.00f},
            {-hw * 1.00f,  0.07f,      0.08f},
            {-hw * 0.90f,  0.03f,      0.14f},
            { 0.0f,        0.06f,      0.50f},
            { hw * 0.90f,  0.03f,      0.86f},
            { hw * 1.00f,  0.07f,      0.92f},
            { hw * 1.16f, -th * 1.45f, 1.00f},
        };
        break;
    case SplineMeshProfile::DirtTrail:
        outPts = {
            {-hw * 1.18f, -th * 1.2f, 0.00f},
            {-hw * 0.85f,  0.02f,     0.18f},
            { 0.0f,        0.07f,     0.50f},
            { hw * 0.85f,  0.02f,     0.82f},
            { hw * 1.18f, -th * 1.2f, 1.00f},
        };
        break;
    case SplineMeshProfile::StoneWall: {
        const float wh = std::max(1.2f, th * 4.2f);
        outPts = {
            {-hw,        -0.45f,      0.00f},
            {-hw,         wh * 0.86f, 0.28f},
            {-hw * 0.78f, wh,         0.38f},
            { hw * 0.78f, wh,         0.62f},
            { hw,         wh * 0.86f, 0.72f},
            { hw,        -0.45f,      1.00f},
        };
        break;
    }
    case SplineMeshProfile::Bridge: {
        // Closed thick timber deck slab (top + sides + bottom)
        const float d = std::max(0.32f, th);
        outPts = {
            {-hw, -d,   0.00f},
            {-hw,  0.0f, 0.12f},
            { hw,  0.0f, 0.88f},
            { hw, -d,   1.00f},
            {-hw, -d,   1.00f},
        };
        break;
    }
    }
}

void GenerateProfileAlbedo(SplineMeshProfile profile, const std::string& pngPath, std::string& outError) {
    constexpr uint32_t S = 256;
    std::vector<uint8_t> px(static_cast<size_t>(S) * S * 4u, 255);
    auto setPx = [&](uint32_t x, uint32_t y, float r, float g, float b) {
        const size_t i = (static_cast<size_t>(y) * S + x) * 4u;
        px[i + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
        px[i + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
        px[i + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 0.0f, 255.0f));
        px[i + 3] = 255;
    };

    for (uint32_t y = 0; y < S; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(S - 1u);
        for (uint32_t x = 0; x < S; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(S - 1u);
            const float n = (Hash2D(static_cast<int>(x), static_cast<int>(y), 91u) - 0.5f) * 0.08f;
            float r = 0.5f, g = 0.5f, b = 0.5f;

            switch (profile) {
            case SplineMeshProfile::Road: {
                // Dark asphalt + concrete curbs + crisp edge lines + dashed yellow centerline
                r = 0.19f + n; g = 0.20f + n; b = 0.22f + n;
                if (u < 0.11f || u > 0.89f) {
                    r = 0.56f + n * 0.6f; g = 0.55f + n * 0.6f; b = 0.52f + n * 0.6f;
                } else if (std::fabs(u - 0.16f) < 0.015f || std::fabs(u - 0.84f) < 0.015f) {
                    r = 0.90f; g = 0.90f; b = 0.88f;
                } else if (std::fabs(u - 0.50f) < 0.016f && (std::fmod(v * 2.0f, 1.0f) < 0.55f)) {
                    r = 0.95f; g = 0.78f; b = 0.20f;
                }
                break;
            }
            case SplineMeshProfile::Bridge: {
                // Warm weathered timber planks with plank seams & wood grain
                const float plankPos = v * 10.0f;
                const int plankIdx = static_cast<int>(std::floor(plankPos));
                const float seamV = std::fmod(plankPos, 1.0f);
                const float plankVar = (Hash2D(plankIdx, 17, 301u) - 0.5f) * 0.12f;
                const float grain = std::sin(u * 38.0f + plankVar * 20.0f) * 0.03f;
                r = 0.46f + plankVar + grain + n * 0.4f;
                g = 0.31f + plankVar * 0.7f + grain + n * 0.4f;
                b = 0.19f + plankVar * 0.4f + n * 0.3f;
                if (seamV < 0.055f || seamV > 0.945f) {
                    r *= 0.42f; g *= 0.42f; b *= 0.42f;
                }
                break;
            }
            case SplineMeshProfile::StoneWall: {
                // Ashlar masonry stone blocks
                const float rowF = v * 6.0f;
                const int row = static_cast<int>(std::floor(rowF));
                const float off = (row % 2) * 0.5f;
                const float colF = u * 4.0f + off;
                const int col = static_cast<int>(std::floor(colF));
                const float bv = std::fmod(rowF, 1.0f);
                const float bu = std::fmod(colF, 1.0f);
                const float tint = (Hash2D(col, row, 512u) - 0.5f) * 0.16f;
                r = 0.56f + tint + n; g = 0.54f + tint + n; b = 0.50f + tint + n;
                if (bv < 0.07f || bu < 0.05f) {
                    r = 0.32f + n * 0.4f; g = 0.31f + n * 0.4f; b = 0.29f + n * 0.4f;
                }
                break;
            }
            case SplineMeshProfile::DirtTrail: {
                // Warm earthy trail fading gently to grass at edges
                const float edge = std::clamp(std::fabs(u - 0.5f) * 2.0f, 0.0f, 1.0f);
                const float gMix = std::clamp((edge - 0.65f) / 0.35f, 0.0f, 1.0f);
                const float dr = 0.48f + n, dg = 0.36f + n, db = 0.22f + n * 0.7f;
                const float gr = 0.38f + n, gg = 0.56f + n, gb = 0.26f + n * 0.5f;
                r = dr + (gr - dr) * gMix;
                g = dg + (gg - dg) * gMix;
                b = db + (gb - db) * gMix;
                break;
            }
            }
            setPx(x, y, r, g, b);
        }
    }
    ImageIO::SavePng(pngPath, S, S, px.data(), outError);
}

} // namespace

bool SplineMeshGenerator::GenerateAndSave(
    const SplineComponent& spline,
    const SplineMeshParams& params,
    const std::string& outputDir,
    SplineMeshResult& outResult,
    std::string& outError) {
    if (spline.points.size() < 2) {
        outError = "Spline must contain at least 2 control points.";
        return false;
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(PathFromUtf8(outputDir), ec);
    if (ec) {
        outError = "Failed to create spline mesh output directory: " + outputDir;
        return false;
    }

    const int sps = std::clamp(params.samplesPerSegment, 4, 48);
    std::vector<Vec3> path = SplineEvaluator::SamplePolyline(spline, sps);
    if (path.size() < 2) {
        outError = "Failed to sample spline polyline.";
        return false;
    }

    HeightSampler hm;
    if (!params.heightmapPath.empty()) {
        ImageRGBA img;
        std::string hmErr;
        if (ImageIO::LoadPng(params.heightmapPath, img, hmErr) && img.width >= 2 && img.height >= 2) {
            hm.valid = true;
            hm.w = img.width;
            hm.h = img.height;
            hm.halfExt = std::max(4.0f, params.heightmapHalfExtent);
            hm.minY = params.heightMinY;
            hm.maxY = (params.heightMaxY > params.heightMinY + 0.01f) ? params.heightMaxY : (params.heightMinY + 1.0f);
            hm.grid.resize(static_cast<size_t>(hm.w) * hm.h);
            const float rangeY = hm.maxY - hm.minY;
            for (size_t i = 0; i < hm.grid.size(); ++i) {
                hm.grid[i] = hm.minY + (static_cast<float>(img.pixels[i * 4u]) / 255.0f) * rangeY;
            }
        }
    }

    if (params.conformToTerrain && hm.valid && params.profile != SplineMeshProfile::Bridge) {
        for (Vec3& pt : path) {
            pt[1] = hm.Sample(pt[0], pt[2]) + params.heightOffset;
        }
    }

    std::vector<float> arcLen(path.size(), 0.0f);
    for (size_t i = 1; i < path.size(); ++i) {
        const Vec3 d = Sub(path[i], path[i - 1]);
        arcLen[i] = arcLen[i - 1] + std::sqrt(Dot(d, d));
    }
    const float totalLen = arcLen.back();
    if (totalLen < 0.05f) {
        outError = "Spline path length is too short.";
        return false;
    }

    std::vector<ProfilePoint> profile;
    BuildCrossSection(params.profile, params.width, params.thickness, profile);
    const size_t pCount = profile.size();
    const float tileLen = std::max(0.5f, params.uvTileLength);

    MeshBuilder mb;
    std::vector<Vec3> rights(path.size(), {1.0f, 0.0f, 0.0f});
    std::vector<Vec3> fwds(path.size(), {0.0f, 0.0f, 1.0f});
    const Vec3 worldUp{0.0f, 1.0f, 0.0f};

    for (size_t i = 0; i < path.size(); ++i) {
        const Vec3 prev = (i > 0) ? path[i - 1] : path[i];
        const Vec3 next = (i + 1 < path.size()) ? path[i + 1] : path[i];
        Vec3 fwd = Sub(next, prev);
        fwd[1] *= 0.25f; // keep bank level horizontally
        fwd = Normalize(fwd, {0.0f, 0.0f, 1.0f});
        Vec3 right = Normalize(Cross(worldUp, fwd), {1.0f, 0.0f, 0.0f});
        fwds[i] = fwd;
        rights[i] = right;
    }

    // Emit flat-shaded oriented strip quads along cross-section profile for razor-sharp curbs & edges
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const float v0 = arcLen[i] / tileLen;
        const float v1 = arcLen[i + 1] / tileLen;
        for (size_t j = 0; j + 1 < pCount; ++j) {
            const Vec3 p00 = Add(Add(path[i],     Scale(rights[i],     profile[j].x)),     Scale(worldUp, profile[j].y));
            const Vec3 p01 = Add(Add(path[i],     Scale(rights[i],     profile[j + 1].x)), Scale(worldUp, profile[j + 1].y));
            const Vec3 p10 = Add(Add(path[i + 1], Scale(rights[i + 1], profile[j].x)),     Scale(worldUp, profile[j].y));
            const Vec3 p11 = Add(Add(path[i + 1], Scale(rights[i + 1], profile[j + 1].x)), Scale(worldUp, profile[j + 1].y));

            const Vec3 sideVec = Sub(p01, p00);
            const Vec3 segVec = Sub(p10, p00);
            // Compute outward normal: for cross-section swept Left->Right along +fwd, Up = cross(fwd, right) -> +Y!
            Vec3 outN = Normalize(Cross(segVec, sideVec), worldUp);
            mb.AddQuad(p00, p01, p11, p10, profile[j].u, v0, profile[j + 1].u, v1, outN);
        }
    }

    // Add guardrails, posts & vertical support piers for Bridge profile
    if (params.profile == SplineMeshProfile::Bridge) {
        const float hw = std::max(0.4f, params.width) * 0.5f;
        const float railH = 0.92f;
        const float railW = 0.14f;
        const float railThick = 0.10f;
        for (size_t i = 0; i + 1 < path.size(); ++i) {
            const Vec3 mid = Scale(Add(path[i], path[i + 1]), 0.5f);
            const Vec3 segD = Sub(path[i + 1], path[i]);
            const float segL = std::sqrt(Dot(segD, segD));
            if (segL < 0.05f) continue;
            const Vec3 segF = Scale(segD, 1.0f / segL);
            const Vec3 segR = Normalize(Cross(worldUp, segF), {1.0f, 0.0f, 0.0f});
            const Vec3 segU = Normalize(Cross(segF, segR), worldUp);
            for (float side : {-1.0f, 1.0f}) {
                const Vec3 rc = Add(Add(mid, Scale(segR, side * (hw - railW))), Scale(segU, railH));
                mb.AddBox(rc, segR, segU, segF, railW, railThick, segL * 0.52f, 2.0f);
                const Vec3 lc = Add(Add(mid, Scale(segR, side * (hw - railW))), Scale(segU, railH * 0.50f));
                mb.AddBox(lc, segR, segU, segF, railW * 0.7f, railThick * 0.7f, segL * 0.52f, 2.0f);
            }
        }

        // Fence posts every ~3.5m & sturdy square piers plunging to terrain/lakebed every ~9.5m
        float nextPost = 0.0f;
        float nextPier = 0.0f;
        for (size_t i = 0; i < path.size(); ++i) {
            if (arcLen[i] >= nextPost || i == path.size() - 1u) {
                for (float side : {-1.0f, 1.0f}) {
                    const Vec3 pc = Add(Add(path[i], Scale(rights[i], side * (hw - railW))), Scale(worldUp, railH * 0.55f));
                    mb.AddBox(pc, rights[i], worldUp, fwds[i], railW * 1.15f, railH * 0.55f, railW * 1.15f, 2.0f);
                }
                nextPost = arcLen[i] + 3.5f;
            }
            if (arcLen[i] >= nextPier || i == path.size() - 1u) {
                const float groundY = hm.valid ? (hm.Sample(path[i][0], path[i][2]) - 1.5f) : (path[i][1] - 10.0f);
                const float topY = path[i][1] - std::max(0.32f, params.thickness) + 0.18f;
                if (topY > groundY + 0.4f) {
                    const float pH = topY - groundY;
                    for (float side : {-1.0f, 1.0f}) {
                        Vec3 baseC = Add(path[i], Scale(rights[i], side * (hw * 0.72f)));
                        baseC[1] = groundY + pH * 0.5f;
                        mb.AddBox(baseC, rights[i], worldUp, fwds[i], 0.34f, pH * 0.5f, 0.34f, 3.0f);
                    }
                }
                nextPier = arcLen[i] + 9.5f;
            }
        }
    }

    const std::string baseName = params.name.empty() ? "SplineMesh" : params.name;
    const fs::path objPath = PathFromUtf8(outputDir) / (baseName + ".obj");
    const fs::path albedoPath = PathFromUtf8(outputDir) / (baseName + "_albedo.png");

    std::ofstream obj(objPath, std::ios::binary | std::ios::trunc);
    if (!obj.is_open()) {
        outError = "Failed to open spline mesh OBJ for writing: " + objPath.string();
        return false;
    }
    obj << "# Pi Engine Procedural Spline Mesh (" << baseName << ")\n";
    obj << std::fixed << std::setprecision(4);
    for (const Vert& v : mb.verts) {
        obj << "v " << v.p[0] << ' ' << v.p[1] << ' ' << (-v.p[2]) << '\n';
        obj << "vt " << v.uv[0] << ' ' << (1.0f - v.uv[1]) << '\n';
        obj << "vn " << v.n[0] << ' ' << v.n[1] << ' ' << (-v.n[2]) << '\n';
    }
    // Emit (a, c, b) so ModelLoader::LoadObj flips winding back to (a, b, c) LH CW!
    for (const Tri& t : mb.tris) {
        const uint32_t i0 = t.a + 1u;
        const uint32_t i1 = t.c + 1u;
        const uint32_t i2 = t.b + 1u;
        obj << "f " << i0 << '/' << i0 << '/' << i0 << ' '
            << i1 << '/' << i1 << '/' << i1 << ' '
            << i2 << '/' << i2 << '/' << i2 << '\n';
    }
    obj.close();
    if (!obj.good()) {
        outError = "I/O error writing spline mesh OBJ.";
        return false;
    }

    std::string pngErr;
    GenerateProfileAlbedo(params.profile, albedoPath.string(), pngErr);

    outResult.meshObjPath = objPath.generic_string();
    outResult.albedoPngPath = albedoPath.generic_string();
    outResult.vertexCount = static_cast<uint32_t>(mb.verts.size());
    outResult.triangleCount = static_cast<uint32_t>(mb.tris.size());
    outResult.pathLength = totalLen;
    return true;
}

} // namespace Pi
