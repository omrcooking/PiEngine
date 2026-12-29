#include "Core/ModelImporter.hpp"
#include "Core/ImageIO.hpp"
#include "Core/UnrealAssetLoader.hpp"
#include "Core/ZipArchive.hpp"

#include <ufbx.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace Pi {

namespace {

namespace fs = std::filesystem;

fs::path PathFromUtf8(const std::string& s) {
    return fs::path(reinterpret_cast<const char8_t*>(s.c_str()));
}

std::string PathToUtf8(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string NormalizeExt(const std::string& raw) {
    std::string e = ToLower(raw);
    if (!e.empty() && e.front() != '.') e.insert(e.begin(), '.');
    return e;
}

std::string SanitizeStem(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '_' || c == '-') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ' || c == '.') {
            if (out.empty() || out.back() != '_') out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out.empty() ? "ImportedModel" : out;
}

float LinearToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    if (c <= 0.0031308f) return c * 12.92f;
    return 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

// Extracts a single RGBA channel (0=R, 1=G, 2=B, 3=A) into a grayscale PNG so
// DX12 shaders sampling .r always receive true AO/Roughness from packed ORM/metallicRoughness maps.
std::string UnpackChannelToGrayPng(const std::string& srcImgPath, int channelIdx, const fs::path& outPngPath) {
    if (srcImgPath.empty() || channelIdx < 0 || channelIdx > 3) return {};
    ImageRGBA img;
    std::string err;
    if (!ImageIO::LoadImage(srcImgPath, img, err) || img.width == 0 || img.height == 0) {
        return {};
    }
    const size_t count = static_cast<size_t>(img.width) * static_cast<size_t>(img.height);
    if (img.pixels.size() < count * 4u) return {};
    std::vector<uint8_t> gray(count * 4u, 255u);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t v = img.pixels[i * 4u + static_cast<size_t>(channelIdx)];
        gray[i * 4u + 0] = v;
        gray[i * 4u + 1] = v;
        gray[i * 4u + 2] = v;
        gray[i * 4u + 3] = 255;
    }
    std::error_code ec;
    fs::create_directories(outPngPath.parent_path(), ec);
    const std::string outStr = PathToUtf8(outPngPath);
    if (!ImageIO::SavePng(outStr, img.width, img.height, gray.data(), err)) {
        return {};
    }
    return outStr;
}

std::string UrlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            const int hi = hexVal(in[i + 1]);
            const int lo = hexVal(in[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

std::vector<uint8_t> DecodeBase64(const std::string& input) {
    static const int8_t kTable[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve(input.size() * 3u / 4u);
    uint32_t val = 0;
    int bits = -8;
    for (unsigned char c : input) {
        const int8_t d = kTable[c];
        if (d < 0) continue;
        val = (val << 6) | static_cast<uint32_t>(d);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<uint8_t>((val >> bits) & 0xFFu));
            bits -= 8;
        }
    }
    return out;
}

std::string DetectImageExt(const uint8_t* data, size_t size, const std::string& mimeHint) {
    if (size >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') return ".png";
    if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) return ".jpg";
    if (size >= 2 && data[0] == 'B' && data[1] == 'M') return ".bmp";
    if (size >= 12 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0) return ".webp";
    if (size >= 6 && (std::memcmp(data, "GIF87a", 6) == 0 || std::memcmp(data, "GIF89a", 6) == 0)) return ".gif";
    const std::string m = ToLower(mimeHint);
    if (m.find("png") != std::string::npos) return ".png";
    if (m.find("jpeg") != std::string::npos || m.find("jpg") != std::string::npos) return ".jpg";
    if (m.find("webp") != std::string::npos) return ".webp";
    if (m.find("bmp") != std::string::npos) return ".bmp";
    if (m.find("tga") != std::string::npos) return ".tga";
    return ".bin";
}

std::string SaveEmbeddedImage(
    const uint8_t* bytes,
    size_t size,
    const fs::path& modelDir,
    const std::string& stem,
    const std::string& slotName,
    const std::string& mimeHint = "") {
    if (!bytes || size == 0) return {};
    const std::string ext = DetectImageExt(bytes, size, mimeHint);
    if (ext == ".bin") return {};
    std::error_code ec;
    const fs::path texDir = modelDir / "textures";
    fs::create_directories(texDir, ec);
    const fs::path outPath = texDir / PathFromUtf8(SanitizeStem(stem) + "_" + slotName + ext);
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return {};
    out.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(size));
    out.close();
    return out ? PathToUtf8(outPath) : std::string{};
}

