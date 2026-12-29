#include "Core/EnvironmentScatter.hpp"
#include "Core/ImageIO.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/SceneSerializer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <random>
#include <string_view>
#include <vector>

namespace Pi {

namespace {

constexpr float kPi = 3.14159265358979323846f;

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 Normalize(const Vec3& v) {
    const float len = std::sqrt(Dot(v, v));
    if (len <= 1e-6f) return {0.0f, 1.0f, 0.0f};
    return {v.x / len, v.y / len, v.z / len};
}

// Writes RH CCW OBJ geometry (negated Z, flipped V) so ModelLoader::LoadObj restores exact LH DX12 geometry & CW front faces.
struct RhObjBuilder {
    struct Vert { Vec3 p; float u, v; Vec3 n; };
    std::vector<Vert> verts;
    std::vector<std::array<uint32_t, 3>> tris;

    uint32_t AddVert(const Vec3& lhPos, float u, float v, const Vec3& lhNormal) {
        verts.push_back({{lhPos.x, lhPos.y, -lhPos.z}, u, 1.0f - v, Normalize({lhNormal.x, lhNormal.y, -lhNormal.z})});
        return static_cast<uint32_t>(verts.size()); // 1-indexed for OBJ
    }

    // Ensures RH triangle normal agrees with outwardHintRh.
    void AddTriRhOutward(uint32_t i0, uint32_t i1, uint32_t i2, const Vec3& outwardHintLh) {
        const Vec3& p0 = verts[i0 - 1].p;
        const Vec3& p1 = verts[i1 - 1].p;
        const Vec3& p2 = verts[i2 - 1].p;
        const Vec3 nRh = Cross(p1 - p0, p2 - p0);
        const Vec3 hintRh{outwardHintLh.x, outwardHintLh.y, -outwardHintLh.z};
        if (Dot(nRh, hintRh) < 0.0f) {
            std::swap(i1, i2);
        }
        tris.push_back({i0, i1, i2});
    }

    void AddFlatTri(const Vec3& a, const Vec3& b, const Vec3& c, float u0, float v0, float u1, float v1, float u2, float v2, const Vec3& outwardHintLh) {
        const Vec3 aRh{a.x, a.y, -a.z};
        const Vec3 bRh{b.x, b.y, -b.z};
        const Vec3 cRh{c.x, c.y, -c.z};
        Vec3 nRh = Cross(bRh - aRh, cRh - aRh);
        const Vec3 hintRh{outwardHintLh.x, outwardHintLh.y, -outwardHintLh.z};
        Vec3 nLh = Normalize({nRh.x, nRh.y, -nRh.z});
        if (Dot(nRh, hintRh) < 0.0f) {
            nLh = nLh * -1.0f;
            const uint32_t i0 = AddVert(a, u0, v0, nLh);
            const uint32_t i1 = AddVert(c, u2, v2, nLh);
            const uint32_t i2 = AddVert(b, u1, v1, nLh);
            tris.push_back({i0, i1, i2});
        } else {
            const uint32_t i0 = AddVert(a, u0, v0, nLh);
            const uint32_t i1 = AddVert(b, u1, v1, nLh);
            const uint32_t i2 = AddVert(c, u2, v2, nLh);
            tris.push_back({i0, i1, i2});
        }
    }

