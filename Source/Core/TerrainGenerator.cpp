#include "Core/TerrainGenerator.hpp"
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

    const float v00 = Hash2D(xi,     zi,     seed);
    const float v10 = Hash2D(xi + 1, zi,     seed);
    const float v01 = Hash2D(xi,     zi + 1, seed);
    const float v11 = Hash2D(xi + 1, zi + 1, seed);

    const float a = v00 + (v10 - v00) * fx;
    const float b = v01 + (v11 - v01) * fx;
    return a + (b - a) * fz;
}

float SampleHeightNorm(float wx, float wz, const TerrainParams& p) {
    float fbm = 0.0f;
    float ridge = 0.0f;
    float amp = 0.5f;
    float freq = std::max(0.001f, p.frequency);
    float norm = 0.0f;
    const int oct = std::clamp(p.octaves, 1, 8);
    for (int i = 0; i < oct; ++i) {
        const float n = ValueNoise2D(wx * freq, wz * freq, p.seed + static_cast<uint32_t>(i) * 97u);
        fbm += n * amp;
        const float r = 1.0f - std::fabs(n * 2.0f - 1.0f);
        ridge += r * r * amp;
        norm += amp;
        freq *= 2.03f;
        amp *= 0.5f;
    }
    if (norm > 1e-6f) {
        fbm /= norm;
        ridge /= norm;
    }
    const float rw = std::clamp(p.ridgeWeight, 0.0f, 1.0f);
    return std::clamp(fbm * (1.0f - rw) + ridge * rw, 0.0f, 1.0f);
}

std::array<float, 3> Lerp3(const std::array<float, 3>& a, const std::array<float, 3>& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

} // namespace