std::string ResolveTextureFile(
    const std::string& rawRef,
    const fs::path& modelDir,
    const fs::path& searchRootDir,
    bool allowRecursiveRoot) {
    if (rawRef.empty()) return {};
    std::string ref = UrlDecode(rawRef);
    for (char& c : ref) {
        if (c == '\\') c = '/';
    }

    std::error_code ec;
    // 1. Direct relative to modelDir
    fs::path cand = modelDir / PathFromUtf8(ref);
    if (fs::exists(cand, ec) && !fs::is_directory(cand, ec)) {
        return PathToUtf8(fs::weakly_canonical(cand, ec));
    }
    // 2. Direct absolute (only if it actually exists)
    cand = PathFromUtf8(ref);
    if (cand.is_absolute() && fs::exists(cand, ec) && !fs::is_directory(cand, ec)) {
        return PathToUtf8(fs::weakly_canonical(cand, ec));
    }

    const std::string targetNameLower = ToLower(PathFromUtf8(ref).filename().string());
    if (targetNameLower.empty()) return {};

    // 3. Check modelDir/textures and modelDir/Textures
    for (const char* sub : {"textures", "Textures", "tex", "Maps", "maps"}) {
        const fs::path p = modelDir / sub / PathFromUtf8(PathFromUtf8(ref).filename().string());
        if (fs::exists(p, ec) && !fs::is_directory(p, ec)) {
            return PathToUtf8(fs::weakly_canonical(p, ec));
        }
    }

    // 4. Case-insensitive filename search inside searchRootDir (e.g. extracted ZIP root)
    if (allowRecursiveRoot && !searchRootDir.empty() && fs::exists(searchRootDir, ec)) {
        for (const auto& entry : fs::recursive_directory_iterator(
                 searchRootDir, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (ToLower(entry.path().filename().string()) == targetNameLower) {
                return PathToUtf8(fs::weakly_canonical(entry.path(), ec));
            }
        }
    }
    return {};
}

// ==============================================================================
// Minimal JSON parser for glTF / GLB material & texture discovery
// ==============================================================================
struct MiniJson {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<MiniJson> arr;
    std::map<std::string, MiniJson> obj;

    const MiniJson* Get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }
    size_t AsSize(size_t def = 0) const {
        return (type == Type::Number && n >= 0.0) ? static_cast<size_t>(n) : def;
    }
    double AsNumber(double def = 0.0) const {
        return (type == Type::Number) ? n : def;
    }
    const std::string* AsString() const {
        return (type == Type::String) ? &s : nullptr;
    }
    const std::vector<MiniJson>* AsArray() const {
        return (type == Type::Array) ? &arr : nullptr;
    }
};

class MiniJsonParser {
public:
    explicit MiniJsonParser(const std::string& text) : s_(text) {}

    bool Parse(MiniJson& out) {
        SkipWs();
        if (!ParseValue(out, 0)) return false;
        return true;
    }

private:
    const std::string& s_;
    size_t pos_ = 0;