    bool WriteTo(const std::filesystem::path& path, const std::string& header, std::string& outError) const {
        std::ofstream obj(path, std::ios::binary | std::ios::trunc);
        if (!obj.is_open()) {
            outError = "Failed to open scatter OBJ for writing: " + path.string();
            return false;
        }
        obj << "# " << header << "\n" << std::fixed << std::setprecision(4);
        for (const auto& v : verts) {
            obj << "v " << v.p.x << ' ' << v.p.y << ' ' << v.p.z << '\n';
        }
        for (const auto& v : verts) {
            obj << "vt " << v.u << ' ' << v.v << '\n';
        }
        for (const auto& v : verts) {
            obj << "vn " << v.n.x << ' ' << v.n.y << ' ' << v.n.z << '\n';
        }
        for (const auto& t : tris) {
            obj << "f " << t[0] << '/' << t[0] << '/' << t[0] << ' '
                << t[1] << '/' << t[1] << '/' << t[1] << ' '
                << t[2] << '/' << t[2] << '/' << t[2] << '\n';
        }
        obj.close();
        if (!obj.good()) {
            outError = "I/O error writing scatter OBJ: " + path.string();
            return false;
        }
        return true;
    }
};

float HashFloat(uint32_t x, uint32_t y) {
    uint32_t h = (x * 374761393u) ^ (y * 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
}

bool EnsureProceduralRock(const std::filesystem::path& dir, std::string& outObjPath, std::string& outError) {
    const std::filesystem::path objPath = dir / "ProceduralRock.obj";
    outObjPath = objPath.generic_string();
    std::error_code ec;
    if (std::filesystem::exists(objPath, ec) && std::filesystem::file_size(objPath, ec) > 64) {
        return true;
    }

    RhObjBuilder b;
    constexpr int kRings = 6;
    constexpr int kSegs = 9;
    std::vector<Vec3> grid((kRings + 1) * (kSegs + 1));

    for (int r = 0; r <= kRings; ++r) {
        const float phi = kPi * static_cast<float>(r) / static_cast<float>(kRings);
        for (int s = 0; s <= kSegs; ++s) {
            const int sWrap = (s == kSegs) ? 0 : s;
            const float theta = 2.0f * kPi * static_cast<float>(sWrap) / static_cast<float>(kSegs);
            const Vec3 unitDir{std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta)};
            const float n = 0.72f + 0.34f * std::sin(unitDir.x * 3.1f + 0.7f) * std::cos(unitDir.z * 2.7f - 0.3f)
                          + 0.18f * (HashFloat(static_cast<uint32_t>(r * 17 + sWrap), 91u) - 0.5f);
            const float rx = unitDir.x * n * 1.15f;
            float ry = unitDir.y * n * 0.78f;
            if (ry < -0.35f) ry = -0.35f + (ry + 0.35f) * 0.35f; // flatter seated underside
            const float rz = unitDir.z * n * 1.05f;
            grid[static_cast<size_t>(r) * (kSegs + 1) + s] = {rx, ry + 0.38f, rz};
        }
    }

    for (int r = 0; r < kRings; ++r) {
        for (int s = 0; s < kSegs; ++s) {
            const Vec3& p00 = grid[static_cast<size_t>(r) * (kSegs + 1) + s];
            const Vec3& p10 = grid[static_cast<size_t>(r) * (kSegs + 1) + s + 1];
            const Vec3& p01 = grid[static_cast<size_t>(r + 1) * (kSegs + 1) + s];
            const Vec3& p11 = grid[static_cast<size_t>(r + 1) * (kSegs + 1) + s + 1];
            const Vec3 center = (p00 + p10 + p01 + p11) * 0.25f - Vec3{0.0f, 0.38f, 0.0f};
            if (r > 0) {
                b.AddFlatTri(p00, p10, p01, 0.2f, 0.2f, 0.8f, 0.2f, 0.2f, 0.8f, center);
            }
            if (r < kRings - 1) {
                b.AddFlatTri(p10, p11, p01, 0.8f, 0.2f, 0.8f, 0.8f, 0.2f, 0.8f, center);
            }
        }
    }

    if (!b.WriteTo(objPath, "Pi Engine Procedural Rock", outError)) return false;
    ModelLoader::ClearCache();
    return true;
}

bool EnsureProceduralPineTree(
    const std::filesystem::path& dir,
    std::string& outObjPath,
    std::string& outAlbedoPath,
    std::string& outError) {
    const std::filesystem::path objPath = dir / "ProceduralPineTree.obj";
    const std::filesystem::path texPath = dir / "ProceduralPineTree_albedo.png";
    outObjPath = objPath.generic_string();
    outAlbedoPath = texPath.generic_string();

    std::error_code ec;
    if (!std::filesystem::exists(texPath, ec) || std::filesystem::file_size(texPath, ec) < 64) {
        constexpr uint32_t kW = 64, kH = 128;
        std::vector<uint8_t> rgba(static_cast<size_t>(kW) * kH * 4, 255);
        for (uint32_t y = 0; y < kH; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kH - 1);
            for (uint32_t x = 0; x < kW; ++x) {
                const float n = HashFloat(x, y);
                float r = 0.0f, g = 0.0f, bl = 0.0f;
                if (v < 0.35f) {
                    // Warm pine bark (bottom strip UV v in [0, 0.35])
                    const float grain = 0.85f + 0.30f * n;
                    r = 0.36f * grain;
                    g = 0.23f * grain;
                    bl = 0.14f * grain;
                } else {
                    // Deep-to-sunlit conifer needles (upper strip UV v in [0.35, 1.0])
                    const float t = (v - 0.35f) / 0.65f;
                    const float speckle = 0.86f + 0.28f * n;
                    r = (0.10f + 0.10f * t) * speckle;
                    g = (0.28f + 0.20f * t) * speckle;
                    bl = (0.11f + 0.05f * t) * speckle;
                }
                const size_t idx = (static_cast<size_t>(y) * kW + x) * 4;
                rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
                rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
                rgba[idx + 2] = static_cast<uint8_t>(std::clamp(bl * 255.0f, 0.0f, 255.0f));
                rgba[idx + 3] = 255;
            }
        }
        if (!ImageIO::SavePng(texPath.string(), kW, kH, rgba.data(), outError)) return false;
    }

