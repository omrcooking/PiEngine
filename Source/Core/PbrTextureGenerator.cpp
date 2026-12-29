#include "Core/PbrTextureGenerator.hpp"
#include "Core/ImageIO.hpp"
#include "Core/MaterialAsset.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <string_view>
#include <vector>

namespace Pi {

namespace {

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

int WrapMod(int v, int period) {
    const int r = v % period;
    return r < 0 ? r + period : r;
}

float HashTile(int x, int y, int period, uint32_t seed) {
    const uint32_t wx = static_cast<uint32_t>(WrapMod(x, period));
    const uint32_t wy = static_cast<uint32_t>(WrapMod(y, period));
    uint32_t h = wx * 374761393u ^ wy * 668265263u ^ seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
}

float TileNoise(float u, float v, int period, uint32_t seed) {
    const float x = u * static_cast<float>(period);
    const float y = v * static_cast<float>(period);
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    float fx = x - static_cast<float>(xi);
    float fy = y - static_cast<float>(yi);
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);

    const float v00 = HashTile(xi,     yi,     period, seed);
    const float v10 = HashTile(xi + 1, yi,     period, seed);
    const float v01 = HashTile(xi,     yi + 1, period, seed);
    const float v11 = HashTile(xi + 1, yi + 1, period, seed);
    const float a = v00 + (v10 - v00) * fx;
    const float b = v01 + (v11 - v01) * fx;
    return a + (b - a) * fy;
}

float TileFbm(float u, float v, int basePeriod, int octaves, uint32_t seed) {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    int period = basePeriod;
    for (int i = 0; i < octaves; ++i) {
        sum += TileNoise(u, v, period, seed + static_cast<uint32_t>(i) * 131u) * amp;
        norm += amp;
        period *= 2;
        amp *= 0.5f;
    }
    return norm > 1e-6f ? (sum / norm) : 0.0f;
}

float TileVoronoiEdge(float u, float v, int cells, uint32_t seed, float& outCellId) {
    const float x = u * static_cast<float>(cells);
    const float y = v * static_cast<float>(cells);
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    float f1 = 10.0f, f2 = 10.0f;
    float bestId = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int cx = xi + dx;
            const int cy = yi + dy;
            const float px = static_cast<float>(cx) + 0.15f + 0.70f * HashTile(cx, cy, cells, seed);
            const float py = static_cast<float>(cy) + 0.15f + 0.70f * HashTile(cx, cy, cells, seed + 53u);
            const float d = std::hypot(px - x, py - y);
            if (d < f1) {
                f2 = f1;
                f1 = d;
                bestId = HashTile(cx, cy, cells, seed + 997u);
            } else if (d < f2) {
                f2 = d;
            }
        }
    }
    outCellId = bestId;
    return f2 - f1;
}

std::array<float, 3> Lerp3(const std::array<float, 3>& a, const std::array<float, 3>& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

} // namespace

const char* PbrTexturePresetName(PbrTexturePreset preset) {
    switch (preset) {
    case PbrTexturePreset::Brick:       return "Brick";
    case PbrTexturePreset::Concrete:    return "Concrete";
    case PbrTexturePreset::Asphalt:     return "Asphalt";
    case PbrTexturePreset::WoodPlanks:  return "WoodPlanks";
    case PbrTexturePreset::Cobblestone: return "Cobblestone";
    case PbrTexturePreset::SciFiPanels: return "SciFiPanels";
    case PbrTexturePreset::Marble:      return "Marble";
    case PbrTexturePreset::GrassSoil:   return "GrassSoil";
    default:                            return "Brick";
    }
}

