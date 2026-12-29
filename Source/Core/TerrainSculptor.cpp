#include "Core/TerrainSculptor.hpp"
#include "Core/ImageIO.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <random>
#include <string_view>

namespace Pi {

namespace {

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

float Hash2D(int x, int z, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u
               ^ static_cast<uint32_t>(z) * 668265263u
               ^ seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
}

float ValueNoise2D(float x, float z, uint32_t seed) {
    const int xi = static_cast<int>(std::floor(x));
    const int zi = static_cast<int>(std::floor(z));
    float fx = x - static_cast<float>(xi);
    float fz = z - static_cast<float>(zi);
    fx = fx * fx * (3.0f - 2.0f * fx);
    fz = fz * fz * (3.0f - 2.0f * fz);
    const float v00 = Hash2D(xi, zi, seed);
    const float v10 = Hash2D(xi + 1, zi, seed);
    const float v01 = Hash2D(xi, zi + 1, seed);
    const float v11 = Hash2D(xi + 1, zi + 1, seed);
    const float a = v00 + (v10 - v00) * fx;
    const float b = v01 + (v11 - v01) * fx;
    return a + (b - a) * fz;
}

std::array<float, 3> Lerp3(const std::array<float, 3>& a, const std::array<float, 3>& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

float SampleBilinear(const std::vector<float>& grid, uint32_t w, uint32_t h, float u, float v) {
    if (w == 0 || h == 0 || grid.empty()) return 0.0f;
    u = std::clamp(u, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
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

bool LoadHeightfield(const TerrainSculptConfig& cfg, uint32_t& outW, uint32_t& outH,
                     std::vector<float>& outHeights, std::string& outError) {
    if (cfg.heightmapPath.empty() || cfg.objPath.empty()) {
        outError = "Terrain heightmapPath and objPath must be specified.";
        return false;
    }
    ImageRGBA hmImg;
    if (!ImageIO::LoadPng(cfg.heightmapPath, hmImg, outError)) {
        return false;
    }
    if (hmImg.width < 4 || hmImg.height < 4) {
        outError = "Invalid heightmap dimensions.";
        return false;
    }
    outW = hmImg.width;
    outH = hmImg.height;
    const float minY = cfg.minY;
    const float maxY = (cfg.maxY > cfg.minY + 0.01f) ? cfg.maxY : (cfg.minY + 1.0f);
    const float rangeY = maxY - minY;
    outHeights.assign(static_cast<size_t>(outW) * outH, minY);
    for (uint32_t y = 0; y < outH; ++y) {
        for (uint32_t x = 0; x < outW; ++x) {
            const size_t pi = (static_cast<size_t>(y) * outW + x) * 4u;
            const float h01 = static_cast<float>(hmImg.pixels[pi]) / 255.0f;
            outHeights[static_cast<size_t>(y) * outW + x] = minY + h01 * rangeY;
        }
    }
    return true;
}

bool SaveHeightfieldArtifacts(const TerrainSculptConfig& cfg, uint32_t W, uint32_t H,
                              const std::vector<float>& heights, std::string& outError) {
    const float minY = cfg.minY;
    const float maxY = (cfg.maxY > cfg.minY + 0.01f) ? cfg.maxY : (cfg.minY + 1.0f);
    const float rangeY = maxY - minY;
    const float halfExt = std::max(4.0f, cfg.halfExtent);
    const float sizeX = halfExt * 2.0f;
    const float sizeZ = halfExt * 2.0f;

    auto hAt = [&](int x, int z) -> float {
        const int cx = std::clamp(x, 0, static_cast<int>(W) - 1);
        const int cz = std::clamp(z, 0, static_cast<int>(H) - 1);
        return heights[static_cast<size_t>(cz) * W + static_cast<size_t>(cx)];
    };

    std::vector<uint8_t> newHmRgba(static_cast<size_t>(W) * H * 4u, 255);
    std::vector<uint8_t> newAlbedoRgba(static_cast<size_t>(W) * H * 4u, 255);
    const std::array<float, 3> cSand{0.82f, 0.76f, 0.58f};
    const std::array<float, 3> cGrass{0.42f, 0.64f, 0.30f};
    const std::array<float, 3> cRock{0.54f, 0.52f, 0.49f};
    const std::array<float, 3> cSnow{0.95f, 0.96f, 0.98f};
    const float epsX = sizeX / static_cast<float>(W - 1);
    const float epsZ = sizeZ / static_cast<float>(H - 1);

    for (uint32_t ty = 0; ty < H; ++ty) {
        const float v = static_cast<float>(ty) / static_cast<float>(H - 1);
        const float wz = -halfExt + v * sizeZ;
        for (uint32_t tx = 0; tx < W; ++tx) {
            const float u = static_cast<float>(tx) / static_cast<float>(W - 1);
            const float wx = -halfExt + u * sizeX;
            const float wy = heights[static_cast<size_t>(ty) * W + tx];
            const float h01 = std::clamp((wy - minY) / rangeY, 0.0f, 1.0f);

            const float hL = hAt(static_cast<int>(tx) - 1, static_cast<int>(ty));
            const float hR = hAt(static_cast<int>(tx) + 1, static_cast<int>(ty));
            const float hD = hAt(static_cast<int>(tx), static_cast<int>(ty) - 1);
            const float hU = hAt(static_cast<int>(tx), static_cast<int>(ty) + 1);
            const float slope = std::clamp(std::hypot((hR - hL) / (2.0f * epsX), (hU - hD) / (2.0f * epsZ)), 0.0f, 3.0f);
            const float micro = (ValueNoise2D(wx * 0.35f, wz * 0.35f, 2114u) - 0.5f) * 0.08f;

            std::array<float, 3> col = cGrass;
            if (wy < cfg.waterLevel + 1.8f) {
                col = Lerp3(cSand, cGrass, (wy - cfg.waterLevel) / 1.8f);
            }
            const float rockBlend = std::clamp((slope - 0.42f) / 0.55f, 0.0f, 1.0f);
            col = Lerp3(col, cRock, rockBlend);
            if (h01 > 0.68f) {
                const float snowBlend = std::clamp((h01 - 0.68f) / 0.18f, 0.0f, 1.0f) * (1.0f - rockBlend * 0.65f);
                col = Lerp3(col, cSnow, snowBlend);
            }

            const size_t idx = (static_cast<size_t>(ty) * W + tx) * 4u;
            const uint8_t hv = static_cast<uint8_t>(std::clamp(h01 * 255.0f, 0.0f, 255.0f));
            newHmRgba[idx + 0] = hv;
            newHmRgba[idx + 1] = hv;
            newHmRgba[idx + 2] = hv;
            newHmRgba[idx + 3] = 255;

            newAlbedoRgba[idx + 0] = static_cast<uint8_t>(std::clamp((col[0] + micro) * 255.0f, 0.0f, 255.0f));
            newAlbedoRgba[idx + 1] = static_cast<uint8_t>(std::clamp((col[1] + micro) * 255.0f, 0.0f, 255.0f));
            newAlbedoRgba[idx + 2] = static_cast<uint8_t>(std::clamp((col[2] + micro) * 255.0f, 0.0f, 255.0f));
            newAlbedoRgba[idx + 3] = 255;
        }
    }

    if (!ImageIO::SavePng(cfg.heightmapPath, W, H, newHmRgba.data(), outError)) {
        return false;
    }
    if (!cfg.albedoPath.empty()) {
        if (!ImageIO::SavePng(cfg.albedoPath, W, H, newAlbedoRgba.data(), outError)) {
            return false;
        }
    }

    const uint32_t res = std::clamp(cfg.meshResolution, 16u, 256u);
    const uint32_t stride = res + 1u;
    const float dx = sizeX / static_cast<float>(res);
    const float dz = sizeZ / static_cast<float>(res);

    std::vector<float> meshH(static_cast<size_t>(stride) * stride, 0.0f);
    for (uint32_t z = 0; z < stride; ++z) {
        const float v = static_cast<float>(z) / static_cast<float>(res);
        for (uint32_t x = 0; x < stride; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(res);
            meshH[static_cast<size_t>(z) * stride + x] = SampleBilinear(heights, W, H, u, v);
        }
    }
    auto mhAt = [&](int x, int z) -> float {
        const int cx = std::clamp(x, 0, static_cast<int>(res));
        const int cz = std::clamp(z, 0, static_cast<int>(res));
        return meshH[static_cast<size_t>(cz) * stride + static_cast<size_t>(cx)];
    };

    const std::filesystem::path objPath = PathFromUtf8(cfg.objPath);
    std::ofstream obj(objPath, std::ios::binary | std::ios::trunc);
    if (!obj.is_open()) {
        outError = "Failed to open terrain OBJ for writing: " + cfg.objPath;
        return false;
    }
    obj << "# Pi Engine Terrain\n";
    obj << std::fixed << std::setprecision(4);

    for (uint32_t z = 0; z < stride; ++z) {
        const float wz = -halfExt + static_cast<float>(z) * dz;
        const float v = static_cast<float>(z) / static_cast<float>(res);
        for (uint32_t x = 0; x < stride; ++x) {
            const float wx = -halfExt + static_cast<float>(x) * dx;
            const float u = static_cast<float>(x) / static_cast<float>(res);
            const float wy = meshH[static_cast<size_t>(z) * stride + x];
            obj << "v " << wx << ' ' << wy << ' ' << (-wz) << '\n';
            obj << "vt " << u << ' ' << (1.0f - v) << '\n';

            const float hL = mhAt(static_cast<int>(x) - 1, static_cast<int>(z));
            const float hR = mhAt(static_cast<int>(x) + 1, static_cast<int>(z));
            const float hD = mhAt(static_cast<int>(x), static_cast<int>(z) - 1);
            const float hU = mhAt(static_cast<int>(x), static_cast<int>(z) + 1);
            float nx = (hL - hR) / (2.0f * dx);
            float ny = 1.0f;
            float nz = (hD - hU) / (2.0f * dz);
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= len; ny /= len; nz /= len;
            obj << "vn " << nx << ' ' << ny << ' ' << (-nz) << '\n';
        }
    }
    for (uint32_t z = 0; z < res; ++z) {
        for (uint32_t x = 0; x < res; ++x) {
            const uint32_t i00 = z * stride + x + 1u;
            const uint32_t i10 = i00 + 1u;
            const uint32_t i01 = (z + 1u) * stride + x + 1u;
            const uint32_t i11 = i01 + 1u;
            obj << "f " << i00 << '/' << i00 << '/' << i00 << ' '
                << i10 << '/' << i10 << '/' << i10 << ' '
                << i01 << '/' << i01 << '/' << i01 << '\n';
            obj << "f " << i10 << '/' << i10 << '/' << i10 << ' '
                << i11 << '/' << i11 << '/' << i11 << ' '
                << i01 << '/' << i01 << '/' << i01 << '\n';
        }
    }
    obj.close();
    if (!obj.good()) {
        outError = "I/O error writing terrain OBJ.";
        return false;
    }
    return true;
}

} // namespace

bool TerrainSculptor::ApplyStrokes(
    const TerrainSculptConfig& cfg,
    const std::vector<SculptStroke>& strokes,
    std::string& outError) {
    if (strokes.empty()) {
        outError = "No sculpt strokes provided.";
        return false;
    }
    uint32_t W = 0, H = 0;
    std::vector<float> heights;
    if (!LoadHeightfield(cfg, W, H, heights, outError)) return false;

    const float minY = cfg.minY;
    const float maxY = (cfg.maxY > cfg.minY + 0.01f) ? cfg.maxY : (cfg.minY + 1.0f);
    const float halfExt = std::max(4.0f, cfg.halfExtent);
    const float sizeX = halfExt * 2.0f;
    const float sizeZ = halfExt * 2.0f;

    for (const SculptStroke& st : strokes) {
        const float radius = std::max(0.5f, st.radius);
        const float strength = st.strength;
        const float cu = std::clamp((st.worldX + halfExt) / sizeX, 0.0f, 1.0f);
        const float cv = std::clamp((st.worldZ + halfExt) / sizeZ, 0.0f, 1.0f);
        const float centerH = SampleBilinear(heights, W, H, cu, cv);
        const float flattenTarget = st.useCenterHeightForFlatten ? centerH : st.targetHeight;

        std::vector<float> srcCopy;
        if (st.mode == SculptBrushMode::Smooth) {
            srcCopy = heights;
        }

        for (uint32_t ty = 0; ty < H; ++ty) {
            const float v = static_cast<float>(ty) / static_cast<float>(H - 1);
            const float wz = -halfExt + v * sizeZ;
            const float dz = wz - st.worldZ;
            if (std::fabs(dz) > radius) continue;
            for (uint32_t tx = 0; tx < W; ++tx) {
                const float u = static_cast<float>(tx) / static_cast<float>(W - 1);
                const float wx = -halfExt + u * sizeX;
                const float dx = wx - st.worldX;
                const float dist = std::hypot(dx, dz);
                if (dist >= radius) continue;

                const float t = 1.0f - dist / radius;
                const float w = t * t * (3.0f - 2.0f * t);
                float& dst = heights[static_cast<size_t>(ty) * W + tx];

                switch (st.mode) {
                case SculptBrushMode::Raise:
                    dst += strength * w;
                    break;
                case SculptBrushMode::Lower:
                    dst -= strength * w;
                    break;
                case SculptBrushMode::Smooth: {
                    float sum = 0.0f;
                    int cnt = 0;
                    for (int oy = -1; oy <= 1; ++oy) {
                        for (int ox = -1; ox <= 1; ++ox) {
                            const int nx = std::clamp(static_cast<int>(tx) + ox, 0, static_cast<int>(W) - 1);
                            const int nz = std::clamp(static_cast<int>(ty) + oy, 0, static_cast<int>(H) - 1);
                            sum += srcCopy[static_cast<size_t>(nz) * W + static_cast<size_t>(nx)];
                            ++cnt;
                        }
                    }
                    const float avg = sum / static_cast<float>(cnt);
                    const float blend = std::clamp(strength * 0.25f, 0.05f, 0.95f) * w;
                    dst = dst + (avg - dst) * blend;
                    break;
                }
                case SculptBrushMode::Flatten: {
                    const float blend = std::clamp(strength * 0.35f, 0.1f, 0.95f) * w;
                    dst = dst + (flattenTarget - dst) * blend;
                    break;
                }
                }
                dst = std::clamp(dst, minY, maxY);
            }
        }
    }

    return SaveHeightfieldArtifacts(cfg, W, H, heights, outError);
}

bool TerrainSculptor::ApplyHydraulicErosion(
    const TerrainSculptConfig& cfg,
    uint32_t iterations,
    float inertia,
    float capacity,
    float erodeSpeed,
    float depositSpeed,
    float evaporation,
    uint32_t seed,
    std::string& outError) {
    uint32_t W = 0, H = 0;
    std::vector<float> heights;
    if (!LoadHeightfield(cfg, W, H, heights, outError)) return false;

    const float minY = cfg.minY;
    const float maxY = (cfg.maxY > cfg.minY + 0.01f) ? cfg.maxY : (cfg.minY + 1.0f);
    const float inertiaC = std::clamp(inertia, 0.0f, 0.95f);
    const float capMul = std::max(0.1f, capacity);
    const float erSpd = std::clamp(erodeSpeed, 0.01f, 1.0f);
    const float depSpd = std::clamp(depositSpeed, 0.01f, 1.0f);
    const float evap = std::clamp(evaporation, 0.001f, 0.5f);
    const int maxSteps = 48;

    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> distX(1.0f, static_cast<float>(W - 2));
    std::uniform_real_distribution<float> distY(1.0f, static_cast<float>(H - 2));

    auto sampleHG = [&](float px, float py, float& outH, float& outGx, float& outGy) {
        const int x = std::clamp(static_cast<int>(px), 0, static_cast<int>(W) - 2);
        const int y = std::clamp(static_cast<int>(py), 0, static_cast<int>(H) - 2);
        const float u = px - static_cast<float>(x);
        const float v = py - static_cast<float>(y);
        const float h00 = heights[static_cast<size_t>(y) * W + static_cast<size_t>(x)];
        const float h10 = heights[static_cast<size_t>(y) * W + static_cast<size_t>(x + 1)];
        const float h01 = heights[static_cast<size_t>(y + 1) * W + static_cast<size_t>(x)];
        const float h11 = heights[static_cast<size_t>(y + 1) * W + static_cast<size_t>(x + 1)];
        outGx = (h10 - h00) * (1.0f - v) + (h11 - h01) * v;
        outGy = (h01 - h00) * (1.0f - u) + (h11 - h10) * u;
        outH = h00 * (1.0f - u) * (1.0f - v) + h10 * u * (1.0f - v) + h01 * (1.0f - u) * v + h11 * u * v;
    };

    const uint32_t drops = std::clamp(iterations, 1u, 100000u);
    for (uint32_t d = 0; d < drops; ++d) {
        float px = distX(rng);
        float py = distY(rng);
        float dirX = 0.0f, dirY = 0.0f;
        float speed = 1.0f;
        float water = 1.0f;
        float sediment = 0.0f;

        for (int s = 0; s < maxSteps; ++s) {
            const int nodeX = std::clamp(static_cast<int>(px), 0, static_cast<int>(W) - 2);
            const int nodeY = std::clamp(static_cast<int>(py), 0, static_cast<int>(H) - 2);
            const float cellX = px - static_cast<float>(nodeX);
            const float cellY = py - static_cast<float>(nodeY);

            float oldH = 0.0f, gx = 0.0f, gy = 0.0f;
            sampleHG(px, py, oldH, gx, gy);

            dirX = dirX * inertiaC - gx * (1.0f - inertiaC);
            dirY = dirY * inertiaC - gy * (1.0f - inertiaC);
            const float len = std::hypot(dirX, dirY);
            if (len < 1e-5f) break;
            dirX /= len;
            dirY /= len;

            const float newX = px + dirX;
            const float newY = py + dirY;
            if (newX < 1.0f || newX >= static_cast<float>(W - 2) ||
                newY < 1.0f || newY >= static_cast<float>(H - 2)) {
                break;
            }

            float newH = 0.0f, ngx = 0.0f, ngy = 0.0f;
            sampleHG(newX, newY, newH, ngx, ngy);
            const float deltaH = newH - oldH;
            const float cap = std::max(-deltaH * speed * water * capMul, 0.01f);

            if (sediment > cap || deltaH > 0.0f) {
                const float dep = (deltaH > 0.0f)
                    ? std::min(deltaH, sediment)
                    : (sediment - cap) * depSpd;
                sediment -= dep;
                const float w00 = (1.0f - cellX) * (1.0f - cellY);
                const float w10 = cellX * (1.0f - cellY);
                const float w01 = (1.0f - cellX) * cellY;
                const float w11 = cellX * cellY;
                const size_t i00 = static_cast<size_t>(nodeY) * W + static_cast<size_t>(nodeX);
                heights[i00] = std::clamp(heights[i00] + dep * w00, minY, maxY);
                heights[i00 + 1] = std::clamp(heights[i00 + 1] + dep * w10, minY, maxY);
                heights[i00 + W] = std::clamp(heights[i00 + W] + dep * w01, minY, maxY);
                heights[i00 + W + 1] = std::clamp(heights[i00 + W + 1] + dep * w11, minY, maxY);
            } else {
                const float ero = std::min((cap - sediment) * erSpd, -deltaH);
                const float w00 = (1.0f - cellX) * (1.0f - cellY);
                const float w10 = cellX * (1.0f - cellY);
                const float w01 = (1.0f - cellX) * cellY;
                const float w11 = cellX * cellY;
                const size_t i00 = static_cast<size_t>(nodeY) * W + static_cast<size_t>(nodeX);
                heights[i00] = std::clamp(heights[i00] - ero * w00, minY, maxY);
                heights[i00 + 1] = std::clamp(heights[i00 + 1] - ero * w10, minY, maxY);
                heights[i00 + W] = std::clamp(heights[i00 + W] - ero * w01, minY, maxY);
                heights[i00 + W + 1] = std::clamp(heights[i00 + W + 1] - ero * w11, minY, maxY);
                sediment += ero;
            }

            speed = std::sqrt(std::max(0.01f, speed * speed + std::max(0.0f, -deltaH) * 4.0f));
            water *= (1.0f - evap);
            px = newX;
            py = newY;
            if (water < 0.01f) break;
        }
    }

    return SaveHeightfieldArtifacts(cfg, W, H, heights, outError);
}

bool TerrainSculptor::ApplyThermalErosion(
    const TerrainSculptConfig& cfg,
    uint32_t iterations,
    float talusSlope,
    float strength,
    std::string& outError) {
    uint32_t W = 0, H = 0;
    std::vector<float> heights;
    if (!LoadHeightfield(cfg, W, H, heights, outError)) return false;

    const float minY = cfg.minY;
    const float maxY = (cfg.maxY > cfg.minY + 0.01f) ? cfg.maxY : (cfg.minY + 1.0f);
    const float talus = std::max(0.01f, talusSlope);
    const float str = std::clamp(strength, 0.05f, 0.5f);
    const uint32_t iters = std::clamp(iterations, 1u, 128u);

    std::vector<float> delta(heights.size(), 0.0f);
    static constexpr int kDx[4] = {-1, 1, 0, 0};
    static constexpr int kDz[4] = {0, 0, -1, 1};

    for (uint32_t it = 0; it < iters; ++it) {
        std::fill(delta.begin(), delta.end(), 0.0f);
        for (uint32_t y = 1; y + 1 < H; ++y) {
            for (uint32_t x = 1; x + 1 < W; ++x) {
                const size_t idx = static_cast<size_t>(y) * W + x;
                const float h = heights[idx];
                float maxDiff = 0.0f;
                float sumDiff = 0.0f;
                float diffs[4]{};
                for (int n = 0; n < 4; ++n) {
                    const size_t ni = static_cast<size_t>(static_cast<int>(y) + kDz[n]) * W +
                                      static_cast<size_t>(static_cast<int>(x) + kDx[n]);
                    const float diff = h - heights[ni];
                    if (diff > talus) {
                        diffs[n] = diff - talus;
                        sumDiff += diffs[n];
                        maxDiff = std::max(maxDiff, diffs[n]);
                    }
                }
                if (sumDiff <= 0.0f) continue;
                const float moveTotal = maxDiff * str;
                delta[idx] -= moveTotal;
                for (int n = 0; n < 4; ++n) {
                    if (diffs[n] <= 0.0f) continue;
                    const size_t ni = static_cast<size_t>(static_cast<int>(y) + kDz[n]) * W +
                                      static_cast<size_t>(static_cast<int>(x) + kDx[n]);
                    delta[ni] += moveTotal * (diffs[n] / sumDiff);
                }
            }
        }
        for (size_t i = 0; i < heights.size(); ++i) {
            heights[i] = std::clamp(heights[i] + delta[i], minY, maxY);
        }
    }

    return SaveHeightfieldArtifacts(cfg, W, H, heights, outError);
}

bool TerrainSculptor::RaycastHeightmap(
    const std::string& heightmapPath,
    float halfExtent,
    float minY,
    float maxY,
    const std::array<float, 3>& rayOrigin,
    const std::array<float, 3>& rayDir,
    std::array<float, 3>& outHitPos) {
    if (heightmapPath.empty()) return false;
    ImageRGBA hmImg;
    std::string err;
    if (!ImageIO::LoadPng(heightmapPath, hmImg, err) || hmImg.width < 2 || hmImg.height < 2) {
        return false;
    }

    const uint32_t W = hmImg.width;
    const uint32_t H = hmImg.height;
    const float rangeY = std::max(0.01f, maxY - minY);
    const float halfExt = std::max(4.0f, halfExtent);
    std::vector<float> heights(static_cast<size_t>(W) * H, minY);
    for (size_t i = 0; i < heights.size(); ++i) {
        heights[i] = minY + (static_cast<float>(hmImg.pixels[i * 4u]) / 255.0f) * rangeY;
    }

    auto sampleY = [&](float wx, float wz) -> float {
        const float u = (wx + halfExt) / (2.0f * halfExt);
        const float v = (wz + halfExt) / (2.0f * halfExt);
        return SampleBilinear(heights, W, H, u, v);
    };

    float prevT = 0.5f;
    bool wasAbove = true;
    for (float t = 0.5f; t <= 400.0f; t += 0.75f) {
        const float px = rayOrigin[0] + rayDir[0] * t;
        const float py = rayOrigin[1] + rayDir[1] * t;
        const float pz = rayOrigin[2] + rayDir[2] * t;
        if (std::fabs(px) <= halfExt && std::fabs(pz) <= halfExt) {
            const float ty = sampleY(px, pz);
            if (py <= ty) {
                if (wasAbove && t > 0.5f) {
                    float lo = prevT;
                    float hi = t;
                    for (int iter = 0; iter < 8; ++iter) {
                        const float mid = 0.5f * (lo + hi);
                        const float mx = rayOrigin[0] + rayDir[0] * mid;
                        const float my = rayOrigin[1] + rayDir[1] * mid;
                        const float mz = rayOrigin[2] + rayDir[2] * mid;
                        if (my <= sampleY(mx, mz)) hi = mid;
                        else lo = mid;
                    }
                    const float hitT = 0.5f * (lo + hi);
                    outHitPos = {
                        rayOrigin[0] + rayDir[0] * hitT,
                        sampleY(rayOrigin[0] + rayDir[0] * hitT, rayOrigin[2] + rayDir[2] * hitT),
                        rayOrigin[2] + rayDir[2] * hitT
                    };
                } else {
                    outHitPos = {px, ty, pz};
                }
                return true;
            }
            wasAbove = true;
        }
        prevT = t;
    }
    return false;
}

} // namespace Pi
