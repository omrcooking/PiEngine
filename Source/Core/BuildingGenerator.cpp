#include "Core/BuildingGenerator.hpp"
#include "Core/ImageIO.hpp"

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
Vec3 Normalize(const Vec3& v, const Vec3& fb = {0.0f, 1.0f, 0.0f}) {
    const float l = std::sqrt(Dot(v, v));
    return (l > 1e-6f) ? Vec3{v[0] / l, v[1] / l, v[2] / l} : fb;
}

float Hash2D(int x, int y, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u ^ static_cast<uint32_t>(y) * 668265263u ^ seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
}

// 4-quadrant UV atlas:
//   Q0 (TL): Walls      [0.02..0.48, 0.02..0.48]
//   Q1 (TR): Roof       [0.52..0.98, 0.02..0.48]
//   Q2 (BL): Stone/Base [0.02..0.48, 0.52..0.98]
//   Q3 (BR): Win/Door   [0.52..0.98, 0.52..0.98]
struct UvRect { float u0, v0, u1, v1; };
constexpr UvRect kUvWall {0.02f, 0.02f, 0.48f, 0.48f};
constexpr UvRect kUvRoof {0.52f, 0.02f, 0.98f, 0.48f};
constexpr UvRect kUvStone{0.02f, 0.52f, 0.48f, 0.98f};
constexpr UvRect kUvWin  {0.52f, 0.52f, 0.74f, 0.98f};
constexpr UvRect kUvDoor {0.76f, 0.52f, 0.98f, 0.98f};

struct Vert { Vec3 p, n; std::array<float, 2> uv; };
struct Tri { uint32_t a, b, c; };

class ArchBuilder {
public:
    std::vector<Vert> verts;
    std::vector<Tri> tris;

    uint32_t AddVert(const Vec3& p, const Vec3& n, float u, float v) {
        verts.push_back({p, Normalize(n), {u, v}});
        return static_cast<uint32_t>(verts.size() - 1u);
    }

    void EmitTri(uint32_t i0, uint32_t i1, uint32_t i2, const Vec3& outN) {
        const Vec3 geo = Cross(Sub(verts[i1].p, verts[i0].p), Sub(verts[i2].p, verts[i0].p));
        if (Dot(geo, outN) >= 0.0f) tris.push_back({i0, i1, i2});
        else tris.push_back({i0, i2, i1});
    }

    void AddQuad(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, const UvRect& uv, const Vec3& outN) {
        const uint32_t i0 = AddVert(p0, outN, uv.u0, uv.v1);
        const uint32_t i1 = AddVert(p1, outN, uv.u1, uv.v1);
        const uint32_t i2 = AddVert(p2, outN, uv.u1, uv.v0);
        const uint32_t i3 = AddVert(p3, outN, uv.u0, uv.v0);
        EmitTri(i0, i1, i2, outN);
        EmitTri(i0, i2, i3, outN);
    }

    void AddTri(const Vec3& p0, const Vec3& p1, const Vec3& p2, const UvRect& uv, const Vec3& outN) {
        const uint32_t i0 = AddVert(p0, outN, uv.u0, uv.v1);
        const uint32_t i1 = AddVert(p1, outN, uv.u1, uv.v1);
        const uint32_t i2 = AddVert(p2, outN, (uv.u0 + uv.u1) * 0.5f, uv.v0);
        EmitTri(i0, i1, i2, outN);
    }

    void AddBox(const Vec3& center, const Vec3& size, const UvRect& uv) {
        const float hx = size[0] * 0.5f, hy = size[1] * 0.5f, hz = size[2] * 0.5f;
        const float cx = center[0], cy = center[1], cz = center[2];
        const Vec3 p000{cx - hx, cy - hy, cz - hz}, p100{cx + hx, cy - hy, cz - hz};
        const Vec3 p010{cx - hx, cy + hy, cz - hz}, p110{cx + hx, cy + hy, cz - hz};
        const Vec3 p001{cx - hx, cy - hy, cz + hz}, p101{cx + hx, cy - hy, cz + hz};
        const Vec3 p011{cx - hx, cy + hy, cz + hz}, p111{cx + hx, cy + hy, cz + hz};
        AddQuad(p001, p101, p111, p011, uv, {0, 0, 1});
        AddQuad(p100, p000, p010, p110, uv, {0, 0, -1});
        AddQuad(p101, p100, p110, p111, uv, {1, 0, 0});
        AddQuad(p000, p001, p011, p010, uv, {-1, 0, 0});
        AddQuad(p011, p111, p110, p010, uv, {0, 1, 0});
        AddQuad(p000, p100, p101, p001, uv, {0, -1, 0});
    }