bool PbrTextureGenerator::GenerateSet(
    PbrTexturePreset preset,
    const std::string& baseName,
    const std::string& outputDir,
    uint32_t resolution,
    uint32_t seed,
    PbrTextureResult& outResult,
    std::string& outError) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(PathFromUtf8(outputDir), ec);
    if (ec) {
        outError = "Failed to create texture output directory: " + outputDir;
        return false;
    }

    const uint32_t sz = std::clamp(resolution, 64u, 1024u);
    const size_t pxCount = static_cast<size_t>(sz) * sz;
    std::vector<float> height(pxCount, 0.5f);
    std::vector<uint8_t> albedo(pxCount * 4, 255);
    std::vector<uint8_t> rough(pxCount * 4, 255);
    std::vector<uint8_t> ao(pxCount * 4, 255);
    std::vector<uint8_t> normal(pxCount * 4, 255);

    float normalStrength = 3.2f;
    float baseMetallic = 0.0f;

    for (uint32_t y = 0; y < sz; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(sz);
        for (uint32_t x = 0; x < sz; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(sz);
            const float nFine = TileFbm(u, v, 8, 4, seed);
            const float nMacro = TileFbm(u, v, 4, 3, seed + 41u);

            std::array<float, 3> col{0.6f, 0.6f, 0.6f};
            float h = 0.5f;
            float r = 0.65f;
            float o = 1.0f;

            switch (preset) {
            case PbrTexturePreset::Brick: {
                normalStrength = 3.0f;
                const int rows = 8;
                const int cols = 4;
                const float ry = v * rows;
                const int rowIdx = static_cast<int>(std::floor(ry));
                const float fy = ry - static_cast<float>(rowIdx);
                const float rx = u * cols + ((rowIdx % 2) ? 0.5f : 0.0f);
                const int colIdx = static_cast<int>(std::floor(rx));
                const float fx = rx - static_cast<float>(colIdx);
                const float mx = std::min(fx, 1.0f - fx);
                const float my = std::min(fy, 1.0f - fy);
                const float brickMask = std::clamp(std::min((mx - 0.025f) / 0.035f, (my - 0.050f) / 0.045f), 0.0f, 1.0f);
                const float bid = HashTile(colIdx, rowIdx, cols * rows, seed + 17u);
                const auto bCol = Lerp3({0.58f, 0.24f, 0.16f}, {0.74f, 0.36f, 0.24f}, bid);
                col = Lerp3({0.68f, 0.65f, 0.60f}, bCol, brickMask);
                const float var = (nFine - 0.5f) * 0.16f;
                col = {col[0] + var, col[1] + var * 0.8f, col[2] + var * 0.7f};
                h = brickMask * (0.72f + 0.28f * nFine);
                r = 0.88f - brickMask * 0.16f + (nFine - 0.5f) * 0.12f;
                o = 0.72f + 0.28f * brickMask;
                break;
            }
            case PbrTexturePreset::Concrete: {
                normalStrength = 2.4f;
                const float pores = std::clamp((nFine - 0.30f) * 1.4f, 0.0f, 1.0f);
                const float tone = 0.52f + (nMacro - 0.5f) * 0.22f - (1.0f - pores) * 0.10f;
                col = {tone, tone * 1.01f, tone * 1.03f};
                h = pores * 0.6f + nMacro * 0.4f;
                r = 0.76f + (1.0f - pores) * 0.18f;
                o = 0.78f + 0.22f * pores;
                break;
            }
            case PbrTexturePreset::Asphalt: {
                normalStrength = 3.6f;
                const float grit = HashTile(static_cast<int>(x), static_cast<int>(y), static_cast<int>(sz), seed + 71u);
                const float val = 0.17f + (nMacro - 0.5f) * 0.09f + grit * 0.11f;
                col = {val, val * 1.01f, val * 1.04f};
                h = grit * 0.55f + nFine * 0.45f;
                r = 0.52f + grit * 0.35f;
                o = 0.72f + 0.28f * h;
                break;
            }
            case PbrTexturePreset::WoodPlanks: {
                normalStrength = 3.2f;
                const int planks = 6;
                const float py = v * planks;
                const int pIdx = static_cast<int>(std::floor(py));
                const float fy = py - static_cast<float>(pIdx);
                const float seam = std::clamp(std::min(fy, 1.0f - fy) / 0.035f, 0.0f, 1.0f);
                const float pid = HashTile(pIdx, 0, planks, seed + 33u);
                const float grain = 0.5f + 0.5f * std::sin((v * 48.0f + TileFbm(u, v, 4, 3, seed + pIdx) * 8.0f) * 3.14159f);
                const auto wA = Lerp3({0.46f, 0.30f, 0.17f}, {0.62f, 0.42f, 0.24f}, pid);
                col = Lerp3({wA[0] * 0.72f, wA[1] * 0.72f, wA[2] * 0.72f}, wA, grain);
                col = Lerp3({0.14f, 0.09f, 0.05f}, col, seam);
                h = seam * (0.65f + 0.35f * grain);
                r = 0.58f + (1.0f - grain) * 0.22f;
                o = 0.50f + 0.50f * seam;
                break;
            }
            case PbrTexturePreset::Cobblestone: {
                normalStrength = 5.0f;
                float cid = 0.0f;
                const float edge = TileVoronoiEdge(u, v, 6, seed + 91u, cid);
                const float stone = std::clamp((edge - 0.05f) / 0.09f, 0.0f, 1.0f);
                const auto sc = Lerp3({0.42f, 0.41f, 0.39f}, {0.62f, 0.59f, 0.54f}, cid);
                col = Lerp3({0.22f, 0.23f, 0.21f}, sc, stone);
                const float var = (nFine - 0.5f) * 0.10f;
                col = {col[0] + var, col[1] + var, col[2] + var};
                h = stone * (0.75f + 0.25f * nFine);
                r = 0.85f - stone * 0.22f;
                o = 0.46f + 0.54f * stone;
                break;
            }
            case PbrTexturePreset::SciFiPanels: {
                normalStrength = 3.8f;
                baseMetallic = 0.78f;
                const float gx = std::fmod(u * 4.0f, 1.0f);
                const float gy = std::fmod(v * 4.0f, 1.0f);
                const float bevel = std::clamp(std::min(std::min(gx, 1.0f - gx), std::min(gy, 1.0f - gy)) / 0.06f, 0.0f, 1.0f);
                const float accent = ((static_cast<int>(u * 4.0f) + static_cast<int>(v * 4.0f)) % 3 == 0) ? 1.0f : 0.0f;
                const auto pCol = Lerp3({0.40f, 0.44f, 0.50f}, {0.26f, 0.36f, 0.54f}, accent * 0.45f);
                col = Lerp3({0.14f, 0.16f, 0.20f}, pCol, bevel);
                col = {col[0] + (nFine - 0.5f) * 0.05f, col[1] + (nFine - 0.5f) * 0.05f, col[2] + (nFine - 0.5f) * 0.05f};
                h = bevel * 0.85f + nFine * 0.15f;
                r = 0.26f + (1.0f - bevel) * 0.32f + nFine * 0.14f;
                o = 0.55f + 0.45f * bevel;
                break;
            }
            case PbrTexturePreset::Marble: {
                normalStrength = 1.2f;
                const float vein = std::pow(std::fabs(std::sin((u * 3.0f + v * 2.0f + nFine * 2.4f) * 3.14159f)), 0.35f);
                col = Lerp3({0.44f, 0.45f, 0.48f}, {0.92f, 0.91f, 0.89f}, vein);
                h = 0.8f + vein * 0.2f;
                r = 0.12f + (1.0f - vein) * 0.18f;
                o = 0.90f + 0.10f * vein;
                break;
            }
            case PbrTexturePreset::GrassSoil: {
                normalStrength = 3.4f;
                const float grassMask = std::clamp((nMacro - 0.32f) / 0.28f, 0.0f, 1.0f);
                const auto soil = Lerp3({0.30f, 0.22f, 0.14f}, {0.42f, 0.31f, 0.20f}, nFine);
                const auto grass = Lerp3({0.26f, 0.48f, 0.18f}, {0.46f, 0.68f, 0.26f}, nFine);
                col = Lerp3(soil, grass, grassMask);
                h = nFine * 0.7f + grassMask * 0.3f;
                r = 0.86f - grassMask * 0.12f;
                o = 0.62f + 0.38f * h;
                break;
            }
            }

            const size_t i = static_cast<size_t>(y) * sz + x;
            height[i] = std::clamp(h, 0.0f, 1.0f);
            albedo[i * 4 + 0] = static_cast<uint8_t>(std::clamp(col[0] * 255.0f, 0.0f, 255.0f));
            albedo[i * 4 + 1] = static_cast<uint8_t>(std::clamp(col[1] * 255.0f, 0.0f, 255.0f));
            albedo[i * 4 + 2] = static_cast<uint8_t>(std::clamp(col[2] * 255.0f, 0.0f, 255.0f));
            albedo[i * 4 + 3] = 255;

            const uint8_t rv = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
            rough[i * 4 + 0] = rv; rough[i * 4 + 1] = rv; rough[i * 4 + 2] = rv; rough[i * 4 + 3] = 255;

            const uint8_t ov = static_cast<uint8_t>(std::clamp(o * 255.0f, 0.0f, 255.0f));
            ao[i * 4 + 0] = ov; ao[i * 4 + 1] = ov; ao[i * 4 + 2] = ov; ao[i * 4 + 3] = 255;
        }
    }

    // Wrap-around 3x3 Sobel normal map
    auto hSample = [&](int x, int y) -> float {
        const int wx = WrapMod(x, static_cast<int>(sz));
        const int wy = WrapMod(y, static_cast<int>(sz));
        return height[static_cast<size_t>(wy) * sz + static_cast<size_t>(wx)];
    };
    for (uint32_t y = 0; y < sz; ++y) {
        for (uint32_t x = 0; x < sz; ++x) {
            const int ix = static_cast<int>(x), iy = static_cast<int>(y);
            const float tl = hSample(ix - 1, iy - 1), tc = hSample(ix, iy - 1), tr = hSample(ix + 1, iy - 1);
            const float ml = hSample(ix - 1, iy),                                mr = hSample(ix + 1, iy);
            const float bl = hSample(ix - 1, iy + 1), bc = hSample(ix, iy + 1), br = hSample(ix + 1, iy + 1);
            const float gx = (tr + 2.0f * mr + br) - (tl + 2.0f * ml + bl);
            const float gy = (bl + 2.0f * bc + br) - (tl + 2.0f * tc + tr);
            float nx = -gx * normalStrength;
            float ny = -gy * normalStrength;
            float nz = 1.0f;
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= len; ny /= len; nz /= len;
            const size_t i = static_cast<size_t>(y) * sz + x;
            normal[i * 4 + 0] = static_cast<uint8_t>(std::clamp((nx * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            normal[i * 4 + 1] = static_cast<uint8_t>(std::clamp((ny * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            normal[i * 4 + 2] = static_cast<uint8_t>(std::clamp((nz * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            normal[i * 4 + 3] = 255;
        }
    }

    const std::string name = baseName.empty() ? PbrTexturePresetName(preset) : baseName;
    const fs::path base = PathFromUtf8(outputDir);
    const fs::path pAlb = base / (name + "_albedo.png");
    const fs::path pNrm = base / (name + "_normal.png");
    const fs::path pRgh = base / (name + "_roughness.png");
    const fs::path pAo  = base / (name + "_ao.png");
    const fs::path pMat = base / (name + ".pimat");

    if (!ImageIO::SavePng(pAlb.string(), sz, sz, albedo.data(), outError) ||
        !ImageIO::SavePng(pNrm.string(), sz, sz, normal.data(), outError) ||
        !ImageIO::SavePng(pRgh.string(), sz, sz, rough.data(), outError) ||
        !ImageIO::SavePng(pAo.string(),  sz, sz, ao.data(), outError)) {
        return false;
    }

    MaterialComponent mat;
    mat.baseColor = {1.0f, 1.0f, 1.0f};
    mat.roughness = 0.90f;
    mat.metallic = baseMetallic;
    mat.texturePath = pAlb.generic_string();
    mat.normalMapPath = pNrm.generic_string();
    mat.roughnessMapPath = pRgh.generic_string();
    mat.aoMapPath = pAo.generic_string();
    if (!MaterialAsset::SaveToFile(mat, pMat.string(), outError)) {
        return false;
    }

    outResult.albedoPath = pAlb.generic_string();
    outResult.normalPath = pNrm.generic_string();
    outResult.roughnessPath = pRgh.generic_string();
    outResult.aoPath = pAo.generic_string();
    outResult.pimatPath = pMat.generic_string();
    return true;
}

} // namespace Pi