    if (std::filesystem::exists(objPath, ec) && std::filesystem::file_size(objPath, ec) > 64) {
        return true;
    }

    RhObjBuilder b;
    // Note: ImageIO PNG row 0 is top (v=0 in LoadObj after 1-v? Wait: OBJ vt v=1 maps to LoadObj v=0 -> PNG row 0; OBJ vt v=0 maps to LoadObj v=1 -> PNG row H-1!).
    // In our RhObjBuilder, AddVert writes (1 - v), so passing v=0.15 maps to LoadObj v=0.15 (bark strip at top of PNG y < 0.35),
    // and passing v=0.70 maps to LoadObj v=0.70 (pine needles at bottom of PNG y >= 0.35)!
    auto addCone = [&](float yBase, float yTop, float rBase, int segs, float uvBase, float uvTip) {
        const Vec3 apex{0.0f, yTop, 0.0f};
        for (int i = 0; i < segs; ++i) {
            const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(segs);
            const float a1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(segs);
            const Vec3 p0{std::cos(a0) * rBase, yBase, std::sin(a0) * rBase};
            const Vec3 p1{std::cos(a1) * rBase, yBase, std::sin(a1) * rBase};
            const float aMid = (a0 + a1) * 0.5f;
            const Vec3 outHint{std::cos(aMid), 0.38f, std::sin(aMid)};
            b.AddFlatTri(p0, p1, apex, static_cast<float>(i) / segs, uvBase,
                         static_cast<float>(i + 1) / segs, uvBase,
                         (static_cast<float>(i) + 0.5f) / segs, uvTip, outHint);
            // Underside cap so tree never looks hollow from uphill angles
            const Vec3 center{0.0f, yBase, 0.0f};
            b.AddFlatTri(p0, p1, center, 0.5f, uvBase, 0.6f, uvBase, 0.55f, uvBase + 0.05f, {0.0f, -1.0f, 0.0f});
        }
    };