    void AddOrientedBox(const Vec3& center, const Vec3& right, const Vec3& up, const Vec3& fwd,
                        float hx, float hy, float hz, const UvRect& uv) {
        auto pt = [&](float sx, float sy, float sz) {
            return Add(Add(center, Scale(right, sx * hx)), Add(Scale(up, sy * hy), Scale(fwd, sz * hz)));
        };
        const Vec3 rN = Normalize(right), lN = Scale(rN, -1.0f);
        const Vec3 uN = Normalize(up), dN = Scale(uN, -1.0f);
        const Vec3 fN = Normalize(fwd), bN = Scale(fN, -1.0f);
        AddQuad(pt(-1, 1, -1), pt(1, 1, -1), pt(1, 1, 1), pt(-1, 1, 1), uv, uN);
        AddQuad(pt(-1, -1, 1), pt(1, -1, 1), pt(1, -1, -1), pt(-1, -1, -1), uv, dN);
        AddQuad(pt(1, -1, -1), pt(1, 1, -1), pt(1, 1, 1), pt(1, -1, 1), uv, rN);
        AddQuad(pt(-1, -1, 1), pt(-1, 1, 1), pt(-1, 1, -1), pt(-1, -1, -1), uv, lN);
        AddQuad(pt(-1, -1, 1), pt(1, -1, 1), pt(1, 1, 1), pt(-1, 1, 1), uv, fN);
        AddQuad(pt(1, -1, -1), pt(-1, -1, -1), pt(-1, 1, -1), pt(1, 1, -1), uv, bN);
    }

    void AddPyramid(const Vec3& baseCenter, float w, float d, float h, const UvRect& uv) {
        const float hw = w * 0.5f, hd = d * 0.5f;
        const Vec3 c0{baseCenter[0] - hw, baseCenter[1], baseCenter[2] - hd};
        const Vec3 c1{baseCenter[0] + hw, baseCenter[1], baseCenter[2] - hd};
        const Vec3 c2{baseCenter[0] + hw, baseCenter[1], baseCenter[2] + hd};
        const Vec3 c3{baseCenter[0] - hw, baseCenter[1], baseCenter[2] + hd};
        const Vec3 apex{baseCenter[0], baseCenter[1] + h, baseCenter[2]};
        AddTri(c3, c2, apex, uv, Normalize({0, hd, h}));
        AddTri(c1, c0, apex, uv, Normalize({0, hd, -h}));
        AddTri(c2, c1, apex, uv, Normalize({h, hw, 0}));
        AddTri(c0, c3, apex, uv, Normalize({-h, hw, 0}));
        AddQuad(c0, c1, c2, c3, uv, {0, -1, 0});
    }
};

