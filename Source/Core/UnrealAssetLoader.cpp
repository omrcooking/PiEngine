#include "Core/UnrealAssetLoader.hpp"
#include "Core/PakVfs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace Pi {
namespace {

namespace fs = std::filesystem;

constexpr uint32_t kUePackageMagic = 0x9E2A83C1u;

fs::path PathFromUtf8(const std::string& s) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string PathToUtf8(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

[[maybe_unused]] std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

class BinaryReader {
public:
    BinaryReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    bool Has(size_t bytes) const { return pos_ <= size_ && bytes <= (size_ - pos_); }
    size_t Tell() const { return pos_; }
    size_t Size() const { return size_; }
    bool Seek(size_t offset) {
        if (offset > size_) return false;
        pos_ = offset;
        return true;
    }

    template <typename T>
    bool Read(T& out) {
        if (!Has(sizeof(T))) return false;
        std::memcpy(&out, data_ + pos_, sizeof(T));
        pos_ += sizeof(T);
        return true;
    }

    bool Skip(size_t bytes) {
        if (!Has(bytes)) return false;
        pos_ += bytes;
        return true;
    }

    bool ReadFString(std::string& out) {
        int32_t len = 0;
        if (!Read(len)) return false;
        out.clear();
        if (len == 0) return true;
        if (len > 0) {
            if (len > 65536 || !Has(static_cast<size_t>(len))) return false;
            const char* p = reinterpret_cast<const char*>(data_ + pos_);
            size_t strLen = static_cast<size_t>(len);
            if (strLen > 0 && p[strLen - 1] == '\0') --strLen;
            out.assign(p, strLen);
            pos_ += static_cast<size_t>(len);
            return true;
        }
        // Negative length indicates UTF-16LE characters
        const int64_t charCount = -static_cast<int64_t>(len);
        const size_t byteCount = static_cast<size_t>(charCount) * 2u;
        if (charCount > 65536 || !Has(byteCount)) return false;
        out.reserve(static_cast<size_t>(charCount));
        for (int64_t i = 0; i < charCount; ++i) {
            uint16_t ch = 0;
            std::memcpy(&ch, data_ + pos_ + static_cast<size_t>(i) * 2u, 2);
            if (ch == 0 && i == charCount - 1) break;
            if (ch < 128) out.push_back(static_cast<char>(ch));
            else out.push_back('?');
        }
        pos_ += byteCount;
        return true;
    }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t pos_ = 0;
};

template <typename T>
T ReadLeAt(const uint8_t* data, size_t offset) {
    T v{};
    std::memcpy(&v, data + offset, sizeof(T));
    return v;
}

bool LoadCompanionBuffer(const std::string& uassetPath, const char* ext, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    fs::path p = PathFromUtf8(uassetPath);
    p.replace_extension(ext);
    std::error_code ec;
    if (!fs::exists(p, ec) || fs::is_directory(p, ec)) return false;
    std::string err;
    return PakVfs::ReadFileOrDisk(PathToUtf8(p), outBytes, err) && !outBytes.empty();
}

std::string DetectPixelFormatInBytes(const std::vector<std::string>& names, const uint8_t* data, size_t size) {
    static const char* kFormats[] = {
        "PF_B8G8R8A8", "PF_R8G8B8A8", "PF_G8", "PF_DXT1", "PF_DXT5", "PF_BC5"
    };
    for (const std::string& n : names) {
        for (const char* f : kFormats) {
            if (n == f) return f;
        }
    }
    if (data && size > 0) {
        for (const char* f : kFormats) {
            const size_t fl = std::strlen(f);
            if (size >= fl) {
                for (size_t i = 0; i + fl <= size; ++i) {
                    if (std::memcmp(data + i, f, fl) == 0) {
                        return f;
                    }
                }
            }
        }
    }
    return {};
}

bool ParseUassetHeaderInternal(
    const uint8_t* bytes,
    size_t size,
    const std::string& pathFallbackStem,
    UassetPackageInfo& outInfo,
    std::vector<std::string>& outNames,
    std::string& outError) {
    outInfo = UassetPackageInfo{};
    outNames.clear();

    if (!bytes || size < 64) {
        outError = "Unreal .uasset file is too small or empty.";
        return false;
    }

    BinaryReader r(bytes, size);
    uint32_t tag = 0;
    if (!r.Read(tag) || tag != kUePackageMagic) {
        outError = "Invalid Unreal .uasset magic header (expected 0x9E2A83C1).";
        return false;
    }

    int32_t legacyFileVersion = 0;
    if (!r.Read(legacyFileVersion)) {
        outError = "Truncated .uasset LegacyFileVersion.";
        return false;
    }
    outInfo.legacyFileVersion = legacyFileVersion;

    if (legacyFileVersion != -4) {
        int32_t legacyUE3Version = 0;
        if (!r.Read(legacyUE3Version)) {
            outError = "Truncated .uasset LegacyUE3Version.";
            return false;
        }
    }

    int32_t ue4Version = 0;
    if (!r.Read(ue4Version)) {
        outError = "Truncated .uasset FileVersionUE4.";
        return false;
    }
    outInfo.ue4Version = ue4Version;

    if (legacyFileVersion <= -8) {
        int32_t ue5Version = 0;
        if (!r.Read(ue5Version)) {
            outError = "Truncated .uasset FileVersionUE5.";
            return false;
        }
        outInfo.ue5Version = ue5Version;
    }

    int32_t fileVersionLicenseeUE = 0;
    if (!r.Read(fileVersionLicenseeUE)) {
        outError = "Truncated .uasset FileVersionLicenseeUE.";
        return false;
    }

    if (legacyFileVersion <= -2) {
        int32_t customVersionCount = 0;
        if (!r.Read(customVersionCount) || customVersionCount < 0 || customVersionCount > 4096) {
            outError = "Invalid .uasset CustomVersion count.";
            return false;
        }
        // Each FCustomVersion is GUID (16 bytes) + Version (4 bytes) = 20 bytes
        if (!r.Skip(static_cast<size_t>(customVersionCount) * 20u)) {
            outError = "Truncated .uasset CustomVersion table.";
            return false;
        }
    }

    int32_t totalHeaderSize = 0;
    std::string folderName;
    uint32_t packageFlags = 0;
    int32_t nameCount = 0;
    int32_t nameOffset = 0;
    if (!r.Read(totalHeaderSize) || !r.ReadFString(folderName) || !r.Read(packageFlags) ||
        !r.Read(nameCount) || !r.Read(nameOffset)) {
        outError = "Truncated .uasset package summary fields.";
        return false;
    }

    outInfo.packageFlags = packageFlags;
    outInfo.nameCount = nameCount;
    outInfo.assetName = pathFallbackStem;

    // Optional LocalizationId (UE4.16+ / UE5 unversioned/versioned), GatherableTextData, Export/Import tables
    // Parse remaining fields best-effort when valid.
    auto tryReadExportsImports = [&]() {
        // Attempt standard UE4.16+/UE5 summary layout:
        // [optional FString LocalizationId if !cooked or version >= 516]
        // int32 GatherableTextDataCount, int32 GatherableTextDataOffset
        // int32 ExportCount, int32 ExportOffset, int32 ImportCount, int32 ImportOffset
        const size_t saved = r.Tell();
        auto probe = [&](bool skipLocId) -> bool {
            r.Seek(saved);
            if (skipLocId) {
                std::string locId;
                if (!r.ReadFString(locId)) return false;
            }
            int32_t gCount = 0, gOff = 0, eCount = 0, eOff = 0, iCount = 0, iOff = 0;
            if (!r.Read(gCount) || !r.Read(gOff) ||
                !r.Read(eCount) || !r.Read(eOff) ||
                !r.Read(iCount) || !r.Read(iOff)) {
                return false;
            }
            if (eCount >= 0 && eCount < 1000000 && iCount >= 0 && iCount < 1000000 &&
                eOff >= 0 && static_cast<size_t>(eOff) <= size &&
                iOff >= 0 && static_cast<size_t>(iOff) <= size) {
                outInfo.exportCount = eCount;
                outInfo.importCount = iCount;
                return true;
            }
            return false;
        };
        if (!probe(false)) {
            probe(true);
        }
    };
    tryReadExportsImports();

    if (nameCount > 0 && nameCount < 500000 && nameOffset > 0 && static_cast<size_t>(nameOffset) < size) {
        BinaryReader nr(bytes, size);
        nr.Seek(static_cast<size_t>(nameOffset));
        outNames.reserve(static_cast<size_t>(std::min(nameCount, 16384)));
        const bool hasHashes = (legacyFileVersion <= -6); // UE4.12+ / UE5 store 4-byte hashes
        for (int32_t i = 0; i < nameCount && i < 16384; ++i) {
            std::string entry;
            if (!nr.ReadFString(entry)) break;
            if (hasHashes && nr.Has(4)) nr.Skip(4);
            outNames.push_back(std::move(entry));
        }
    }

    // Detect primary Unreal asset class from NameTable
    auto hasName = [&](const char* target) {
        for (const std::string& n : outNames) {
            if (n == target) return true;
        }
        return false;
    };
    if (hasName("StaticMesh")) outInfo.assetClass = "StaticMesh";
    else if (hasName("SkeletalMesh")) outInfo.assetClass = "SkeletalMesh";
    else if (hasName("Texture2D")) outInfo.assetClass = "Texture2D";
    else if (hasName("MaterialInstanceConstant")) outInfo.assetClass = "MaterialInstanceConstant";
    else if (hasName("Material")) outInfo.assetClass = "Material";
    else outInfo.assetClass = "UnrealAsset";

    outInfo.pixelFormat = DetectPixelFormatInBytes(outNames, bytes, std::min<size_t>(size, 8192));
    outInfo.valid = true;
    return true;
}

void ComputeMeshNormalsAndBounds(MeshData& mesh) {
    if (mesh.vertices.empty()) return;
    for (auto& v : mesh.vertices) v.normal = {0.0f, 0.0f, 0.0f};
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        auto& a = mesh.vertices[mesh.indices[i + 0]];
        auto& b = mesh.vertices[mesh.indices[i + 1]];
        auto& c = mesh.vertices[mesh.indices[i + 2]];
        const float ux = b.position[0] - a.position[0];
        const float uy = b.position[1] - a.position[1];
        const float uz = b.position[2] - a.position[2];
        const float vx = c.position[0] - a.position[0];
        const float vy = c.position[1] - a.position[1];
        const float vz = c.position[2] - a.position[2];
        const float nx = uy * vz - uz * vy;
        const float ny = uz * vx - ux * vz;
        const float nz = ux * vy - uy * vx;
        a.normal[0] += nx; a.normal[1] += ny; a.normal[2] += nz;
        b.normal[0] += nx; b.normal[1] += ny; b.normal[2] += nz;
        c.normal[0] += nx; c.normal[1] += ny; c.normal[2] += nz;
    }
    mesh.boundsMin = mesh.vertices[0].position;
    mesh.boundsMax = mesh.vertices[0].position;
    for (auto& v : mesh.vertices) {
        const float len = std::sqrt(v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2]);
        if (len > 1e-8f) {
            v.normal[0] /= len; v.normal[1] /= len; v.normal[2] /= len;
        } else {
            v.normal = {0.0f, 1.0f, 0.0f};
        }
        for (int k = 0; k < 3; ++k) {
            if (v.position[k] < mesh.boundsMin[k]) mesh.boundsMin[k] = v.position[k];
            if (v.position[k] > mesh.boundsMax[k]) mesh.boundsMax[k] = v.position[k];
        }
    }
}