    // Trunk cylinder (bark UV v in [0.05, 0.30])
    constexpr int kTrunkSegs = 7;
    const float rBot = 0.24f, rTop = 0.14f, hTrunk = 2.1f;
    for (int i = 0; i < kTrunkSegs; ++i) {
        const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kTrunkSegs);
        const float a1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(kTrunkSegs);
        const Vec3 b0{std::cos(a0) * rBot, -0.25f, std::sin(a0) * rBot};
        const Vec3 b1{std::cos(a1) * rBot, -0.25f, std::sin(a1) * rBot};
        const Vec3 t0{std::cos(a0) * rTop, hTrunk, std::sin(a0) * rTop};
        const Vec3 t1{std::cos(a1) * rTop, hTrunk, std::sin(a1) * rTop};
        const float aMid = (a0 + a1) * 0.5f;
        const Vec3 outHint{std::cos(aMid), 0.0f, std::sin(aMid)};
        b.AddFlatTri(b0, b1, t0, 0.1f, 0.05f, 0.9f, 0.05f, 0.1f, 0.28f, outHint);
        b.AddFlatTri(b1, t1, t0, 0.9f, 0.05f, 0.9f, 0.28f, 0.1f, 0.28f, outHint);
    }

    // 3 overlapping layered conifer tiers (needle UV v in [0.42, 0.96])
    addCone(1.55f, 4.15f, 1.95f, 9, 0.42f, 0.72f);
    addCone(2.85f, 5.45f, 1.50f, 9, 0.50f, 0.84f);
    addCone(4.10f, 6.75f, 1.02f, 8, 0.62f, 0.96f);

    if (!b.WriteTo(objPath, "Pi Engine Procedural Pine Tree", outError)) return false;
    ModelLoader::ClearCache();
    return true;
}