void GenerateBuildingAtlas(BuildingStyle style, uint32_t seed, const std::string& pngPath, std::string& outError) {
    constexpr uint32_t S = 512;
    std::vector<uint8_t> px(static_cast<size_t>(S) * S * 4u, 255);
    auto setPx = [&](uint32_t x, uint32_t y, float r, float g, float b) {
        const size_t i = (static_cast<size_t>(y) * S + x) * 4u;
        px[i + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
        px[i + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
        px[i + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 0.0f, 255.0f));
        px[i + 3] = 255;
    };

    for (uint32_t y = 0; y < S; ++y) {
        const bool bot = (y >= S / 2);
        const float lv = static_cast<float>(y % (S / 2)) / static_cast<float>(S / 2);
        for (uint32_t x = 0; x < S; ++x) {
            const bool right = (x >= S / 2);
            const float lu = static_cast<float>(x % (S / 2)) / static_cast<float>(S / 2);
            const float n = (Hash2D(static_cast<int>(x), static_cast<int>(y), seed) - 0.5f) * 0.06f;
            float r = 0.5f, g = 0.5f, b = 0.5f;

            if (!bot && !right) {
                // Q0: Walls
                if (style == BuildingStyle::AlpineCabin) {
                    const float logF = lv * 10.0f;
                    const int row = static_cast<int>(std::floor(logF));
                    const float f = std::fmod(logF, 1.0f);
                    const float shade = 0.80f + 0.25f * std::sin(f * 3.14159f);
                    const float tint = (Hash2D(row, 11, seed) - 0.5f) * 0.08f;
                    r = (0.48f + tint) * shade + n;
                    g = (0.31f + tint * 0.7f) * shade + n;
                    b = (0.18f + tint * 0.4f) * shade + n;
                    if (f < 0.07f || f > 0.93f) { r *= 0.45f; g *= 0.45f; b *= 0.45f; }
                } else if (style == BuildingStyle::ModernWarehouse) {
                    const float rib = std::sin(lu * 52.0f) * 0.055f;
                    r = 0.56f + rib + n; g = 0.59f + rib + n; b = 0.63f + rib + n;
                } else {
                    // Ashlar masonry stone
                    const float rf = lv * 8.0f;
                    const int row = static_cast<int>(std::floor(rf));
                    const float cf = lu * 5.0f + (row % 2) * 0.5f;
                    const int col = static_cast<int>(std::floor(cf));
                    const float tv = (Hash2D(col, row, seed) - 0.5f) * 0.14f;
                    r = 0.58f + tv + n; g = 0.56f + tv + n; b = 0.52f + tv + n;
                    if (std::fmod(rf, 1.0f) < 0.08f || std::fmod(cf, 1.0f) < 0.06f) {
                        r = 0.34f + n; g = 0.33f + n; b = 0.31f + n;
                    }
                }
            } else if (!bot && right) {
                // Q1: Roof shingles / metal
                if (style == BuildingStyle::ModernWarehouse) {
                    const float rib = std::sin(lu * 44.0f) * 0.05f;
                    r = 0.24f + rib + n; g = 0.29f + rib + n; b = 0.36f + rib + n;
                } else {
                    const float rf = lv * 10.0f;
                    const int row = static_cast<int>(std::floor(rf));
                    const float cf = lu * 8.0f + (row % 2) * 0.5f;
                    const int col = static_cast<int>(std::floor(cf));
                    const float tv = (Hash2D(col, row, seed + 17u) - 0.5f) * 0.10f;
                    const bool isCabin = (style == BuildingStyle::AlpineCabin);
                    r = (isCabin ? 0.38f : 0.30f) + tv + n;
                    g = (isCabin ? 0.18f : 0.20f) + tv * 0.7f + n;
                    b = (isCabin ? 0.14f : 0.17f) + tv * 0.5f + n;
                    if (std::fmod(rf, 1.0f) < 0.09f) { r *= 0.5f; g *= 0.5f; b *= 0.5f; }
                }
            } else if (bot && !right) {
                // Q2: Stone foundation / chimney
                const float rf = lv * 6.0f;
                const int row = static_cast<int>(std::floor(rf));
                const float cf = lu * 4.0f + (row % 2) * 0.5f;
                const int col = static_cast<int>(std::floor(cf));
                const float tv = (Hash2D(col, row, seed + 51u) - 0.5f) * 0.15f;
                r = 0.44f + tv + n; g = 0.43f + tv + n; b = 0.41f + tv + n;
                if (std::fmod(rf, 1.0f) < 0.08f || std::fmod(cf, 1.0f) < 0.06f) {
                    r = 0.26f; g = 0.25f; b = 0.24f;
                }
            } else {
                // Q3: Left half = warm lit multi-pane window, Right half = carved wooden door
                if (lu < 0.5f) {
                    const float wu = lu * 2.0f;
                    const bool frame = (wu < 0.11f || wu > 0.89f || lv < 0.10f || lv > 0.90f ||
                                        std::fabs(wu - 0.5f) < 0.055f || std::fabs(lv - 0.5f) < 0.055f);
                    if (frame) { r = 0.22f + n; g = 0.14f + n; b = 0.08f + n; }
                    else { r = 0.96f; g = 0.78f; b = 0.42f; } // warm cozy amber pane
                } else {
                    const float du = (lu - 0.5f) * 2.0f;
                    const float plank = std::sin(du * 26.0f) * 0.03f;
                    r = 0.28f + plank + n; g = 0.16f + plank + n; b = 0.09f + plank + n;
                    if (du < 0.08f || du > 0.92f || lv < 0.05f || lv > 0.95f) { r = 0.18f; g = 0.10f; b = 0.05f; }
                    const float knob = std::hypot(du - 0.78f, lv - 0.54f);
                    if (knob < 0.055f) { r = 0.88f; g = 0.74f; b = 0.30f; }
                }
            }
            setPx(x, y, r, g, b);
        }
    }
    ImageIO::SavePng(pngPath, S, S, px.data(), outError);
}

} // namespace