void AssignPlanarUvs(MeshData& mesh) {
    if (mesh.vertices.empty()) return;
    const float sx = std::max(1e-4f, mesh.boundsMax[0] - mesh.boundsMin[0]);
    const float sz = std::max(1e-4f, mesh.boundsMax[2] - mesh.boundsMin[2]);
    for (auto& v : mesh.vertices) {
        v.uv = {
            (v.position[0] - mesh.boundsMin[0]) / sx,
            (v.position[2] - mesh.boundsMin[2]) / sz
        };
    }
}

// ==============================================================================
// Software BC1 (DXT1), BC3 (DXT5), and BC5 Block Decoders
// ==============================================================================
void UnpackRgb565(uint16_t c, uint8_t out[3]) {
    const uint32_t r = (c >> 11) & 0x1Fu;
    const uint32_t g = (c >> 5) & 0x3Fu;
    const uint32_t b = c & 0x1Fu;
    out[0] = static_cast<uint8_t>((r << 3) | (r >> 2));
    out[1] = static_cast<uint8_t>((g << 2) | (g >> 4));
    out[2] = static_cast<uint8_t>((b << 3) | (b >> 2));
}

void DecodeBc1Block(const uint8_t* block, uint8_t outRgba[16][4], bool allowPunchthrough) {
    const uint16_t c0 = ReadLeAt<uint16_t>(block, 0);
    const uint16_t c1 = ReadLeAt<uint16_t>(block, 2);
    const uint32_t idx = ReadLeAt<uint32_t>(block, 4);

    uint8_t pal[4][4]{};
    UnpackRgb565(c0, pal[0]); pal[0][3] = 255;
    UnpackRgb565(c1, pal[1]); pal[1][3] = 255;

    if (c0 > c1 || !allowPunchthrough) {
        for (int k = 0; k < 3; ++k) {
            pal[2][k] = static_cast<uint8_t>((2 * pal[0][k] + pal[1][k] + 1) / 3);
            pal[3][k] = static_cast<uint8_t>((pal[0][k] + 2 * pal[1][k] + 1) / 3);
        }
        pal[2][3] = 255;
        pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; ++k) {
            pal[2][k] = static_cast<uint8_t>((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = 0;
        }
        pal[2][3] = 255;
        pal[3][3] = 0;
    }

    for (int i = 0; i < 16; ++i) {
        const uint32_t sel = (idx >> (i * 2)) & 0x3u;
        outRgba[i][0] = pal[sel][0];
        outRgba[i][1] = pal[sel][1];
        outRgba[i][2] = pal[sel][2];
        outRgba[i][3] = pal[sel][3];
    }
}

void DecodeBc4Block(const uint8_t* block, uint8_t outVals[16]) {
    const uint8_t a0 = block[0];
    const uint8_t a1 = block[1];
    uint8_t pal[8]{};
    pal[0] = a0;
    pal[1] = a1;
    if (a0 > a1) {
        for (int i = 1; i <= 6; ++i) {
            pal[i + 1] = static_cast<uint8_t>(((7 - i) * a0 + i * a1 + 3) / 7);
        }
    } else {
        for (int i = 1; i <= 4; ++i) {
            pal[i + 1] = static_cast<uint8_t>(((5 - i) * a0 + i * a1 + 2) / 5);
        }
        pal[6] = 0;
        pal[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) {
        bits |= (static_cast<uint64_t>(block[2 + i]) << (i * 8));
    }
    for (int i = 0; i < 16; ++i) {
        outVals[i] = pal[(bits >> (i * 3)) & 0x7u];
    }
}

size_t ExpectedPixelDataSize(const std::string& pf, uint32_t w, uint32_t h) {
    const uint64_t bx = (static_cast<uint64_t>(w) + 3u) / 4u;
    const uint64_t by = (static_cast<uint64_t>(h) + 3u) / 4u;
    if (pf == "PF_B8G8R8A8" || pf == "PF_R8G8B8A8") return static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    if (pf == "PF_G8") return static_cast<size_t>(w) * static_cast<size_t>(h);
    if (pf == "PF_DXT1") return static_cast<size_t>(bx * by * 8u);
    if (pf == "PF_DXT5" || pf == "PF_BC5") return static_cast<size_t>(bx * by * 16u);
    return 0;
}

bool DecodePixelBuffer(const std::string& pf, uint32_t w, uint32_t h, const uint8_t* src, size_t srcLen, ImageRGBA& outImg) {
    const size_t expected = ExpectedPixelDataSize(pf, w, h);
    if (expected == 0 || srcLen < expected) return false;

    outImg.width = w;
    outImg.height = h;
    outImg.pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255u);

    if (pf == "PF_R8G8B8A8") {
        std::memcpy(outImg.pixels.data(), src, expected);
        return true;
    }
    if (pf == "PF_B8G8R8A8") {
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
            outImg.pixels[i * 4 + 0] = src[i * 4 + 2];
            outImg.pixels[i * 4 + 1] = src[i * 4 + 1];
            outImg.pixels[i * 4 + 2] = src[i * 4 + 0];
            outImg.pixels[i * 4 + 3] = src[i * 4 + 3];
        }
        return true;
    }
    if (pf == "PF_G8") {
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
            const uint8_t g = src[i];
            outImg.pixels[i * 4 + 0] = g;
            outImg.pixels[i * 4 + 1] = g;
            outImg.pixels[i * 4 + 2] = g;
            outImg.pixels[i * 4 + 3] = 255;
        }
        return true;
    }

    const uint32_t bx = (w + 3u) / 4u;
    const uint32_t by = (h + 3u) / 4u;
    for (uint32_t ty = 0; ty < by; ++ty) {
        for (uint32_t tx = 0; tx < bx; ++tx) {
            if (pf == "PF_DXT1") {
                const uint8_t* blk = src + (static_cast<size_t>(ty) * bx + tx) * 8u;
                uint8_t px[16][4]{};
                DecodeBc1Block(blk, px, true);
                for (uint32_t y = 0; y < 4; ++y) {
                    const uint32_t dy = ty * 4u + y;
                    if (dy >= h) continue;
                    for (uint32_t x = 0; x < 4; ++x) {
                        const uint32_t dx = tx * 4u + x;
                        if (dx >= w) continue;
                        const size_t dst = (static_cast<size_t>(dy) * w + dx) * 4u;
                        std::memcpy(&outImg.pixels[dst], px[y * 4 + x], 4);
                    }
                }
            } else if (pf == "PF_DXT5") {
                const uint8_t* blk = src + (static_cast<size_t>(ty) * bx + tx) * 16u;
                uint8_t alpha[16]{};
                uint8_t px[16][4]{};
                DecodeBc4Block(blk, alpha);
                DecodeBc1Block(blk + 8, px, false);
                for (uint32_t y = 0; y < 4; ++y) {
                    const uint32_t dy = ty * 4u + y;
                    if (dy >= h) continue;
                    for (uint32_t x = 0; x < 4; ++x) {
                        const uint32_t dx = tx * 4u + x;
                        if (dx >= w) continue;
                        const size_t dst = (static_cast<size_t>(dy) * w + dx) * 4u;
                        outImg.pixels[dst + 0] = px[y * 4 + x][0];
                        outImg.pixels[dst + 1] = px[y * 4 + x][1];
                        outImg.pixels[dst + 2] = px[y * 4 + x][2];
                        outImg.pixels[dst + 3] = alpha[y * 4 + x];
                    }
                }
            } else if (pf == "PF_BC5") {
                const uint8_t* blk = src + (static_cast<size_t>(ty) * bx + tx) * 16u;
                uint8_t rx[16]{};
                uint8_t ry[16]{};
                DecodeBc4Block(blk, rx);
                DecodeBc4Block(blk + 8, ry);
                for (uint32_t y = 0; y < 4; ++y) {
                    const uint32_t dy = ty * 4u + y;
                    if (dy >= h) continue;
                    for (uint32_t x = 0; x < 4; ++x) {
                        const uint32_t dx = tx * 4u + x;
                        if (dx >= w) continue;
                        const uint8_t nxU = rx[y * 4 + x];
                        const uint8_t nyU = ry[y * 4 + x];
                        const float nx = (static_cast<float>(nxU) / 255.0f) * 2.0f - 1.0f;
                        const float ny = (static_cast<float>(nyU) / 255.0f) * 2.0f - 1.0f;
                        const float nz = std::sqrt(std::max(0.0f, 1.0f - nx * nx - ny * ny));
                        const uint8_t nzU = static_cast<uint8_t>(std::clamp((nz * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                        const size_t dst = (static_cast<size_t>(dy) * w + dx) * 4u;
                        outImg.pixels[dst + 0] = nxU;
                        outImg.pixels[dst + 1] = nyU;
                        outImg.pixels[dst + 2] = nzU;
                        outImg.pixels[dst + 3] = 255;
                    }
                }
            }
        }
    }
    return true;
}

bool FindAndReadStaticMeshBuffers(const uint8_t* data, size_t size, MeshData& outMesh) {
    // UE FPositionVertexBuffer layout:
    //   uint32 Stride (12), uint32 NumVertices,
    //   TBulkArray: int32 ElementSize (12), int32 ElementCount (== NumVertices), float[NumVertices * 3]
    for (size_t off = 0; off + 16 <= size; ++off) {
        const uint32_t stride = ReadLeAt<uint32_t>(data, off);
        if (stride != 12u) continue;
        const uint32_t numVerts = ReadLeAt<uint32_t>(data, off + 4);
        if (numVerts < 3u || numVerts > 2000000u) continue;
        const int32_t elemSize = ReadLeAt<int32_t>(data, off + 8);
        const int32_t elemCount = ReadLeAt<int32_t>(data, off + 12);
        if (elemSize != 12 || static_cast<uint32_t>(elemCount) != numVerts) continue;

        const size_t vertBytes = static_cast<size_t>(numVerts) * 12u;
        const size_t vertsStart = off + 16u;
        if (vertsStart + vertBytes > size) continue;

        bool finiteOk = true;
        float maxCoord = 0.0f;
        const size_t checkCount = std::min<size_t>(numVerts, 64u);
        for (size_t v = 0; v < checkCount; ++v) {
            const float x = ReadLeAt<float>(data, vertsStart + v * 12u + 0);
            const float y = ReadLeAt<float>(data, vertsStart + v * 12u + 4);
            const float z = ReadLeAt<float>(data, vertsStart + v * 12u + 8);
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
                std::fabs(x) > 1e7f || std::fabs(y) > 1e7f || std::fabs(z) > 1e7f) {
                finiteOk = false;
                break;
            }
            maxCoord = std::max({maxCoord, std::fabs(x), std::fabs(y), std::fabs(z)});
        }
        if (!finiteOk || maxCoord < 1e-4f) continue;

        // Search forward from vertsStart + vertBytes for FRawStaticIndexBuffer:
        //   int32 b32Bit (0 or 1), int32 ElementSize (2 or 4), int32 ElementCount (% 3 == 0)
        //   OR bare bulk array: int32 ElementSize (2 or 4), int32 ElementCount (% 3 == 0)
        const size_t searchBegin = vertsStart + vertBytes;
        const size_t searchEnd = std::min(size, searchBegin + 1024u * 1024u * 4u);
        std::vector<uint32_t> indices;
        bool foundIndices = false;

        for (size_t io = searchBegin; io + 8 <= searchEnd; ++io) {
            const int32_t idxElemSize = ReadLeAt<int32_t>(data, io);
            if (idxElemSize != 2 && idxElemSize != 4) continue;
            const int32_t idxCount = ReadLeAt<int32_t>(data, io + 4);
            if (idxCount < 3 || idxCount > 6000000 || (idxCount % 3) != 0) continue;
            const size_t idxBytes = static_cast<size_t>(idxCount) * static_cast<size_t>(idxElemSize);
            const size_t idxStart = io + 8u;
            if (idxStart + idxBytes > size) continue;

            bool allValid = true;
            uint32_t maxSeen = 0;
            for (int32_t k = 0; k < idxCount; ++k) {
                const uint32_t id = (idxElemSize == 2)
                    ? static_cast<uint32_t>(ReadLeAt<uint16_t>(data, idxStart + static_cast<size_t>(k) * 2u))
                    : ReadLeAt<uint32_t>(data, idxStart + static_cast<size_t>(k) * 4u);
                if (id >= numVerts) {
                    allValid = false;
                    break;
                }
                if (id > maxSeen) maxSeen = id;
            }
            if (!allValid || maxSeen == 0) continue;

            indices.resize(static_cast<size_t>(idxCount));
            for (int32_t k = 0; k < idxCount; ++k) {
                indices[static_cast<size_t>(k)] = (idxElemSize == 2)
                    ? static_cast<uint32_t>(ReadLeAt<uint16_t>(data, idxStart + static_cast<size_t>(k) * 2u))
                    : ReadLeAt<uint32_t>(data, idxStart + static_cast<size_t>(k) * 4u);
            }
            foundIndices = true;
            break;
        }

        if (!foundIndices) continue;

        outMesh = MeshData{};
        outMesh.vertices.resize(numVerts);
        for (uint32_t v = 0; v < numVerts; ++v) {
            const float ux = ReadLeAt<float>(data, vertsStart + v * 12u + 0);
            const float uy = ReadLeAt<float>(data, vertsStart + v * 12u + 4);
            const float uz = ReadLeAt<float>(data, vertsStart + v * 12u + 8);
            // Unreal Left-Handed Z-Up (cm) -> Pi Engine Left-Handed Y-Up (m)
            outMesh.vertices[v].position = {uy * 0.01f, uz * 0.01f, ux * 0.01f};
            outMesh.vertices[v].normal = {0.0f, 1.0f, 0.0f};
            outMesh.vertices[v].uv = {0.0f, 0.0f};
        }
        outMesh.indices = std::move(indices);
        ComputeMeshNormalsAndBounds(outMesh);
        AssignPlanarUvs(outMesh);
        return true;
    }
    return false;
}

} // namespace