float SampleImageBilinear(const ImageRGBA& img, float u, float v) {
    u = std::clamp(u, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    const float fx = u * static_cast<float>(img.width - 1);
    const float fy = v * static_cast<float>(img.height - 1);
    const uint32_t x0 = static_cast<uint32_t>(std::floor(fx));
    const uint32_t y0 = static_cast<uint32_t>(std::floor(fy));
    const uint32_t x1 = std::min(x0 + 1u, img.width - 1u);
    const uint32_t y1 = std::min(y0 + 1u, img.height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    auto at = [&](uint32_t x, uint32_t y) -> float {
        const size_t idx = (static_cast<size_t>(y) * img.width + x) * 4u;
        return static_cast<float>(img.pixels[idx]) / 255.0f;
    };
    const float c00 = at(x0, y0), c10 = at(x1, y0), c01 = at(x0, y1), c11 = at(x1, y1);
    const float c0 = c00 + (c10 - c00) * tx;
    const float c1 = c01 + (c11 - c01) * tx;
    return c0 + (c1 - c0) * ty;
}

} // namespace

const char* ScatterPresetName(ScatterPreset preset) {
    switch (preset) {
    case ScatterPreset::Rocks:      return "Rocks";
    case ScatterPreset::PineTrees:  return "PineTrees";
    case ScatterPreset::Crates:     return "Crates";
    case ScatterPreset::CustomMesh: return "CustomMesh";
    case ScatterPreset::Prefab:     return "Prefab";
    default:                        return "PineTrees";
    }
}

bool EnvironmentScatter::ScatterOnScene(
    Scene& scene,
    const ScatterParams& params,
    ScatterResult& outResult,
    std::string& outError) {
    outResult = ScatterResult{};
    if (params.count == 0) {
        outError = "Scatter count must be > 0.";
        return false;
    }

    const std::string outDirStr = params.outputDir.empty() ? "Assets/Scatter" : params.outputDir;
    const std::filesystem::path outDir = PathFromUtf8(outDirStr);
    if (params.preset == ScatterPreset::Rocks || params.preset == ScatterPreset::PineTrees) {
        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        if (ec) {
            outError = "Failed to create scatter output directory: " + outDirStr;
            return false;
        }
    }

    std::string meshPath;
    std::string albedoPath;
    if (params.preset == ScatterPreset::Rocks) {
        if (!EnsureProceduralRock(outDir, meshPath, outError)) return false;
        outResult.generatedAssetPath = meshPath;
    } else if (params.preset == ScatterPreset::PineTrees) {
        if (!EnsureProceduralPineTree(outDir, meshPath, albedoPath, outError)) return false;
        outResult.generatedAssetPath = meshPath;
    } else if (params.preset == ScatterPreset::CustomMesh || params.preset == ScatterPreset::Prefab) {
        if (params.templatePath.empty()) {
            outError = "Template path is required for CustomMesh/Prefab scatter preset.";
            return false;
        }
        meshPath = params.templatePath;
    }

    bool hasHeightmap = false;
    ImageRGBA heightImg;
    if (!params.heightmapPngPath.empty()) {
        std::string imgErr;
        if (ImageIO::LoadPng(params.heightmapPngPath, heightImg, imgErr) && heightImg.width > 1 && heightImg.height > 1) {
            hasHeightmap = true;
        } else {
            outError = "Failed to load heightmap PNG: " + params.heightmapPngPath + (imgErr.empty() ? "" : " (" + imgErr + ")");
            return false;
        }
    }

    const float halfArea = std::max(1.0f, params.areaHalfExtent);
    const float hmHalf = std::max(1.0f, params.heightmapHalfExtent);
    const float minDist = std::max(0.1f, params.minSpacing);
    const float minDistSq = minDist * minDist;
    const float sMin = std::min(params.scaleMin, params.scaleMax);
    const float sMax = std::max(params.scaleMin, params.scaleMax);

    std::mt19937 rng(params.seed);
    std::uniform_real_distribution<float> distPos(-halfArea, halfArea);
    std::uniform_real_distribution<float> distYaw(0.0f, 360.0f);
    std::uniform_real_distribution<float> distScale(std::max(0.05f, sMin), std::max(0.05f, sMax));
    std::uniform_real_distribution<float> distTilt(-4.5f, 4.5f);
    std::uniform_real_distribution<float> distShade(0.86f, 1.12f);

    struct PlacedPt { float x, y, z, yaw, scale, tiltX, tiltZ, shade; };
    std::vector<PlacedPt> placed;
    placed.reserve(params.count);

    const uint32_t maxAttempts = std::max(params.count * 30u, 200u);
    for (uint32_t attempt = 0; attempt < maxAttempts && placed.size() < params.count; ++attempt) {
        const float wx = distPos(rng);
        const float wz = distPos(rng);

        bool tooClose = false;
        for (const auto& p : placed) {
            const float dx = wx - p.x;
            const float dz = wz - p.z;
            if (dx * dx + dz * dz < minDistSq) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) continue;

        float wy = params.baseY;
        if (hasHeightmap) {
            const float u = wx / (2.0f * hmHalf) + 0.5f;
            const float v = wz / (2.0f * hmHalf) + 0.5f;
            if (u < 0.02f || u > 0.98f || v < 0.02f || v > 0.98f) continue;

            const float h01 = SampleImageBilinear(heightImg, u, v);
            if (h01 < params.minHeightNorm || h01 > params.maxHeightNorm) continue;

            const float texel = 1.0f / static_cast<float>(heightImg.width);
            const float hx = SampleImageBilinear(heightImg, u + texel, v);
            const float hz = SampleImageBilinear(heightImg, u, v + texel);
            const float worldStep = std::max(2.0f * hmHalf * texel, 0.01f);
            const float hSpan = std::max(params.heightMaxY - params.heightMinY, 1.0f);
            const float slope = std::hypot(hx - h01, hz - h01) * hSpan / worldStep;
            if (slope > params.maxSlope) continue;

            wy = params.heightMinY + h01 * (params.heightMaxY - params.heightMinY);
        }

        placed.push_back({wx, wy, wz, distYaw(rng), distScale(rng), distTilt(rng), distTilt(rng), distShade(rng)});
    }

    if (placed.empty()) {
        outError = "No valid scatter positions found (check minSpacing, maxSlope, height range, or areaHalfExtent).";
        return false;
    }

    const std::string groupLabel = params.groupName.empty() ? ScatterPresetName(params.preset) : params.groupName;
    Entity& group = scene.CreateEntity(groupLabel, PrimitiveType::Empty);
    const uint32_t groupId = group.id;
    group.tag = params.tag;
    outResult.groupEntityId = groupId;

    for (size_t i = 0; i < placed.size(); ++i) {
        const auto& pt = placed[i];
        const std::string instName = groupLabel + "_" + std::to_string(i + 1);

        if (params.preset == ScatterPreset::Prefab) {
            uint32_t rootId = 0;
            std::string pErr;
            if (!SceneSerializer::SpawnPrefab(scene, params.templatePath, {pt.x, pt.y, pt.z}, rootId, pErr) || rootId == 0) {
                continue;
            }
            if (Entity* se = scene.FindEntity(rootId)) {
                scene.SetParent(rootId, groupId);
                se->transform.rotationDeg[1] += pt.yaw;
                se->transform.scale[0] *= pt.scale;
                se->transform.scale[1] *= pt.scale;
                se->transform.scale[2] *= pt.scale;
                if (!params.tag.empty() && se->tag.empty()) se->tag = params.tag;
            }
            ++outResult.spawnedCount;
            continue;
        }

        PrimitiveType prim = PrimitiveType::CustomMesh;
        if (params.preset == ScatterPreset::Crates) prim = PrimitiveType::Cube;

        Entity& e = scene.CreateEntity(instName, prim);
        e.tag = params.tag;
        e.transform.position = {pt.x, pt.y, pt.z};
        e.transform.rotationDeg = {pt.tiltX * 0.4f, pt.yaw, pt.tiltZ * 0.4f};
        e.transform.scale = {pt.scale, pt.scale, pt.scale};

        if (params.preset == ScatterPreset::Rocks) {
            e.meshPath = meshPath;
            e.transform.position[1] -= 0.14f * pt.scale; // sink slightly into ground
            e.transform.scale = {pt.scale * 1.1f, pt.scale * (0.75f + 0.35f * pt.shade), pt.scale};
            e.material.baseColor = {0.48f * pt.shade, 0.46f * pt.shade, 0.43f * pt.shade};
            e.material.roughness = 0.88f;
            e.material.metallic = 0.0f;
            e.material.noiseStrength = 0.18f;
            e.material.noiseScale = 4.5f;
            if (params.addPhysics) {
                e.physics.enabled = true;
                e.physics.motionType = PhysicsMotionType::Static;
                e.physics.shapeType = PhysicsShapeType::Box;
            }
        } else if (params.preset == ScatterPreset::PineTrees) {
            e.meshPath = meshPath;
            e.transform.position[1] -= 0.12f * pt.scale; // seat roots in slope
            e.transform.scale = {pt.scale, pt.scale * (0.90f + 0.25f * pt.shade), pt.scale};
            e.material.baseColor = {pt.shade, pt.shade, pt.shade};
            e.material.texturePath = albedoPath;
            e.material.roughness = 0.84f;
            e.material.metallic = 0.0f;
            if (params.addPhysics) {
                e.physics.enabled = true;
                e.physics.motionType = PhysicsMotionType::Static;
                e.physics.shapeType = PhysicsShapeType::Cylinder;
            }
        } else if (params.preset == ScatterPreset::Crates) {
            e.transform.position[1] += 0.5f * pt.scale;
            e.material.baseColor = {0.58f * pt.shade, 0.40f * pt.shade, 0.22f * pt.shade};
            e.material.roughness = 0.78f;
            e.material.metallic = 0.0f;
            if (params.addPhysics) {
                e.physics.enabled = true;
                e.physics.motionType = PhysicsMotionType::Static;
                e.physics.shapeType = PhysicsShapeType::Box;
            }
        } else if (params.preset == ScatterPreset::CustomMesh) {
            e.meshPath = meshPath;
            e.material.baseColor = {1.0f, 1.0f, 1.0f};
            if (params.addPhysics) {
                e.physics.enabled = true;
                e.physics.motionType = PhysicsMotionType::Static;
                e.physics.shapeType = PhysicsShapeType::Box;
            }
        }

        scene.SetParent(e.id, groupId);
        ++outResult.spawnedCount;
    }

    return outResult.spawnedCount > 0;
}

} // namespace Pi