bool TerrainGenerator::GenerateAndSave(
    const TerrainParams& params,
    const std::string& outputDir,
    TerrainResult& outResult,
    std::string& outError) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(PathFromUtf8(outputDir), ec);
    if (ec) {
        outError = "Failed to create terrain output directory: " + outputDir;
        return false;
    }

    const uint32_t res = std::clamp(params.resolution, 16u, 256u);
    const uint32_t stride = res + 1;
    const float sizeX = std::max(8.0f, params.sizeX);
    const float sizeZ = std::max(8.0f, params.sizeZ);
    const float maxH = std::max(1.0f, params.maxHeight);
    const float halfX = sizeX * 0.5f;
    const float halfZ = sizeZ * 0.5f;
    const float dx = sizeX / static_cast<float>(res);
    const float dz = sizeZ / static_cast<float>(res);

    std::vector<float> heights(static_cast<size_t>(stride) * stride, 0.0f);
    for (uint32_t z = 0; z < stride; ++z) {
        const float wz = -halfZ + static_cast<float>(z) * dz;
        for (uint32_t x = 0; x < stride; ++x) {
            const float wx = -halfX + static_cast<float>(x) * dx;
            const float h01 = SampleHeightNorm(wx, wz, params);
            heights[static_cast<size_t>(z) * stride + x] = h01 * maxH;
        }
    }

    auto hAt = [&](int x, int z) -> float {
        const int cx = std::clamp(x, 0, static_cast<int>(res));
        const int cz = std::clamp(z, 0, static_cast<int>(res));
        return heights[static_cast<size_t>(cz) * stride + static_cast<size_t>(cx)];
    };

    const std::string baseName = params.name.empty() ? "ProceduralTerrain" : params.name;
    const fs::path objPath = PathFromUtf8(outputDir) / (baseName + ".obj");
    const fs::path albedoPath = PathFromUtf8(outputDir) / (baseName + "_albedo.png");
    const fs::path heightPath = PathFromUtf8(outputDir) / (baseName + "_height.png");

    std::ofstream obj(objPath, std::ios::binary | std::ios::trunc);
    if (!obj.is_open()) {
        outError = "Failed to open terrain OBJ for writing: " + objPath.string();
        return false;
    }

    obj << "# Pi Engine Procedural Terrain (" << baseName << ")\n";
    obj << std::fixed << std::setprecision(4);

    for (uint32_t z = 0; z < stride; ++z) {
        const float wz = -halfZ + static_cast<float>(z) * dz;
        const float v = static_cast<float>(z) / static_cast<float>(res);
        for (uint32_t x = 0; x < stride; ++x) {
            const float wx = -halfX + static_cast<float>(x) * dx;
            const float u = static_cast<float>(x) / static_cast<float>(res);
            const float wy = heights[static_cast<size_t>(z) * stride + x];
            // Write RH coords (negated Z) and flipped V so ModelLoader::LoadObj restores exact (wx, wy, wz) & UV parity!
            obj << "v " << wx << ' ' << wy << ' ' << (-wz) << '\n';
            obj << "vt " << u << ' ' << (1.0f - v) << '\n';

            const float hL = hAt(static_cast<int>(x) - 1, static_cast<int>(z));
            const float hR = hAt(static_cast<int>(x) + 1, static_cast<int>(z));
            const float hD = hAt(static_cast<int>(x), static_cast<int>(z) - 1);
            const float hU = hAt(static_cast<int>(x), static_cast<int>(z) + 1);
            float nx = (hL - hR) / (2.0f * dx);
            float ny = 1.0f;
            float nz = (hD - hU) / (2.0f * dz);
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= len; ny /= len; nz /= len;
            obj << "vn " << nx << ' ' << ny << ' ' << (-nz) << '\n';
        }
    }

    // Write RH CCW triangles; LoadObj flips winding (0, 2, 1) -> exact LH DX12 clockwise front-facing +Y!
    for (uint32_t z = 0; z < res; ++z) {
        for (uint32_t x = 0; x < res; ++x) {
            const uint32_t i00 = z * stride + x + 1;
            const uint32_t i10 = i00 + 1;
            const uint32_t i01 = (z + 1) * stride + x + 1;
            const uint32_t i11 = i01 + 1;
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

    // Generate matching 256x256 slope + elevation biome albedo texture & grayscale heightmap
    constexpr uint32_t kTexSize = 256;
    std::vector<uint8_t> albedoRgba(static_cast<size_t>(kTexSize) * kTexSize * 4);
    std::vector<uint8_t> heightRgba(static_cast<size_t>(kTexSize) * kTexSize * 4);

    const std::array<float, 3> cSand{0.82f, 0.76f, 0.58f};
    const std::array<float, 3> cGrass{0.42f, 0.64f, 0.30f};
    const std::array<float, 3> cRock{0.54f, 0.52f, 0.49f};
    const std::array<float, 3> cSnow{0.95f, 0.96f, 0.98f};

    const float epsX = sizeX / static_cast<float>(kTexSize);
    const float epsZ = sizeZ / static_cast<float>(kTexSize);
    for (uint32_t ty = 0; ty < kTexSize; ++ty) {
        const float v = static_cast<float>(ty) / static_cast<float>(kTexSize - 1);
        const float wz = -halfZ + v * sizeZ;
        for (uint32_t tx = 0; tx < kTexSize; ++tx) {
            const float u = static_cast<float>(tx) / static_cast<float>(kTexSize - 1);
            const float wx = -halfX + u * sizeX;

            const float h01 = SampleHeightNorm(wx, wz, params);
            const float wy = h01 * maxH;
            const float hx = SampleHeightNorm(wx + epsX, wz, params) * maxH;
            const float hz = SampleHeightNorm(wx, wz + epsZ, params) * maxH;
            const float slope = std::clamp(std::hypot((hx - wy) / epsX, (hz - wy) / epsZ), 0.0f, 3.0f);
            const float micro = (ValueNoise2D(wx * 0.35f, wz * 0.35f, params.seed + 777u) - 0.5f) * 0.08f;

            std::array<float, 3> col = cGrass;
            if (wy < params.waterLevel + 1.8f) {
                col = Lerp3(cSand, cGrass, (wy - params.waterLevel) / 1.8f);
            }
            const float rockBlend = std::clamp((slope - 0.42f) / 0.55f, 0.0f, 1.0f);
            col = Lerp3(col, cRock, rockBlend);
            if (h01 > 0.68f) {
                const float snowBlend = std::clamp((h01 - 0.68f) / 0.18f, 0.0f, 1.0f) * (1.0f - rockBlend * 0.65f);
                col = Lerp3(col, cSnow, snowBlend);
            }

            const size_t idx = (static_cast<size_t>(ty) * kTexSize + tx) * 4;
            albedoRgba[idx + 0] = static_cast<uint8_t>(std::clamp((col[0] + micro) * 255.0f, 0.0f, 255.0f));
            albedoRgba[idx + 1] = static_cast<uint8_t>(std::clamp((col[1] + micro) * 255.0f, 0.0f, 255.0f));
            albedoRgba[idx + 2] = static_cast<uint8_t>(std::clamp((col[2] + micro) * 255.0f, 0.0f, 255.0f));
            albedoRgba[idx + 3] = 255;

            const uint8_t hv = static_cast<uint8_t>(std::clamp(h01 * 255.0f, 0.0f, 255.0f));
            heightRgba[idx + 0] = hv;
            heightRgba[idx + 1] = hv;
            heightRgba[idx + 2] = hv;
            heightRgba[idx + 3] = 255;
        }
    }

    if (!ImageIO::SavePng(albedoPath.string(), kTexSize, kTexSize, albedoRgba.data(), outError)) {
        return false;
    }
    if (!ImageIO::SavePng(heightPath.string(), kTexSize, kTexSize, heightRgba.data(), outError)) {
        return false;
    }

    outResult.meshObjPath = objPath.generic_string();
    outResult.albedoPngPath = albedoPath.generic_string();
    outResult.heightmapPngPath = heightPath.generic_string();
    outResult.vertexCount = stride * stride;
    outResult.triangleCount = res * res * 2;
    return true;
}

} // namespace Pi