bool UnrealAssetLoader::InspectUasset(const std::string& path, UassetPackageInfo& outInfo, std::string& outError) {
    std::vector<uint8_t> bytes;
    if (!PakVfs::ReadFileOrDisk(path, bytes, outError)) {
        return false;
    }
    std::vector<std::string> names;
    const std::string stem = PathFromUtf8(path).stem().string();
    return ParseUassetHeaderInternal(bytes.data(), bytes.size(), stem, outInfo, names, outError);
}

bool UnrealAssetLoader::LoadStaticMesh(const std::string& uassetPath, MeshData& outMesh, std::string& outError) {
    std::vector<uint8_t> uassetBytes;
    if (!PakVfs::ReadFileOrDisk(uassetPath, uassetBytes, outError)) {
        return false;
    }
    UassetPackageInfo info;
    std::vector<std::string> names;
    const std::string stem = PathFromUtf8(uassetPath).stem().string();
    if (!ParseUassetHeaderInternal(uassetBytes.data(), uassetBytes.size(), stem, info, names, outError)) {
        return false;
    }

    // Concatenate companion .uexp if present (UE4.16+ / UE5 split export payload).
    std::vector<uint8_t> payload = uassetBytes;
    std::vector<uint8_t> uexpBytes;
    if (LoadCompanionBuffer(uassetPath, ".uexp", uexpBytes)) {
        payload.insert(payload.end(), uexpBytes.begin(), uexpBytes.end());
    }

    if (FindAndReadStaticMeshBuffers(payload.data(), payload.size(), outMesh)) {
        return true;
    }

    outError = "Unreal .uasset parsed (class=" + info.assetClass +
               ", UE4=" + std::to_string(info.ue4Version) +
               ", UE5=" + std::to_string(info.ue5Version) +
               "), but no uncompressed FPositionVertexBuffer/FRawStaticIndexBuffer was found. "
               "Nanite-only, Zen IoStore, or encrypted cooked assets require exporting as FBX/glTF/USD from UE/Fab.";
    return false;
}