bool BuildingGenerator::GenerateAndSave(
    const BuildingParams& params,
    const std::string& outputDir,
    BuildingResult& outResult,
    std::string& outError) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(PathFromUtf8(outputDir), ec);
    if (ec) {
        outError = "Failed to create building output directory: " + outputDir;
        return false;
    }

    const float W = std::max(2.0f, params.width);
    const float D = std::max(2.0f, params.depth);
    const float H = std::max(2.4f, params.height);
    ArchBuilder ab;

    switch (params.style) {
    case BuildingStyle::AlpineCabin: {
        const float foundH = 0.55f;
        const float wallH = H * 0.65f;
        const float roofH = H * 0.52f;
        // Foundation plinth (buries slightly below y=0 for seamless hill placement)
        ab.AddBox({0, foundH * 0.5f - 0.4f, 0}, {W + 0.5f, foundH + 0.8f, D + 0.5f}, kUvStone);
        // Main log walls
        ab.AddBox({0, foundH + wallH * 0.5f, 0}, {W, wallH, D}, kUvWall);
        // Gable triangles front & back
        const float eaveY = foundH + wallH;
        const float ridgeY = eaveY + roofH;
        ab.AddTri({-W * 0.5f, eaveY,  D * 0.5f}, { W * 0.5f, eaveY,  D * 0.5f}, {0, ridgeY,  D * 0.5f}, kUvWall, {0, 0, 1});
        ab.AddTri({ W * 0.5f, eaveY, -D * 0.5f}, {-W * 0.5f, eaveY, -D * 0.5f}, {0, ridgeY, -D * 0.5f}, kUvWall, {0, 0, -1});
        // Dual-slope overhanging gable roof panels
        const float ovX = 0.75f, ovZ = 0.85f;
        const float slopeDx = W * 0.5f + ovX;
        const float slopeLen = std::hypot(slopeDx, roofH + 0.25f);
        const float slopeAng = std::atan2(roofH, W * 0.5f);
        const float midY = eaveY + roofH * 0.5f - 0.05f;
        const float midX = slopeDx * 0.46f;
        // Left slope
        ab.AddOrientedBox({-midX, midY, 0},
            {std::cos(slopeAng), std::sin(slopeAng), 0},
            {-std::sin(slopeAng), std::cos(slopeAng), 0},
            {0, 0, 1}, slopeLen * 0.54f, 0.14f, D * 0.5f + ovZ, kUvRoof);
        // Right slope
        ab.AddOrientedBox({ midX, midY, 0},
            {std::cos(slopeAng), -std::sin(slopeAng), 0},
            {std::sin(slopeAng), std::cos(slopeAng), 0},
            {0, 0, 1}, slopeLen * 0.54f, 0.14f, D * 0.5f + ovZ, kUvRoof);
        // Front porch deck + 2 timber posts + front door + warm windows
        ab.AddBox({0, foundH * 0.5f - 0.35f, D * 0.5f + 0.85f}, {W * 0.65f, foundH + 0.7f, 1.5f}, kUvStone);
        ab.AddBox({-W * 0.28f, foundH + wallH * 0.5f, D * 0.5f + 1.35f}, {0.22f, wallH, 0.22f}, kUvWall);
        ab.AddBox({ W * 0.28f, foundH + wallH * 0.5f, D * 0.5f + 1.35f}, {0.22f, wallH, 0.22f}, kUvWall);
        ab.AddBox({0, foundH + 1.1f, D * 0.5f + 0.04f}, {1.25f, 2.2f, 0.12f}, kUvDoor);
        ab.AddBox({-W * 0.32f, foundH + wallH * 0.55f, D * 0.5f + 0.04f}, {1.05f, 1.05f, 0.10f}, kUvWin);
        ab.AddBox({ W * 0.32f, foundH + wallH * 0.55f, D * 0.5f + 0.04f}, {1.05f, 1.05f, 0.10f}, kUvWin);
        ab.AddBox({ W * 0.5f + 0.04f, foundH + wallH * 0.55f, 0.0f}, {0.10f, 1.1f, 1.25f}, kUvWin);
        ab.AddBox({-W * 0.5f - 0.04f, foundH + wallH * 0.55f, 0.0f}, {0.10f, 1.1f, 1.25f}, kUvWin);
        // Stone chimney rising through roof
        ab.AddBox({W * 0.28f, eaveY + roofH * 0.55f, -D * 0.22f}, {0.95f, roofH + 2.2f, 0.95f}, kUvStone);
        break;
    }
    case BuildingStyle::Watchtower: {
        const float tw = std::min(W, D) * 0.65f;
        const float th = H * 2.15f;
        // Flared stone base
        ab.AddBox({0, 0.4f, 0}, {tw * 1.28f, 2.4f, tw * 1.28f}, kUvStone);
        // Tall stone shaft
        ab.AddBox({0, 1.6f + th * 0.42f, 0}, {tw, th * 0.84f, tw}, kUvWall);
        // Cantilevered timber observation deck
        const float deckY = 1.6f + th * 0.84f;
        const float dw = tw * 1.48f;
        ab.AddBox({0, deckY + 0.22f, 0}, {dw, 0.44f, dw}, kUvStone);
        const float postH = 2.4f;
        for (float sx : {-1.0f, 1.0f}) {
            for (float sz : {-1.0f, 1.0f}) {
                ab.AddBox({sx * (dw * 0.44f), deckY + 0.44f + postH * 0.5f, sz * (dw * 0.44f)}, {0.28f, postH, 0.28f}, kUvWall);
            }
        }
        // Railings
        const float ry = deckY + 0.44f + 0.95f;
        ab.AddBox({0, ry,  dw * 0.44f}, {dw * 0.92f, 0.16f, 0.16f}, kUvWall);
        ab.AddBox({0, ry, -dw * 0.44f}, {dw * 0.92f, 0.16f, 0.16f}, kUvWall);
        ab.AddBox({ dw * 0.44f, ry, 0}, {0.16f, 0.16f, dw * 0.92f}, kUvWall);
        ab.AddBox({-dw * 0.44f, ry, 0}, {0.16f, 0.16f, dw * 0.92f}, kUvWall);
        // Cozy beacon window
        ab.AddBox({0, deckY - 1.5f, tw * 0.5f + 0.04f}, {0.85f, 1.1f, 0.10f}, kUvWin);
        // Steep pyramid roof
        ab.AddPyramid({0, deckY + 0.44f + postH, 0}, dw * 1.18f, dw * 1.18f, 2.7f, kUvRoof);
        break;
    }
    case BuildingStyle::StoneArch: {
        const float pierW = 1.6f;
        const float span = std::max(4.6f, W * 0.85f);
        const float archR = span * 0.5f;
        const float pierH = H * 0.90f;
        const float thick = std::max(1.8f, D * 0.36f);
        // Left & right massive piers
        ab.AddBox({-archR - pierW * 0.5f, pierH * 0.5f - 0.5f, 0}, {pierW, pierH + 1.0f, thick}, kUvStone);
        ab.AddBox({ archR + pierW * 0.5f, pierH * 0.5f - 0.5f, 0}, {pierW, pierH + 1.0f, thick}, kUvStone);
        // Semicircular segmented stone arch (10 voussoir blocks)
        constexpr int kSegs = 10;
        constexpr float kPi = 3.14159265f;
        for (int i = 0; i < kSegs; ++i) {
            const float a = kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(kSegs);
            const float cx = -std::cos(a) * (archR + 0.38f);
            const float cy = pierH + std::sin(a) * (archR + 0.38f);
            const Vec3 r{std::cos(a), -std::sin(a), 0};
            const Vec3 u{std::sin(a),  std::cos(a), 0};
            ab.AddOrientedBox({cx, cy, 0}, r, u, {0, 0, 1}, 0.52f, (kPi * archR / kSegs) * 0.56f, thick * 0.48f, kUvWall);
        }
        // Top stone lintel & crenellations
        const float topY = pierH + archR + 0.95f;
        ab.AddBox({0, topY, 0}, {span + pierW * 2.0f + 0.3f, 0.72f, thick + 0.25f}, kUvStone);
        const int merlons = 5;
        for (int m = 0; m < merlons; ++m) {
            const float mx = -archR - pierW * 0.6f + (span + pierW * 1.2f) * (static_cast<float>(m) / (merlons - 1));
            ab.AddBox({mx, topY + 0.65f, 0}, {0.75f, 0.62f, thick * 0.92f}, kUvWall);
        }
        break;
    }
    case BuildingStyle::ModernWarehouse: {
        const float wh = H * 1.15f;
        ab.AddBox({0, -0.25f, 0}, {W + 0.6f, 0.9f, D + 0.6f}, kUvStone);
        ab.AddBox({0, 0.2f + wh * 0.5f, 0}, {W, wh, D}, kUvWall);
        ab.AddBox({0, 0.2f + wh + 0.22f, 0}, {W + 0.8f, 0.44f, D + 0.8f}, kUvRoof);
        // Wide bay door + upper clerestory window strip
        ab.AddBox({0, 1.85f, D * 0.5f + 0.05f}, {W * 0.42f, 3.3f, 0.12f}, kUvDoor);
        ab.AddBox({0, 0.2f + wh * 0.82f, D * 0.5f + 0.05f}, {W * 0.82f, 0.75f, 0.10f}, kUvWin);
        break;
    }
    }

    const std::string base = params.name.empty() ? "Building" : params.name;
    const fs::path objPath = PathFromUtf8(outputDir) / (base + ".obj");
    const fs::path pngPath = PathFromUtf8(outputDir) / (base + "_albedo.png");

    std::ofstream obj(objPath, std::ios::binary | std::ios::trunc);
    if (!obj.is_open()) {
        outError = "Failed to open building OBJ for writing: " + objPath.string();
        return false;
    }
    obj << "# Pi Engine Procedural Building (" << base << ")\n";
    obj << std::fixed << std::setprecision(4);
    for (const Vert& v : ab.verts) {
        obj << "v " << v.p[0] << ' ' << v.p[1] << ' ' << (-v.p[2]) << '\n';
        obj << "vt " << v.uv[0] << ' ' << (1.0f - v.uv[1]) << '\n';
        obj << "vn " << v.n[0] << ' ' << v.n[1] << ' ' << (-v.n[2]) << '\n';
    }
    for (const Tri& t : ab.tris) {
        const uint32_t i0 = t.a + 1u, i1 = t.c + 1u, i2 = t.b + 1u;
        obj << "f " << i0 << '/' << i0 << '/' << i0 << ' '
            << i1 << '/' << i1 << '/' << i1 << ' '
            << i2 << '/' << i2 << '/' << i2 << '\n';
    }
    obj.close();
    if (!obj.good()) {
        outError = "I/O error writing building OBJ.";
        return false;
    }

    std::string pngErr;
    GenerateBuildingAtlas(params.style, params.seed, pngPath.string(), pngErr);

    outResult.meshObjPath = objPath.generic_string();
    outResult.albedoPngPath = pngPath.generic_string();
    outResult.vertexCount = static_cast<uint32_t>(ab.verts.size());
    outResult.triangleCount = static_cast<uint32_t>(ab.tris.size());
    return true;
}

} // namespace Pi