    void SkipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool ParseString(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\' && pos_ < s_.size()) {
                char esc = s_[pos_++];
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u':
                    if (pos_ + 4 <= s_.size()) {
                        out.push_back('?');
                        pos_ += 4;
                    }
                    break;
                default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseValue(MiniJson& out, int depth) {
        if (depth > 64) return false;
        SkipWs();
        if (pos_ >= s_.size()) return false;
        const char c = s_[pos_];
        if (c == '{') {
            out.type = MiniJson::Type::Object;
            ++pos_;
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
            while (pos_ < s_.size()) {
                SkipWs();
                std::string key;
                if (!ParseString(key)) return false;
                SkipWs();
                if (pos_ >= s_.size() || s_[pos_] != ':') return false;
                ++pos_;
                MiniJson val;
                if (!ParseValue(val, depth + 1)) return false;
                out.obj[std::move(key)] = std::move(val);
                SkipWs();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            out.type = MiniJson::Type::Array;
            ++pos_;
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
            while (pos_ < s_.size()) {
                MiniJson val;
                if (!ParseValue(val, depth + 1)) return false;
                out.arr.push_back(std::move(val));
                SkipWs();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
                return false;
            }
            return false;
        }
        if (c == '"') {
            out.type = MiniJson::Type::String;
            return ParseString(out.s);
        }
        if (s_.compare(pos_, 4, "true") == 0) {
            out.type = MiniJson::Type::Bool; out.b = true; pos_ += 4; return true;
        }
        if (s_.compare(pos_, 5, "false") == 0) {
            out.type = MiniJson::Type::Bool; out.b = false; pos_ += 5; return true;
        }
        if (s_.compare(pos_, 4, "null") == 0) {
            out.type = MiniJson::Type::Null; pos_ += 4; return true;
        }
        const char* start = s_.c_str() + pos_;
        char* end = nullptr;
        out.n = std::strtod(start, &end);
        if (end == start) return false;
        out.type = MiniJson::Type::Number;
        pos_ = static_cast<size_t>(end - s_.c_str());
        return true;
    }
};

void DiscoverGltfTextures(
    const fs::path& modelPath,
    const fs::path& searchRootDir,
    bool allowRecursiveRoot,
    ImportedModelInfo& info) {
    std::ifstream in(modelPath, std::ios::binary);
    if (!in.is_open()) return;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return;

    std::string jsonStr;
    std::vector<uint8_t> glbBin;
    const std::string ext = ToLower(modelPath.extension().string());

    if (ext == ".glb" && bytes.size() >= 20 && std::memcmp(bytes.data(), "glTF", 4) == 0) {
        size_t off = 12;
        while (off + 8 <= bytes.size()) {
            uint32_t chunkLen = 0;
            uint32_t chunkType = 0;
            std::memcpy(&chunkLen, bytes.data() + off, 4);
            std::memcpy(&chunkType, bytes.data() + off + 4, 4);
            off += 8;
            if (off + chunkLen > bytes.size()) break;
            if (chunkType == 0x4E4F534Au /* JSON */ && jsonStr.empty()) {
                jsonStr.assign(reinterpret_cast<const char*>(bytes.data() + off), chunkLen);
            } else if (chunkType == 0x004E4942u /* BIN */ && glbBin.empty()) {
                glbBin.assign(bytes.data() + off, bytes.data() + off + chunkLen);
            }
            off += chunkLen;
        }
    } else {
        jsonStr.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    MiniJson root;
    MiniJsonParser parser(jsonStr);
    if (!parser.Parse(root)) return;

    const auto* materials = root.Get("materials") ? root.Get("materials")->AsArray() : nullptr;
    if (!materials || materials->empty()) return;
    const auto* textures = root.Get("textures") ? root.Get("textures")->AsArray() : nullptr;
    const auto* images = root.Get("images") ? root.Get("images")->AsArray() : nullptr;
    const auto* bufferViews = root.Get("bufferViews") ? root.Get("bufferViews")->AsArray() : nullptr;

    const fs::path modelDir = modelPath.parent_path();
    const std::string stem = modelPath.stem().string();

    auto resolveTexIndex = [&](const MiniJson* texRef, const std::string& slotName) -> std::string {
        if (!texRef || !textures || !images) return {};
        const MiniJson* idxNode = texRef->Get("index");
        if (!idxNode) return {};
        const size_t texIdx = idxNode->AsSize();
        if (texIdx >= textures->size()) return {};
        const MiniJson* srcNode = (*textures)[texIdx].Get("source");
        if (!srcNode) return {};
        const size_t imgIdx = srcNode->AsSize();
        if (imgIdx >= images->size()) return {};
        const MiniJson& imgObj = (*images)[imgIdx];
        const std::string mime = imgObj.Get("mimeType") && imgObj.Get("mimeType")->AsString()
            ? *imgObj.Get("mimeType")->AsString()
            : std::string{};

        if (const MiniJson* uriNode = imgObj.Get("uri"); uriNode && uriNode->AsString()) {
            const std::string& uri = *uriNode->AsString();
            if (uri.rfind("data:", 0) == 0) {
                const size_t comma = uri.find(',');
                if (comma != std::string::npos) {
                    const std::string header = uri.substr(0, comma);
                    const std::vector<uint8_t> decoded = DecodeBase64(uri.substr(comma + 1));
                    return SaveEmbeddedImage(decoded.data(), decoded.size(), modelDir, stem, slotName, header);
                }
            }
            return ResolveTextureFile(uri, modelDir, searchRootDir, allowRecursiveRoot);
        }

        if (const MiniJson* bvNode = imgObj.Get("bufferView"); bvNode && bufferViews && !glbBin.empty()) {
            const size_t bvIdx = bvNode->AsSize();
            if (bvIdx < bufferViews->size()) {
                const MiniJson& bv = (*bufferViews)[bvIdx];
                const size_t byteOff = bv.Get("byteOffset") ? bv.Get("byteOffset")->AsSize() : 0;
                const size_t byteLen = bv.Get("byteLength") ? bv.Get("byteLength")->AsSize() : 0;
                if (byteLen > 0 && byteOff + byteLen <= glbBin.size()) {
                    return SaveEmbeddedImage(glbBin.data() + byteOff, byteLen, modelDir, stem, slotName, mime);
                }
            }
        }
        return {};
    };

    // Gather material indices actually referenced by triangle primitives in meshes[].
    std::vector<size_t> usedMatIndices;
    if (const auto* meshes = root.Get("meshes") ? root.Get("meshes")->AsArray() : nullptr) {
        std::set<size_t> seen;
        for (const MiniJson& m : *meshes) {
            const auto* prims = m.Get("primitives") ? m.Get("primitives")->AsArray() : nullptr;
            if (!prims) continue;
            for (const MiniJson& p : *prims) {
                const int mode = p.Get("mode") ? static_cast<int>(p.Get("mode")->AsNumber(4.0)) : 4;
                if (mode != 4) continue;
                if (const MiniJson* matNode = p.Get("material")) {
                    const size_t idx = matNode->AsSize();
                    if (idx < materials->size() && seen.insert(idx).second) {
                        usedMatIndices.push_back(idx);
                    }
                }
            }
        }
    }
    if (usedMatIndices.empty()) {
        usedMatIndices.push_back(0);
    }

    auto extractMaterial = [&](size_t matIdx, ImportedSubPart& outPart) {
        const MiniJson& mat = (*materials)[matIdx];
        const std::string matSlot = "mat" + std::to_string(matIdx);
        if (const MiniJson* nameNode = mat.Get("name"); nameNode && nameNode->AsString() && !nameNode->AsString()->empty()) {
            outPart.name = *nameNode->AsString();
        } else {
            outPart.name = stem + "_" + matSlot;
        }
        outPart.meshPath = PathToUtf8(modelPath) + "#mat=" + std::to_string(matIdx);

        if (const MiniJson* pbr = mat.Get("pbrMetallicRoughness")) {
            if (const auto* bcf = pbr->Get("baseColorFactor") ? pbr->Get("baseColorFactor")->AsArray() : nullptr; bcf && bcf->size() >= 3) {
                // glTF baseColorFactor is linear RGB; Pi Engine converts baseColor sRGB->Linear in DX12!
                outPart.baseColor = {
                    LinearToSrgb(static_cast<float>((*bcf)[0].AsNumber(1.0))),
                    LinearToSrgb(static_cast<float>((*bcf)[1].AsNumber(1.0))),
                    LinearToSrgb(static_cast<float>((*bcf)[2].AsNumber(1.0)))
                };
                outPart.hasMaterialValues = true;
            }
            if (const MiniJson* rf = pbr->Get("roughnessFactor")) {
                outPart.roughness = static_cast<float>(rf->AsNumber(0.5));
                outPart.hasMaterialValues = true;
            }
            if (const MiniJson* mf = pbr->Get("metallicFactor")) {
                outPart.metallic = static_cast<float>(mf->AsNumber(0.0));
                outPart.hasMaterialValues = true;
            }
            outPart.albedoPath = resolveTexIndex(pbr->Get("baseColorTexture"), matSlot + "_albedo");
            const std::string mrPath = resolveTexIndex(pbr->Get("metallicRoughnessTexture"), matSlot + "_mr");
            if (!mrPath.empty()) {
                // glTF packs Roughness in Green (channel 1); DX12 reads gRoughnessMap.r!
                const fs::path roughOut = modelDir / "textures" / PathFromUtf8(SanitizeStem(stem) + "_" + matSlot + "_rough.png");
                const std::string unpacked = UnpackChannelToGrayPng(mrPath, 1, roughOut);
                outPart.roughnessPath = !unpacked.empty() ? unpacked : mrPath;
            }
        } else if (const MiniJson* exts = mat.Get("extensions")) {
            if (const MiniJson* sg = exts->Get("KHR_materials_pbrSpecularGlossiness")) {
                if (const auto* df = sg->Get("diffuseFactor") ? sg->Get("diffuseFactor")->AsArray() : nullptr; df && df->size() >= 3) {
                    outPart.baseColor = {
                        LinearToSrgb(static_cast<float>((*df)[0].AsNumber(1.0))),
                        LinearToSrgb(static_cast<float>((*df)[1].AsNumber(1.0))),
                        LinearToSrgb(static_cast<float>((*df)[2].AsNumber(1.0)))
                    };
                    outPart.hasMaterialValues = true;
                }
                if (const MiniJson* gf = sg->Get("glossinessFactor")) {
                    outPart.roughness = std::clamp(1.0f - static_cast<float>(gf->AsNumber(0.5)), 0.04f, 1.0f);
                    outPart.hasMaterialValues = true;
                }
                outPart.albedoPath = resolveTexIndex(sg->Get("diffuseTexture"), matSlot + "_albedo");
            }
        }

        outPart.normalPath = resolveTexIndex(mat.Get("normalTexture"), matSlot + "_normal");
        outPart.aoPath = resolveTexIndex(mat.Get("occlusionTexture"), matSlot + "_ao");
        if (!outPart.albedoPath.empty() && !outPart.hasMaterialValues) {
            outPart.baseColor = {1.0f, 1.0f, 1.0f};
        }
    };

    std::vector<ImportedSubPart> parts;
    parts.reserve(usedMatIndices.size());
    for (size_t matIdx : usedMatIndices) {
        ImportedSubPart sp;
        extractMaterial(matIdx, sp);
        parts.push_back(std::move(sp));
    }

    // Choose primary material for top-level info (prefer first with albedoPath)
    size_t bestIdx = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!parts[i].albedoPath.empty()) { bestIdx = i; break; }
    }
    const ImportedSubPart& best = parts[bestIdx];
    info.albedoPath = best.albedoPath;
    info.normalPath = best.normalPath;
    info.roughnessPath = best.roughnessPath;
    info.aoPath = best.aoPath;
    info.baseColor = best.baseColor;
    info.roughness = best.roughness;
    info.metallic = best.metallic;
    info.hasMaterialValues = best.hasMaterialValues;

    if (parts.size() > 1) {
        info.subParts = std::move(parts);
    }
}

void DiscoverFbxTextures(
    const fs::path& modelPath,
    const fs::path& searchRootDir,
    bool allowRecursiveRoot,
    ImportedModelInfo& info) {
    ufbx_load_opts opts{};
    opts.ignore_geometry = true;
    opts.ignore_animation = true;
    ufbx_error err{};
    const std::string pathUtf8 = PathToUtf8(modelPath);
    ufbx_scene* scene = ufbx_load_file(pathUtf8.c_str(), &opts, &err);
    if (!scene) return;

    const fs::path modelDir = modelPath.parent_path();
    const std::string stem = modelPath.stem().string();

    auto resolveUfbxTex = [&](const ufbx_texture* tex, const std::string& slotName) -> std::string {
        if (!tex) return {};
        if (tex->content.size > 0 && tex->content.data) {
            const std::string saved = SaveEmbeddedImage(
                static_cast<const uint8_t*>(tex->content.data),
                tex->content.size,
                modelDir,
                stem,
                slotName);
            if (!saved.empty()) return saved;
        }
        if (tex->relative_filename.length > 0) {
            std::string rel(tex->relative_filename.data, tex->relative_filename.length);
            std::string r = ResolveTextureFile(rel, modelDir, searchRootDir, allowRecursiveRoot);
            if (!r.empty()) return r;
        }
        if (tex->filename.length > 0) {
            std::string fn(tex->filename.data, tex->filename.length);
            std::string r = ResolveTextureFile(fn, modelDir, searchRootDir, allowRecursiveRoot);
            if (!r.empty()) return r;
        }
        return {};
    };

    for (size_t i = 0; i < scene->materials.count; ++i) {
        const ufbx_material* m = scene->materials.data[i];
        if (!m) continue;

        if (info.albedoPath.empty()) {
            info.albedoPath = resolveUfbxTex(m->pbr.base_color.texture, "albedo");
            if (info.albedoPath.empty()) info.albedoPath = resolveUfbxTex(m->fbx.diffuse_color.texture, "albedo");
        }
        if (info.normalPath.empty()) {
            info.normalPath = resolveUfbxTex(m->pbr.normal_map.texture, "normal");
            if (info.normalPath.empty()) info.normalPath = resolveUfbxTex(m->fbx.normal_map.texture, "normal");
            if (info.normalPath.empty()) info.normalPath = resolveUfbxTex(m->fbx.bump.texture, "normal");
        }
        if (info.roughnessPath.empty()) {
            info.roughnessPath = resolveUfbxTex(m->pbr.roughness.texture, "roughness");
        }
        if (info.aoPath.empty()) {
            info.aoPath = resolveUfbxTex(m->pbr.ambient_occlusion.texture, "ao");
        }
        if (!info.hasMaterialValues) {
            if (m->pbr.base_color.has_value) {
                info.baseColor = {
                    static_cast<float>(m->pbr.base_color.value_vec3.x),
                    static_cast<float>(m->pbr.base_color.value_vec3.y),
                    static_cast<float>(m->pbr.base_color.value_vec3.z)
                };
                info.hasMaterialValues = true;
            } else if (m->fbx.diffuse_color.has_value) {
                info.baseColor = {
                    static_cast<float>(m->fbx.diffuse_color.value_vec3.x),
                    static_cast<float>(m->fbx.diffuse_color.value_vec3.y),
                    static_cast<float>(m->fbx.diffuse_color.value_vec3.z)
                };
                info.hasMaterialValues = true;
            }
            if (m->pbr.roughness.has_value) {
                info.roughness = static_cast<float>(m->pbr.roughness.value_real);
            }
            if (m->pbr.metalness.has_value) {
                info.metallic = static_cast<float>(m->pbr.metalness.value_real);
            }
        }
        if (!info.albedoPath.empty() && !info.normalPath.empty()) break;
    }

    ufbx_free_scene(scene);
}

std::string ExtractMtlTextureToken(const std::string& rest) {
    // Skip optional MTL flags such as -bm 1.0 or -s 1 1 1
    std::istringstream iss(rest);
    std::string tok;
    std::string lastValid;
    while (iss >> tok) {
        if (!tok.empty() && tok[0] == '-') {
            // Skip numeric arguments following flags
            std::string next;
            if (tok == "-bm" || tok == "-clamp" || tok == "-blendu" || tok == "-blendv" || tok == "-imfchan") {
                iss >> next;
            } else if (tok == "-o" || tok == "-s" || tok == "-t") {
                iss >> next; iss >> next; iss >> next;
            }
            continue;
        }
        lastValid = tok;
    }
    return lastValid;
}

void DiscoverObjTextures(
    const fs::path& modelPath,
    const fs::path& searchRootDir,
    bool allowRecursiveRoot,
    ImportedModelInfo& info) {
    const fs::path modelDir = modelPath.parent_path();
    fs::path mtlPath;

    // Scan top lines of .obj for mtllib
    std::ifstream objIn(modelPath);
    std::string line;
    int scanned = 0;
    while (objIn && scanned < 200 && std::getline(objIn, line)) {
        ++scanned;
        if (line.rfind("mtllib ", 0) == 0 || line.rfind("mtllib\t", 0) == 0) {
            std::string ref = line.substr(7);
            while (!ref.empty() && (ref.back() == '\r' || ref.back() == '\n' || ref.back() == ' ')) ref.pop_back();
            const std::string resolved = ResolveTextureFile(ref, modelDir, searchRootDir, allowRecursiveRoot);
            if (!resolved.empty()) {
                mtlPath = PathFromUtf8(resolved);
                break;
            }
        }
    }
    if (mtlPath.empty()) {
        std::error_code ec;
        const fs::path fallback = modelDir / PathFromUtf8(modelPath.stem().string() + ".mtl");
        if (fs::exists(fallback, ec) && !fs::is_directory(fallback, ec)) {
            mtlPath = fallback;
        }
    }
    if (mtlPath.empty()) return;

    std::ifstream mtlIn(mtlPath);
    const fs::path mtlDir = mtlPath.parent_path();
    while (mtlIn && std::getline(mtlIn, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
        if (start >= line.size() || line[start] == '#') continue;
        const std::string trimmed = line.substr(start);
        const size_t sp = trimmed.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        const std::string key = ToLower(trimmed.substr(0, sp));
        const std::string val = trimmed.substr(sp + 1);

        if (key == "kd" && !info.hasMaterialValues) {
            std::istringstream iss(val);
            float r = 1.0f, g = 1.0f, b = 1.0f;
            if (iss >> r >> g >> b) {
                info.baseColor = {r, g, b};
                info.hasMaterialValues = true;
            }
        } else if (key == "map_kd" && info.albedoPath.empty()) {
            info.albedoPath = ResolveTextureFile(ExtractMtlTextureToken(val), mtlDir, searchRootDir, allowRecursiveRoot);
        } else if ((key == "map_bump" || key == "bump" || key == "norm") && info.normalPath.empty()) {
            info.normalPath = ResolveTextureFile(ExtractMtlTextureToken(val), mtlDir, searchRootDir, allowRecursiveRoot);
        } else if ((key == "map_pr" || key == "map_ns" || key == "map_roughness") && info.roughnessPath.empty()) {
            info.roughnessPath = ResolveTextureFile(ExtractMtlTextureToken(val), mtlDir, searchRootDir, allowRecursiveRoot);
        } else if ((key == "map_ao" || key == "map_ka") && info.aoPath.empty()) {
            info.aoPath = ResolveTextureFile(ExtractMtlTextureToken(val), mtlDir, searchRootDir, allowRecursiveRoot);
        }
    }
}

void DiscoverFabJsonManifest(
    const fs::path& searchRootDir,
    ImportedModelInfo& info) {
    std::error_code ec;
    if (!fs::exists(searchRootDir, ec) || !fs::is_directory(searchRootDir, ec)) return;
    for (const auto& entry : fs::recursive_directory_iterator(
             searchRootDir, fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (NormalizeExt(entry.path().extension().string()) != ".json") continue;
        std::ifstream jf(entry.path());
        if (!jf.is_open()) continue;
        const std::string text((std::istreambuf_iterator<char>(jf)), std::istreambuf_iterator<char>());
        if (text.find("\"maps\"") == std::string::npos &&
            text.find("\"semanticTags\"") == std::string::npos &&
            text.find("\"meshes\"") == std::string::npos) {
            continue;
        }
        MiniJson root;
        MiniJsonParser parser(text);
        if (!parser.Parse(root)) continue;
        const fs::path jsonDir = entry.path().parent_path();

        if (const auto* maps = root.Get("maps") ? root.Get("maps")->AsArray() : nullptr) {
            for (const MiniJson& m : *maps) {
                const std::string type = (m.Get("type") && m.Get("type")->AsString()) ? ToLower(*m.Get("type")->AsString()) : "";
                const std::string uri = (m.Get("uri") && m.Get("uri")->AsString()) ? *m.Get("uri")->AsString() : "";
                if (uri.empty()) continue;
                const std::string resolved = ResolveTextureFile(uri, jsonDir, searchRootDir, true);
                if (resolved.empty()) continue;
                if ((type.find("albedo") != std::string::npos || type.find("basecolor") != std::string::npos || type.find("diffuse") != std::string::npos) && info.albedoPath.empty()) {
                    info.albedoPath = resolved;
                } else if (type.find("normal") != std::string::npos && info.normalPath.empty()) {
                    info.normalPath = resolved;
                } else if (type.find("rough") != std::string::npos && info.roughnessPath.empty()) {
                    info.roughnessPath = resolved;
                } else if ((type.find("ao") != std::string::npos || type.find("occlusion") != std::string::npos) && info.aoPath.empty()) {
                    info.aoPath = resolved;
                } else if (type.find("orm") != std::string::npos || type.find("ordp") != std::string::npos) {
                    const fs::path texOutDir = jsonDir / "textures";
                    if (info.aoPath.empty()) {
                        info.aoPath = UnpackChannelToGrayPng(resolved, 0, texOutDir / PathFromUtf8(SanitizeStem(info.displayName) + "_fab_ao.png"));
                    }
                    if (info.roughnessPath.empty()) {
                        info.roughnessPath = UnpackChannelToGrayPng(resolved, 1, texOutDir / PathFromUtf8(SanitizeStem(info.displayName) + "_fab_rough.png"));
                    }
                }
            }
        }
        break;
    }
}

void DiscoverUassetCompanionTextures(
    const fs::path& modelPath,
    const fs::path& searchRootDir,
    bool recursive,
    ImportedModelInfo& info) {
    std::error_code ec;
    if (!fs::exists(searchRootDir, ec) || !fs::is_directory(searchRootDir, ec)) return;
    const fs::path outDir = modelPath.parent_path() / "textures";
    fs::create_directories(outDir, ec);

    auto hasAny = [](const std::string& hay, std::initializer_list<const char*> needles) {
        for (const char* n : needles) {
            if (hay.find(n) != std::string::npos) return true;
        }
        return false;
    };

    auto tryFile = [&](const fs::path& p) {
        if (NormalizeExt(p.extension().string()) != ".uasset") return;
        const std::string pUtf8 = PathToUtf8(p);
        UassetPackageInfo uinfo;
        std::string err;
        if (!UnrealAssetLoader::InspectUasset(pUtf8, uinfo, err) || uinfo.assetClass != "Texture2D") return;

        const std::string stemLower = ToLower(p.stem().string());
        const fs::path pngPath = outDir / PathFromUtf8(SanitizeStem(p.stem().string()) + ".png");

        if (hasAny(stemLower, {"_orm", "_ordp", "_arm"})) {
            if (!UnrealAssetLoader::ExtractTexture2DToPng(pUtf8, PathToUtf8(pngPath), err)) return;
            if (info.aoPath.empty()) {
                info.aoPath = UnpackChannelToGrayPng(PathToUtf8(pngPath), 0, outDir / PathFromUtf8(SanitizeStem(p.stem().string()) + "_ao.png"));
            }
            if (info.roughnessPath.empty()) {
                info.roughnessPath = UnpackChannelToGrayPng(PathToUtf8(pngPath), 1, outDir / PathFromUtf8(SanitizeStem(p.stem().string()) + "_rough.png"));
            }
        } else if (hasAny(stemLower, {"normal", "norm", "nrm", "_n"}) && info.normalPath.empty()) {
            if (UnrealAssetLoader::ExtractTexture2DToPng(pUtf8, PathToUtf8(pngPath), err)) {
                info.normalPath = PathToUtf8(pngPath);
            }
        } else if (hasAny(stemLower, {"rough", "rgh", "_r"}) && info.roughnessPath.empty()) {
            if (UnrealAssetLoader::ExtractTexture2DToPng(pUtf8, PathToUtf8(pngPath), err)) {
                info.roughnessPath = PathToUtf8(pngPath);
            }
        } else if (hasAny(stemLower, {"ambientocclusion", "occlusion", "_ao"}) && info.aoPath.empty()) {
            if (UnrealAssetLoader::ExtractTexture2DToPng(pUtf8, PathToUtf8(pngPath), err)) {
                info.aoPath = PathToUtf8(pngPath);
            }
        } else if (hasAny(stemLower, {"albedo", "basecolor", "base_color", "diffuse", "diff", "_d", "_bc", "_col", "_color"}) && info.albedoPath.empty()) {
            if (UnrealAssetLoader::ExtractTexture2DToPng(pUtf8, PathToUtf8(pngPath), err)) {
                info.albedoPath = PathToUtf8(pngPath);
            }
        } else if (info.albedoPath.empty()) {
            if (UnrealAssetLoader::ExtractTexture2DToPng(pUtf8, PathToUtf8(pngPath), err)) {
                info.albedoPath = PathToUtf8(pngPath);
            }
        }
    };

    if (recursive) {
        for (const auto& entry : fs::recursive_directory_iterator(
                 searchRootDir, fs::directory_options::skip_permission_denied, ec)) {
            if (entry.is_regular_file(ec)) tryFile(entry.path());
        }
    } else {
        for (const auto& entry : fs::directory_iterator(
                 searchRootDir, fs::directory_options::skip_permission_denied, ec)) {
            if (entry.is_regular_file(ec)) tryFile(entry.path());
        }
    }
}

void FallbackKeywordTextureScan(
    const std::vector<fs::path>& scanDirs,
    bool recursive,
    bool fromArchive,
    ImportedModelInfo& info) {
    std::vector<std::string> images;
    std::error_code ec;

    auto visitFile = [&](const fs::path& p) {
        const std::string ext = NormalizeExt(p.extension().string());
        if (!ModelImporter::IsImageExtension(ext)) return;
        images.push_back(PathToUtf8(fs::weakly_canonical(p, ec)));
    };

    for (const fs::path& dir : scanDirs) {
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) continue;
        if (recursive) {
            for (const auto& entry : fs::recursive_directory_iterator(
                     dir, fs::directory_options::skip_permission_denied, ec)) {
                if (entry.is_regular_file(ec)) visitFile(entry.path());
            }
        } else {
            for (const auto& entry : fs::directory_iterator(
                     dir, fs::directory_options::skip_permission_denied, ec)) {
                if (entry.is_regular_file(ec)) visitFile(entry.path());
            }
        }
    }

    auto hasAny = [](const std::string& hay, std::initializer_list<const char*> needles) {
        for (const char* n : needles) {
            if (hay.find(n) != std::string::npos) return true;
        }
        return false;
    };

    std::vector<std::string> unclassified;
    for (const std::string& img : images) {
        const std::string stemLower = ToLower(PathFromUtf8(img).stem().string());
        if (hasAny(stemLower, {"normal", "norm", "nrm", "bump"})) {
            if (info.normalPath.empty()) info.normalPath = img;
        } else if (hasAny(stemLower, {"_orm", "_ordp", "_arm"})) {
            const fs::path texOutDir = PathFromUtf8(img).parent_path();
            if (info.aoPath.empty()) {
                info.aoPath = UnpackChannelToGrayPng(img, 0, texOutDir / PathFromUtf8(SanitizeStem(PathFromUtf8(img).stem().string()) + "_ao.png"));
            }
            if (info.roughnessPath.empty()) {
                info.roughnessPath = UnpackChannelToGrayPng(img, 1, texOutDir / PathFromUtf8(SanitizeStem(PathFromUtf8(img).stem().string()) + "_rough.png"));
            }
        } else if (hasAny(stemLower, {"roughness", "rough", "rgh", "metallicroughness"})) {
            if (info.roughnessPath.empty()) info.roughnessPath = img;
        } else if (hasAny(stemLower, {"ambientocclusion", "occlusion", "_ao"})) {
            if (info.aoPath.empty()) info.aoPath = img;
        } else if (hasAny(stemLower, {"albedo", "basecolor", "base_color", "diffuse", "diff", "_color", "_col", "_bc"})) {
            if (info.albedoPath.empty()) info.albedoPath = img;
        } else if (!hasAny(stemLower, {"metal", "height", "disp", "mask", "spec", "emiss", "glow", "opacity", "alpha"})) {
            unclassified.push_back(img);
        }
    }

    if (fromArchive && info.albedoPath.empty() && unclassified.size() == 1) {
        info.albedoPath = unclassified[0];
    }
}

int ModelPriority(const std::string& extLower) {
    if (extLower == ".glb")    return 0;
    if (extLower == ".gltf")   return 1;
    if (extLower == ".fbx")    return 2;
    if (extLower == ".usdz" || extLower == ".usd" || extLower == ".usdc" || extLower == ".usda") return 3;
    if (extLower == ".obj")    return 4;
    if (extLower == ".uasset") return 5;
    if (extLower == ".abc")    return 6;
    if (extLower == ".drc")    return 7;
    return 99;
}

} // namespace

bool ModelImporter::IsModelExtension(const std::string& extLower) {
    const std::string e = NormalizeExt(extLower);
    return e == ".obj" || e == ".gltf" || e == ".glb" || e == ".fbx" ||
           e == ".usd" || e == ".usda" || e == ".usdc" || e == ".usdz" ||
           e == ".uasset" || e == ".abc" || e == ".drc";
}

bool ModelImporter::IsArchiveExtension(const std::string& extLower) {
    return NormalizeExt(extLower) == ".zip";
}

bool ModelImporter::IsImageExtension(const std::string& extLower) {
    const std::string e = NormalizeExt(extLower);
    return e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" ||
           e == ".tga" || e == ".webp" || e == ".gif" || e == ".tif" || e == ".tiff";
}

bool ModelImporter::PrepareModelImport(
    const std::string& inputPath,
    const std::string& projectDir,
    ImportedModelInfo& outInfo,
    std::string& outError) {
    outInfo = ImportedModelInfo{};
    std::error_code ec;
    const fs::path inPath = PathFromUtf8(inputPath);
    if (!fs::exists(inPath, ec) || fs::is_directory(inPath, ec)) {
        outError = "Input file does not exist: " + inputPath;
        return false;
    }

    const std::string ext = NormalizeExt(inPath.extension().string());
    const bool fromArchive = IsArchiveExtension(ext);
    if (!fromArchive && !IsModelExtension(ext)) {
        outError = "Unsupported 3D model or archive format: " + ext;
        return false;
    }

    fs::path searchRootDir;
    if (fromArchive) {
        const std::string safeStem = SanitizeStem(inPath.stem().string());
        const fs::path targetDir = !projectDir.empty()
            ? (PathFromUtf8(projectDir) / "Assets" / "Imported" / PathFromUtf8(safeStem))
            : (fs::temp_directory_path(ec) / "PiEngine_Imported" / PathFromUtf8(safeStem));

        std::vector<std::string> extracted;
        if (!ZipArchive::ExtractToDirectory(inputPath, PathToUtf8(targetDir), extracted, outError)) {
            return false;
        }
        outInfo.extractedDir = PathToUtf8(targetDir);
        outInfo.extractedFileCount = extracted.size();
        searchRootDir = targetDir;

        struct Candidate {
            std::string path;
            int priority = 99;
            uint64_t size = 0;
        };
        std::vector<Candidate> cands;
        for (const std::string& f : extracted) {
            const fs::path fp = PathFromUtf8(f);
            const std::string fe = NormalizeExt(fp.extension().string());
            if (!IsModelExtension(fe)) continue;
            int prio = ModelPriority(fe);
            if (fe == ".uasset") {
                UassetPackageInfo uinfo;
                std::string uerr;
                if (UnrealAssetLoader::InspectUasset(f, uinfo, uerr)) {
                    if (uinfo.assetClass == "Texture2D" || uinfo.assetClass == "Material" || uinfo.assetClass == "MaterialInstanceConstant") {
                        continue; // companion texture/material, not a mesh candidate
                    }
                    if (uinfo.assetClass == "StaticMesh") {
                        prio = 5;
                    }
                }
            }
            const uint64_t sz = static_cast<uint64_t>(fs::file_size(fp, ec));
            cands.push_back({f, prio, sz});
        }

        if (cands.empty()) {
            outError = "ZIP archive contains no supported 3D model (.gltf, .glb, .fbx, .obj, .uasset, .usd, .abc, .drc): " + inputPath;
            return false;
        }

        std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
            if (a.priority != b.priority) return a.priority < b.priority;
            return a.size > b.size;
        });