bool UnrealAssetLoader::LoadTexture2D(const std::string& uassetPath, ImageRGBA& outImage, std::string& outError) {
    std::vector<uint8_t> uassetBytes;
    if (!PakVfs::ReadFileOrDisk(uassetPath, uassetBytes, outError)) {
        return false;
    }
    UassetPackageInfo info;
    std::vector<std::string> names;
    const std::string stem = PathFromUtf8(uassetPath).stem().string();
    if (!ParseUassetHeaderInternal(uassetBytes.data(), uassetBytes.size(), stem, info, names, outError)) {
        return false;
    }

    std::vector<uint8_t> payload = uassetBytes;
    std::vector<uint8_t> uexpBytes;
    std::vector<uint8_t> ubulkBytes;
    if (LoadCompanionBuffer(uassetPath, ".uexp", uexpBytes)) {
        payload.insert(payload.end(), uexpBytes.begin(), uexpBytes.end());
    }
    if (LoadCompanionBuffer(uassetPath, ".ubulk", ubulkBytes)) {
        payload.insert(payload.end(), ubulkBytes.begin(), ubulkBytes.end());
    }

    const std::string pf = !info.pixelFormat.empty()
        ? info.pixelFormat
        : DetectPixelFormatInBytes(names, payload.data(), payload.size());
    if (pf.empty()) {
        outError = "Unsupported or missing pixel format tag in Texture2D .uasset (class=" + info.assetClass + ").";
        return false;
    }

    // Search for FTexture2DMipMap layout: int32 byteCount, byteCount bytes of pixels, int32 SizeX, int32 SizeY
    // OR prefixed layout: int32 SizeX, int32 SizeY, int32 byteCount, byteCount bytes of pixels
    const uint8_t* data = payload.data();
    const size_t size = payload.size();
    auto isValidDim = [](int32_t d) { return d >= 1 && d <= 8192; };

    for (size_t off = 0; off + 12 <= size; ++off) {
        const int32_t a = ReadLeAt<int32_t>(data, off);
        const int32_t b = ReadLeAt<int32_t>(data, off + 4);
        const int32_t c = ReadLeAt<int32_t>(data, off + 8);

        // Pattern 1: SizeX, SizeY, ByteCount, Pixels[ByteCount]
        if (isValidDim(a) && isValidDim(b) && c > 0) {
            const size_t expected = ExpectedPixelDataSize(pf, static_cast<uint32_t>(a), static_cast<uint32_t>(b));
            if (expected > 0 && static_cast<size_t>(c) == expected && off + 12u + expected <= size) {
                if (DecodePixelBuffer(pf, static_cast<uint32_t>(a), static_cast<uint32_t>(b), data + off + 12u, expected, outImage)) {
                    return true;
                }
            }
        }

        // Pattern 2: ByteCount, Pixels[ByteCount], SizeX, SizeY
        if (a > 0 && static_cast<size_t>(a) <= size && off + 4u + static_cast<size_t>(a) + 8u <= size) {
            const int32_t w = ReadLeAt<int32_t>(data, off + 4u + static_cast<size_t>(a));
            const int32_t h = ReadLeAt<int32_t>(data, off + 4u + static_cast<size_t>(a) + 4u);
            if (isValidDim(w) && isValidDim(h)) {
                const size_t expected = ExpectedPixelDataSize(pf, static_cast<uint32_t>(w), static_cast<uint32_t>(h));
                if (expected > 0 && static_cast<size_t>(a) == expected) {
                    if (DecodePixelBuffer(pf, static_cast<uint32_t>(w), static_cast<uint32_t>(h), data + off + 4u, expected, outImage)) {
                        return true;
                    }
                }
            }
        }
    }

    outError = "Could not locate matching FTexture2DMipMap bulk data for format " + pf + " in .uasset.";
    return false;
}

bool UnrealAssetLoader::ExtractTexture2DToPng(
    const std::string& uassetPath,
    const std::string& outPngPath,
    std::string& outError) {
    ImageRGBA img;
    if (!LoadTexture2D(uassetPath, img, outError)) {
        return false;
    }
    std::error_code ec;
    const fs::path parent = PathFromUtf8(outPngPath).parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
    }
    return ImageIO::SavePng(outPngPath, img.width, img.height, img.pixels.data(), outError);
}

} // namespace Pi