        outInfo.allModelPaths.reserve(cands.size());
        for (const auto& c : cands) {
            outInfo.allModelPaths.push_back(c.path);
        }
        outInfo.modelPath = cands[0].path;
        outInfo.displayName = safeStem;
    } else {
        outInfo.modelPath = PathToUtf8(fs::weakly_canonical(inPath, ec));
        outInfo.allModelPaths.push_back(outInfo.modelPath);
        outInfo.displayName = inPath.stem().string();
        searchRootDir = inPath.parent_path();
    }

    const fs::path modelPathObj = PathFromUtf8(outInfo.modelPath);
    const std::string modelExt = NormalizeExt(modelPathObj.extension().string());

    // Format-specific material & texture discovery (including embedded GLB/FBX/UASSET & Fab JSON manifests)
    if (modelExt == ".gltf" || modelExt == ".glb") {
        DiscoverGltfTextures(modelPathObj, searchRootDir, fromArchive, outInfo);
    } else if (modelExt == ".fbx") {
        DiscoverFbxTextures(modelPathObj, searchRootDir, fromArchive, outInfo);
    } else if (modelExt == ".obj") {
        DiscoverObjTextures(modelPathObj, searchRootDir, fromArchive, outInfo);
    } else if (modelExt == ".uasset") {
        DiscoverUassetCompanionTextures(modelPathObj, searchRootDir, fromArchive, outInfo);
    }

    if (fromArchive && (outInfo.albedoPath.empty() || outInfo.normalPath.empty() ||
                        outInfo.roughnessPath.empty() || outInfo.aoPath.empty())) {
        DiscoverFabJsonManifest(searchRootDir, outInfo);
    }

    // Fallback keyword scan inside extracted archive root OR model's local textures/ subfolder
    if (outInfo.albedoPath.empty() || outInfo.normalPath.empty() ||
        outInfo.roughnessPath.empty() || outInfo.aoPath.empty()) {
        if (fromArchive) {
            FallbackKeywordTextureScan({searchRootDir}, true, true, outInfo);
        } else {
            const fs::path mDir = modelPathObj.parent_path();
            FallbackKeywordTextureScan({mDir / "textures", mDir / "Textures"}, false, false, outInfo);
        }
    }

    if (!outInfo.albedoPath.empty() && !outInfo.hasMaterialValues) {
        outInfo.baseColor = {1.0f, 1.0f, 1.0f};
    }

    return true;
}

} // namespace Pi
