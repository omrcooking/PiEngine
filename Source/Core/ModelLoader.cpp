#include "Core/ModelLoader.hpp"
#include "Core/Logger.hpp"
#include "Core/MeshCompressor.hpp"
#include "Core/MeshToolkit.hpp"
#include "Core/PakVfs.hpp"
#include "Core/UnrealAssetLoader.hpp"
#include "Core/UsdLoader.hpp"

#include <DirectXMath.h>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "ufbx.h"
#include <Alembic/AbcCoreFactory/IFactory.h>
#include <Alembic/AbcGeom/IPolyMesh.h>
#include <Alembic/AbcGeom/IXform.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <variant>
#include <vector>

namespace Pi {

namespace {

std::mutex gCacheMutex;
std::unordered_map<std::string, std::shared_ptr<const MeshData>> gMeshCache;

std::string ToLowerExt(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

void SplitMaterialFilterSuffix(const std::string& rawPath, std::string& outBasePath, int& outMatFilter) {
    outBasePath = rawPath;
    outMatFilter = -1;
    const size_t hashPos = rawPath.rfind("#mat=");
    if (hashPos != std::string::npos && hashPos + 5 < rawPath.size()) {
        const std::string numStr = rawPath.substr(hashPos + 5);
        bool allDigits = !numStr.empty();
        for (char c : numStr) {
            if (c < '0' || c > '9') { allDigits = false; break; }
        }
        if (allDigits) {
            outBasePath = rawPath.substr(0, hashPos);
            outMatFilter = std::atoi(numStr.c_str());
        }
    }
}

void ComputeBoundsAndNormals(MeshData& mesh, bool computeNormals) {
    if (mesh.vertices.empty()) {
        mesh.boundsMin = {0.0f, 0.0f, 0.0f};
        mesh.boundsMax = {0.0f, 0.0f, 0.0f};
        return;
    }

    if (computeNormals) {
        for (auto& v : mesh.vertices) {
            v.normal = {0.0f, 0.0f, 0.0f};
        }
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
        for (auto& v : mesh.vertices) {
            const float len = std::sqrt(
                v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2]);
            if (len > 1e-8f) {
                v.normal[0] /= len; v.normal[1] /= len; v.normal[2] /= len;
            } else {
                v.normal = {0.0f, 1.0f, 0.0f};
            }
        }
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

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

bool ReadBinaryFile(const std::string& path, std::vector<uint8_t>& outBytes, std::string& outError) {
    return PakVfs::ReadFileOrDisk(path, outBytes, outError);
}

std::array<float, 3> Normalize3(const std::array<float, 3>& v) {
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len <= 1e-8f) return {0.0f, 1.0f, 0.0f};
    return {v[0] / len, v[1] / len, v[2] / len};
}

// ==============================================================================
// Self-contained JSON parser + Base64 decoder (for native .gltf / .glb loader)
// ==============================================================================
struct JsonValue {
    using Object = std::map<std::string, JsonValue>;
    using Array = std::vector<JsonValue>;
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

    Storage data = nullptr;

    bool IsNull() const { return std::holds_alternative<std::nullptr_t>(data); }
    bool IsBool() const { return std::holds_alternative<bool>(data); }
    bool IsNumber() const { return std::holds_alternative<double>(data); }
    bool IsString() const { return std::holds_alternative<std::string>(data); }
    bool IsArray() const { return std::holds_alternative<Array>(data); }
    bool IsObject() const { return std::holds_alternative<Object>(data); }

    double AsNumber(double def = 0.0) const { return IsNumber() ? std::get<double>(data) : def; }
    int AsInt(int def = 0) const { return IsNumber() ? static_cast<int>(std::llround(std::get<double>(data))) : def; }
    size_t AsSize(size_t def = 0) const {
        return (IsNumber() && std::get<double>(data) >= 0.0) ? static_cast<size_t>(std::get<double>(data)) : def;
    }
    const std::string& AsString() const {
        static const std::string kEmpty;
        return IsString() ? std::get<std::string>(data) : kEmpty;
    }
    const Array* AsArray() const { return IsArray() ? &std::get<Array>(data) : nullptr; }
    const Object* AsObject() const { return IsObject() ? &std::get<Object>(data) : nullptr; }

    const JsonValue* Get(const std::string& key) const {
        const auto* obj = AsObject();
        if (!obj) return nullptr;
        const auto it = obj->find(key);
        return it != obj->end() ? &it->second : nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : src_(text) {}

    bool Parse(JsonValue& out, std::string& outError) {
        SkipWs();
        if (!ParseValue(out)) {
            outError = error_.empty() ? "Invalid JSON syntax." : error_;
            return false;
        }
        return true;
    }

private:
    void SkipWs() {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Match(char expected) {
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    int depth_ = 0;
    bool ParseValue(JsonValue& out) {
        if (depth_ >= 128) {
            error_ = "JSON nesting depth limit exceeded.";
            return false;
        }
        SkipWs();
        if (pos_ >= src_.size()) {
            error_ = "Unexpected end of JSON input.";
            return false;
        }
        struct DepthGuard { int& d; DepthGuard(int& v) : d(v) { ++d; } ~DepthGuard() { --d; } } dg(depth_);
        const char c = src_[pos_];
        if (c == '{') return ParseObject(out);
        if (c == '[') return ParseArray(out);
        if (c == '"') {
            std::string s;
            if (!ParseString(s)) return false;
            out.data = std::move(s);
            return true;
        }
        if (c == 't' && src_.compare(pos_, 4, "true") == 0) { pos_ += 4; out.data = true; return true; }
        if (c == 'f' && src_.compare(pos_, 5, "false") == 0) { pos_ += 5; out.data = false; return true; }
        if (c == 'n' && src_.compare(pos_, 4, "null") == 0) { pos_ += 4; out.data = nullptr; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return ParseNumber(out);

        error_ = std::string("Unexpected character in JSON: '") + c + "'";
        return false;
    }

    bool ParseObject(JsonValue& out) {
        if (!Match('{')) return false;
        JsonValue::Object obj;
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            out.data = std::move(obj);
            return true;
        }
        while (pos_ < src_.size()) {
            std::string key;
            SkipWs();
            if (!ParseString(key)) return false;
            if (!Match(':')) {
                error_ = "Expected ':' after JSON object key.";
                return false;
            }
            JsonValue val;
            if (!ParseValue(val)) return false;
            obj.emplace(std::move(key), std::move(val));
            SkipWs();
            if (Match(',')) continue;
            if (Match('}')) {
                out.data = std::move(obj);
                return true;
            }
            error_ = "Expected ',' or '}' in JSON object.";
            return false;
        }
        error_ = "Unterminated JSON object.";
        return false;
    }

    bool ParseArray(JsonValue& out) {
        if (!Match('[')) return false;
        JsonValue::Array arr;
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            out.data = std::move(arr);
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue val;
            if (!ParseValue(val)) return false;
            arr.push_back(std::move(val));
            SkipWs();
            if (Match(',')) continue;
            if (Match(']')) {
                out.data = std::move(arr);
                return true;
            }
            error_ = "Expected ',' or ']' in JSON array.";
            return false;
        }
        error_ = "Unterminated JSON array.";
        return false;
    }

    bool ParseString(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            error_ = "Expected JSON string.";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                const char esc = src_[pos_++];
                switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u':
                    if (pos_ + 4 > src_.size()) return false;
                    {
                        const unsigned int cp = static_cast<unsigned int>(
                            std::strtoul(src_.substr(pos_, 4).c_str(), nullptr, 16));
                        pos_ += 4;
                        if (cp < 0x80) {
                            out.push_back(static_cast<char>(cp));
                        } else {
                            out.push_back('?');
                        }
                    }
                    break;
                default:
                    out.push_back(esc);
                    break;
                }
            } else {
                out.push_back(c);
            }
        }
        error_ = "Unterminated JSON string.";
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        const char* start = src_.c_str() + pos_;
        char* end = nullptr;
        const double val = std::strtod(start, &end);
        if (end == start) {
            error_ = "Invalid JSON number.";
            return false;
        }
        pos_ = static_cast<size_t>(end - src_.c_str());
        out.data = val;
        return true;
    }

    const std::string& src_;
    size_t pos_ = 0;
    std::string error_;
};

std::vector<uint8_t> DecodeBase64(const std::string& encoded) {
    static const auto lut = []() {
        std::array<int, 256> t;
        t.fill(-1);
        for (int i = 0; i < 26; ++i) { t['A' + i] = i; t['a' + i] = i + 26; }
        for (int i = 0; i < 10; ++i) { t['0' + i] = i + 52; }
        t['+'] = 62;
        t['/'] = 63;
        return t;
    }();

    std::vector<uint8_t> out;
    out.reserve((encoded.size() * 3) / 4);
    int val = 0;
    int valb = -8;
    for (unsigned char c : encoded) {
        if (c == '=') break;
        const int d = lut[c];
        if (d == -1) continue;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

bool ParseGltfDocument(
    const std::string& jsonText,
    const std::vector<uint8_t>& glbBinChunk,
    const std::filesystem::path& baseDir,
    MeshData& outMesh,
    std::string& outError,
    int materialFilter = -1) {
    outMesh = MeshData{};

    JsonValue root;
    JsonParser parser(jsonText);
    if (!parser.Parse(root, outError)) {
        return false;
    }

    // Load all buffers (GLB BIN chunk, base64 data URI, or external .bin file).
    std::vector<std::vector<uint8_t>> buffers;
    if (const auto* bufArr = root.Get("buffers") ? root.Get("buffers")->AsArray() : nullptr) {
        buffers.reserve(bufArr->size());
        for (size_t i = 0; i < bufArr->size(); ++i) {
            const JsonValue& bObj = (*bufArr)[i];
            const JsonValue* uriNode = bObj.Get("uri");
            if (!uriNode || uriNode->AsString().empty()) {
                if (i == 0 && !glbBinChunk.empty()) {
                    buffers.push_back(glbBinChunk);
                } else {
                    buffers.emplace_back();
                }
            } else {
                const std::string& uri = uriNode->AsString();
                if (uri.rfind("data:", 0) == 0) {
                    const size_t comma = uri.find(',');
                    if (comma == std::string::npos) {
                        outError = "Malformed data URI in glTF buffer.";
                        return false;
                    }
                    buffers.push_back(DecodeBase64(uri.substr(comma + 1)));
                } else {
                    std::vector<uint8_t> binBytes;
                    std::string err;
                    if (!ReadBinaryFile((baseDir / PathFromUtf8(uri)).string(), binBytes, err)) {
                        outError = "Failed to load glTF external buffer: " + err;
                        return false;
                    }
                    buffers.push_back(std::move(binBytes));
                }
            }
        }
    } else if (!glbBinChunk.empty()) {
        buffers.push_back(glbBinChunk);
    }

    const auto* bufferViews = root.Get("bufferViews") ? root.Get("bufferViews")->AsArray() : nullptr;
    const auto* accessors = root.Get("accessors") ? root.Get("accessors")->AsArray() : nullptr;
    const auto* meshes = root.Get("meshes") ? root.Get("meshes")->AsArray() : nullptr;
    if (!meshes || meshes->empty()) {
        outError = "glTF/GLB document contains no meshes.";
        return false;
    }

    auto getBufferViewSlice = [&](size_t viewIdx, const uint8_t*& outPtr, size_t& outLen, size_t& outStride) -> bool {
        if (!bufferViews || viewIdx >= bufferViews->size()) return false;
        const JsonValue& bv = (*bufferViews)[viewIdx];
        const size_t bufIdx = bv.Get("buffer") ? bv.Get("buffer")->AsSize() : 0;
        if (bufIdx >= buffers.size()) return false;
        const size_t offset = bv.Get("byteOffset") ? bv.Get("byteOffset")->AsSize() : 0;
        const size_t len = bv.Get("byteLength") ? bv.Get("byteLength")->AsSize() : 0;
        outStride = bv.Get("byteStride") ? bv.Get("byteStride")->AsSize() : 0;
        if (offset > buffers[bufIdx].size() || len > buffers[bufIdx].size() - offset) return false;
        outPtr = buffers[bufIdx].data() + offset;
        outLen = len;
        return true;
    };

    auto readFloatAccessor = [&](size_t accIdx, int numComp, std::vector<float>& outFloats) -> bool {
        if (!accessors || accIdx >= accessors->size()) return false;
        const JsonValue& acc = (*accessors)[accIdx];
        const size_t count = acc.Get("count") ? acc.Get("count")->AsSize() : 0;
        const int compType = acc.Get("componentType") ? acc.Get("componentType")->AsInt() : 0;
        const bool normalized = acc.Get("normalized") && acc.Get("normalized")->IsBool() && std::get<bool>(acc.Get("normalized")->data);
        if (!acc.Get("bufferView")) return false;
        const size_t bvIdx = acc.Get("bufferView")->AsSize();
        const size_t accOffset = acc.Get("byteOffset") ? acc.Get("byteOffset")->AsSize() : 0;

        const uint8_t* ptr = nullptr;
        size_t len = 0;
        size_t stride = 0;
        if (!getBufferViewSlice(bvIdx, ptr, len, stride)) return false;

        size_t compBytes = 0;
        if (compType == 5126 /* FLOAT */) compBytes = 4;
        else if (compType == 5120 /* BYTE */ || compType == 5121 /* UNSIGNED_BYTE */) compBytes = 1;
        else if (compType == 5122 /* SHORT */ || compType == 5123 /* UNSIGNED_SHORT */) compBytes = 2;
        else return false;

        const size_t elemBytes = static_cast<size_t>(numComp) * compBytes;
        if (stride == 0) stride = elemBytes;
        if (accOffset > len) return false;
        if (count > 0) {
            const size_t avail = len - accOffset;
            if (elemBytes > avail || (stride > 0 && (count - 1) > (avail - elemBytes) / stride)) return false;
        }

        outFloats.resize(count * static_cast<size_t>(numComp));
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* row = ptr + accOffset + i * stride;
            if (compType == 5126) {
                std::memcpy(outFloats.data() + i * static_cast<size_t>(numComp), row, elemBytes);
            } else {
                for (int c = 0; c < numComp; ++c) {
                    const uint8_t* cp = row + static_cast<size_t>(c) * compBytes;
                    float val = 0.0f;
                    if (compType == 5121 /* UBYTE */) {
                        val = normalized ? (static_cast<float>(*cp) / 255.0f) : static_cast<float>(*cp);
                    } else if (compType == 5120 /* BYTE */) {
                        const int8_t sv = *reinterpret_cast<const int8_t*>(cp);
                        val = normalized ? std::max(-1.0f, static_cast<float>(sv) / 127.0f) : static_cast<float>(sv);
                    } else if (compType == 5123 /* USHORT */) {
                        uint16_t uv = 0; std::memcpy(&uv, cp, 2);
                        val = normalized ? (static_cast<float>(uv) / 65535.0f) : static_cast<float>(uv);
                    } else if (compType == 5122 /* SHORT */) {
                        int16_t sv = 0; std::memcpy(&sv, cp, 2);
                        val = normalized ? std::max(-1.0f, static_cast<float>(sv) / 32767.0f) : static_cast<float>(sv);
                    }
                    outFloats[i * static_cast<size_t>(numComp) + static_cast<size_t>(c)] = val;
                }
            }
        }
        return true;
    };

    auto readIndexAccessor = [&](size_t accIdx, std::vector<uint32_t>& outIndices) -> bool {
        if (!accessors || accIdx >= accessors->size()) return false;
        const JsonValue& acc = (*accessors)[accIdx];
        const size_t count = acc.Get("count") ? acc.Get("count")->AsSize() : 0;
        const int compType = acc.Get("componentType") ? acc.Get("componentType")->AsInt() : 0;
        if (!acc.Get("bufferView")) return false;
        const size_t bvIdx = acc.Get("bufferView")->AsSize();
        const size_t accOffset = acc.Get("byteOffset") ? acc.Get("byteOffset")->AsSize() : 0;

        const uint8_t* ptr = nullptr;
        size_t len = 0;
        size_t stride = 0;
        if (!getBufferViewSlice(bvIdx, ptr, len, stride)) return false;

        size_t compSize = 0;
        if (compType == 5121 /* UNSIGNED_BYTE */) compSize = 1;
        else if (compType == 5123 /* UNSIGNED_SHORT */) compSize = 2;
        else if (compType == 5125 /* UNSIGNED_INT */) compSize = 4;
        else return false;
        if (stride == 0) stride = compSize;
        if (accOffset > len) return false;
        if (count > 0) {
            const size_t avail = len - accOffset;
            if (compSize > avail || (stride > 0 && (count - 1) > (avail - compSize) / stride)) return false;
        }

        outIndices.resize(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* p = ptr + accOffset + i * stride;
            if (compType == 5121) outIndices[i] = *p;
            else if (compType == 5123) {
                uint16_t v = 0; std::memcpy(&v, p, 2); outIndices[i] = v;
            } else {
                uint32_t v = 0; std::memcpy(&v, p, 4); outIndices[i] = v;
            }
        }
        return true;
    };

    bool anyMissingNormals = false;

    auto appendMesh = [&](size_t meshIdx, const DirectX::XMMATRIX& world) {
        if (meshIdx >= meshes->size()) return;
        const JsonValue& meshObj = (*meshes)[meshIdx];
        const auto* prims = meshObj.Get("primitives") ? meshObj.Get("primitives")->AsArray() : nullptr;
        if (!prims) return;

        DirectX::XMVECTOR det{};
        const auto invWorld = DirectX::XMMatrixInverse(&det, world);
        const auto normalMat = (std::fabs(DirectX::XMVectorGetX(det)) > 1e-8f)
            ? DirectX::XMMatrixTranspose(invWorld)
            : DirectX::XMMatrixIdentity();

        for (const JsonValue& prim : *prims) {
            const int mode = prim.Get("mode") ? prim.Get("mode")->AsInt(4) : 4;
            if (mode != 4 /* TRIANGLES */) continue;
            if (materialFilter >= 0) {
                const int primMat = prim.Get("material") ? prim.Get("material")->AsInt(-1) : -1;
                if (primMat != materialFilter) continue;
            }

            MeshData part;
            bool loadedFromDraco = false;

            // Check KHR_draco_mesh_compression extension first.
            if (const JsonValue* exts = prim.Get("extensions")) {
                if (const JsonValue* dracoExt = exts->Get("KHR_draco_mesh_compression")) {
                    if (const JsonValue* bvNode = dracoExt->Get("bufferView")) {
                        const uint8_t* ptr = nullptr;
                        size_t len = 0;
                        size_t stride = 0;
                        if (getBufferViewSlice(bvNode->AsSize(), ptr, len, stride)) {
                            std::string dErr;
                            if (MeshCompressor::DecompressMesh(ptr, len, part, dErr)) {
                                loadedFromDraco = true;
                            } else {
                                Logger::Instance().Warn("glTF Draco extension decode failed: " + dErr);
                            }
                        }
                    }
                }
            }

            if (!loadedFromDraco) {
                const JsonValue* attrs = prim.Get("attributes");
                if (!attrs || !attrs->Get("POSITION")) continue;

                std::vector<float> pos, norm, uv;
                if (!readFloatAccessor(attrs->Get("POSITION")->AsSize(), 3, pos)) continue;
                const bool hasNorm = attrs->Get("NORMAL") && readFloatAccessor(attrs->Get("NORMAL")->AsSize(), 3, norm);
                const bool hasUv = attrs->Get("TEXCOORD_0") && readFloatAccessor(attrs->Get("TEXCOORD_0")->AsSize(), 2, uv);
                if (!hasNorm) anyMissingNormals = true;

                const size_t vCount = pos.size() / 3;
                part.vertices.resize(vCount);
                for (size_t i = 0; i < vCount; ++i) {
                    MeshVertex v{};
                    v.position = {pos[i * 3 + 0], pos[i * 3 + 1], pos[i * 3 + 2]};
                    if (hasNorm && (i * 3 + 2) < norm.size()) {
                        v.normal = {norm[i * 3 + 0], norm[i * 3 + 1], norm[i * 3 + 2]};
                    } else {
                        v.normal = {0.0f, 1.0f, 0.0f};
                    }
                    if (hasUv && (i * 2 + 1) < uv.size()) {
                        v.uv = {uv[i * 2 + 0], uv[i * 2 + 1]};
                    }
                    part.vertices[i] = v;
                }

                if (const JsonValue* idxNode = prim.Get("indices")) {
                    readIndexAccessor(idxNode->AsSize(), part.indices);
                } else {
                    part.indices.resize(vCount);
                    for (size_t i = 0; i < vCount; ++i) part.indices[i] = static_cast<uint32_t>(i);
                }
            }

            const uint32_t baseVert = static_cast<uint32_t>(outMesh.vertices.size());
            outMesh.vertices.reserve(outMesh.vertices.size() + part.vertices.size());
            for (const MeshVertex& pv : part.vertices) {
                const auto p = DirectX::XMVector3TransformCoord(
                    DirectX::XMVectorSet(pv.position[0], pv.position[1], pv.position[2], 1.0f), world);
                const auto n = DirectX::XMVector3TransformNormal(
                    DirectX::XMVectorSet(pv.normal[0], pv.normal[1], pv.normal[2], 0.0f), normalMat);
                DirectX::XMFLOAT3 pf{}, nf{};
                DirectX::XMStoreFloat3(&pf, p);
                DirectX::XMStoreFloat3(&nf, n);
                // Convert glTF right-handed (+Z out) -> Pi Engine left-handed (+Z in)
                MeshVertex outV{};
                outV.position = {pf.x, pf.y, -pf.z};
                outV.normal = Normalize3({nf.x, nf.y, -nf.z});
                outV.uv = pv.uv;
                outMesh.vertices.push_back(outV);
            }

            // Flip triangle winding to match Z negation, bounds-checking indices.
            const size_t partVertCount = part.vertices.size();
            outMesh.indices.reserve(outMesh.indices.size() + part.indices.size());
            for (size_t i = 0; i + 2 < part.indices.size(); i += 3) {
                const uint32_t i0 = part.indices[i + 0];
                const uint32_t i1 = part.indices[i + 1];
                const uint32_t i2 = part.indices[i + 2];
                if (i0 >= partVertCount || i1 >= partVertCount || i2 >= partVertCount) continue;
                outMesh.indices.push_back(baseVert + i0);
                outMesh.indices.push_back(baseVert + i2);
                outMesh.indices.push_back(baseVert + i1);
            }
        }
    };

    const auto* nodes = root.Get("nodes") ? root.Get("nodes")->AsArray() : nullptr;
    if (nodes && !nodes->empty()) {
        std::vector<uint8_t> nodeVisiting(nodes->size(), 0u);
        std::function<void(size_t, const DirectX::XMMATRIX&, int)> visitNode =
            [&](size_t nodeIdx, const DirectX::XMMATRIX& parentWorld, int depth) {
                if (nodeIdx >= nodes->size() || depth > 64 || nodeVisiting[nodeIdx]) return;
                nodeVisiting[nodeIdx] = 1u;
                const JsonValue& node = (*nodes)[nodeIdx];
                DirectX::XMMATRIX local = DirectX::XMMatrixIdentity();

                if (const auto* mat = node.Get("matrix") ? node.Get("matrix")->AsArray() : nullptr; mat && mat->size() == 16) {
                    // glTF stores matrices column-major; DirectXMath uses row-major rows -> load transposed!
                    local = DirectX::XMMatrixSet(
                        static_cast<float>((*mat)[0].AsNumber()), static_cast<float>((*mat)[1].AsNumber()),
                        static_cast<float>((*mat)[2].AsNumber()), static_cast<float>((*mat)[3].AsNumber()),
                        static_cast<float>((*mat)[4].AsNumber()), static_cast<float>((*mat)[5].AsNumber()),
                        static_cast<float>((*mat)[6].AsNumber()), static_cast<float>((*mat)[7].AsNumber()),
                        static_cast<float>((*mat)[8].AsNumber()), static_cast<float>((*mat)[9].AsNumber()),
                        static_cast<float>((*mat)[10].AsNumber()), static_cast<float>((*mat)[11].AsNumber()),
                        static_cast<float>((*mat)[12].AsNumber()), static_cast<float>((*mat)[13].AsNumber()),
                        static_cast<float>((*mat)[14].AsNumber()), static_cast<float>((*mat)[15].AsNumber()));
                } else {
                    DirectX::XMMATRIX S = DirectX::XMMatrixIdentity();
                    DirectX::XMMATRIX R = DirectX::XMMatrixIdentity();
                    DirectX::XMMATRIX T = DirectX::XMMatrixIdentity();
                    if (const auto* sc = node.Get("scale") ? node.Get("scale")->AsArray() : nullptr; sc && sc->size() == 3) {
                        S = DirectX::XMMatrixScaling(
                            static_cast<float>((*sc)[0].AsNumber(1.0)),
                            static_cast<float>((*sc)[1].AsNumber(1.0)),
                            static_cast<float>((*sc)[2].AsNumber(1.0)));
                    }
                    if (const auto* rt = node.Get("rotation") ? node.Get("rotation")->AsArray() : nullptr; rt && rt->size() == 4) {
                        const auto q = DirectX::XMVectorSet(
                            static_cast<float>((*rt)[0].AsNumber()),
                            static_cast<float>((*rt)[1].AsNumber()),
                            static_cast<float>((*rt)[2].AsNumber()),
                            static_cast<float>((*rt)[3].AsNumber(1.0)));
                        R = DirectX::XMMatrixRotationQuaternion(q);
                    }
                    if (const auto* tr = node.Get("translation") ? node.Get("translation")->AsArray() : nullptr; tr && tr->size() == 3) {
                        T = DirectX::XMMatrixTranslation(
                            static_cast<float>((*tr)[0].AsNumber()),
                            static_cast<float>((*tr)[1].AsNumber()),
                            static_cast<float>((*tr)[2].AsNumber()));
                    }
                    local = S * R * T;
                }

                const DirectX::XMMATRIX world = local * parentWorld;
                if (const JsonValue* mNode = node.Get("mesh")) {
                    appendMesh(mNode->AsSize(), world);
                }
                if (const auto* children = node.Get("children") ? node.Get("children")->AsArray() : nullptr) {
                    for (const JsonValue& c : *children) {
                        visitNode(c.AsSize(), world, depth + 1);
                    }
                }
                nodeVisiting[nodeIdx] = 0u;
            };

        const auto* scenes = root.Get("scenes") ? root.Get("scenes")->AsArray() : nullptr;
        const size_t sceneIdx = root.Get("scene") ? root.Get("scene")->AsSize(0) : 0;
        if (scenes && sceneIdx < scenes->size()) {
            if (const auto* rootNodes = (*scenes)[sceneIdx].Get("nodes") ? (*scenes)[sceneIdx].Get("nodes")->AsArray() : nullptr) {
                for (const JsonValue& rn : *rootNodes) {
                    visitNode(rn.AsSize(), DirectX::XMMatrixIdentity(), 0);
                }
            }
        } else {
            for (size_t i = 0; i < meshes->size(); ++i) {
                appendMesh(i, DirectX::XMMatrixIdentity());
            }
        }
    } else {
        for (size_t i = 0; i < meshes->size(); ++i) {
            appendMesh(i, DirectX::XMMatrixIdentity());
        }
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) {
        outError = "No valid triangle geometry found in glTF/GLB.";
        return false;
    }
    ComputeBoundsAndNormals(outMesh, anyMissingNormals);
    return true;
}

// ==============================================================================
// Alembic recursive traversal (Ogawa + Imath)
// ==============================================================================
void TraverseAlembicObject(
    const Alembic::Abc::IObject& obj,
    const Imath::M44d& parentMatrix,
    MeshData& outMesh,
    bool& anyMissingNormals) {
    Imath::M44d world = parentMatrix;

    if (Alembic::AbcGeom::IXform::matches(obj.getMetaData())) {
        Alembic::AbcGeom::IXform xform(obj, Alembic::Abc::kWrapExisting);
        Alembic::AbcGeom::XformSample sample;
        if (xform.getSchema().getNumSamples() > 0) {
            xform.getSchema().get(sample);
            world = sample.getMatrix() * parentMatrix;
        }
    }

    if (Alembic::AbcGeom::IPolyMesh::matches(obj.getMetaData())) {
        Alembic::AbcGeom::IPolyMesh poly(obj, Alembic::Abc::kWrapExisting);
        const auto& schema = poly.getSchema();
        if (schema.getNumSamples() > 0) {
            Alembic::AbcGeom::IPolyMeshSchema::Sample sample;
            schema.get(sample);

            const auto positions = sample.getPositions();
            const auto faceCounts = sample.getFaceCounts();
            const auto faceIndices = sample.getFaceIndices();
            if (positions && faceCounts && faceIndices) {
                auto uvParam = schema.getUVsParam();
                Alembic::AbcGeom::IV2fGeomParam::Sample uvSample;
                const bool hasUv = uvParam.valid() && uvParam.getNumSamples() > 0;
                if (hasUv) {
                    uvSample = uvParam.getIndexedValue();
                }

                size_t cursor = 0;
                for (size_t f = 0; f < faceCounts->size(); ++f) {
                    const int count = (*faceCounts)[f];
                    if (count < 3 || cursor + static_cast<size_t>(count) > faceIndices->size()) {
                        cursor += static_cast<size_t>(std::max(0, count));
                        continue;
                    }

                    const uint32_t base = static_cast<uint32_t>(outMesh.vertices.size());
                    for (int k = 0; k < count; ++k) {
                        const int32_t pIdx = (*faceIndices)[cursor + static_cast<size_t>(k)];
                        if (pIdx < 0 || static_cast<size_t>(pIdx) >= positions->size()) continue;
                        const Imath::V3f pLocal = (*positions)[static_cast<size_t>(pIdx)];
                        Imath::V3d pWorld;
                        world.multVecMatrix(Imath::V3d(pLocal.x, pLocal.y, pLocal.z), pWorld);

                        MeshVertex v{};
                        // RH -> LH (negate Z)
                        v.position = {
                            static_cast<float>(pWorld.x),
                            static_cast<float>(pWorld.y),
                            static_cast<float>(-pWorld.z)
                        };
                        v.normal = {0.0f, 1.0f, 0.0f};
                        if (hasUv && uvSample.getVals() && uvSample.getVals()->size() > 0) {
                            const size_t uvLookup = (uvSample.getIndices() && uvSample.getIndices()->size() > 0)
                                ? static_cast<size_t>((*uvSample.getIndices())[std::min(cursor + static_cast<size_t>(k), uvSample.getIndices()->size() - 1)])
                                : std::min(static_cast<size_t>(pIdx), uvSample.getVals()->size() - 1);
                            if (uvLookup < uvSample.getVals()->size()) {
                                const auto uv = (*uvSample.getVals())[uvLookup];
                                v.uv = {uv.x, 1.0f - uv.y};
                            }
                        }
                        outMesh.vertices.push_back(v);
                    }
                    // Fan triangulate with flipped winding for RH -> LH
                    const uint32_t added = static_cast<uint32_t>(outMesh.vertices.size()) - base;
                    for (uint32_t k = 1; k + 1 < added; ++k) {
                        outMesh.indices.push_back(base + 0);
                        outMesh.indices.push_back(base + (k + 1));
                        outMesh.indices.push_back(base + static_cast<uint32_t>(k));
                    }
                    anyMissingNormals = true;
                    cursor += static_cast<size_t>(count);
                }
            }
        }
    }

    for (size_t i = 0; i < obj.getNumChildren(); ++i) {
        TraverseAlembicObject(obj.getChild(i), world, outMesh, anyMissingNormals);
    }
}

} // namespace

bool ModelLoader::LoadFromFile(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    std::string basePath;
    int matFilter = -1;
    SplitMaterialFilterSuffix(filePath, basePath, matFilter);
    const std::string ext = ToLowerExt(basePath);
    if (ext == ".obj")    return LoadObj(basePath, outMesh, outError);
    if (ext == ".gltf")   return LoadGltf(filePath, outMesh, outError);
    if (ext == ".glb")    return LoadGlb(filePath, outMesh, outError);
    if (ext == ".fbx")    return LoadFbx(basePath, outMesh, outError);
    if (ext == ".abc")    return LoadAlembic(basePath, outMesh, outError);
    if (ext == ".drc")    return MeshCompressor::LoadDracoFile(basePath, outMesh, outError);
    if (ext == ".uasset") return LoadUasset(basePath, outMesh, outError);
    if (ext == ".usd" || ext == ".usda" || ext == ".usdc" || ext == ".usdz") return LoadUsd(basePath, outMesh, outError);

    outError = "Unsupported model format '" + ext + "' (supported: .obj, .gltf, .glb, .fbx, .abc, .drc, .uasset, .usd/.usda/.usdc/.usdz).";
    return false;
}

std::shared_ptr<const MeshData> ModelLoader::LoadCached(const std::string& filePath, std::string& outError) {
    {
        std::lock_guard<std::mutex> lock(gCacheMutex);
        const auto it = gMeshCache.find(filePath);
        if (it != gMeshCache.end()) {
            return it->second;
        }
    }

    auto mesh = std::make_shared<MeshData>();
    if (!LoadFromFile(filePath, *mesh, outError)) {
        return nullptr;
    }

    // Automatically optimize vertex cache & overdraw via meshoptimizer on every loaded model.
    if (!mesh->vertices.empty() && mesh->indices.size() >= 3) {
        MeshOptStats optStats{};
        if (MeshToolkit::OptimizeMesh(*mesh, &optStats)) {
            std::vector<std::array<float, 4>> tangents;
            const bool tanOk = MeshToolkit::GenerateTangents(*mesh, tangents);
            Logger::Instance().Info(
                "[MeshOpt] Optimized " + filePath + " (" + std::to_string(optStats.optimizedVertices) + " verts, " +
                std::to_string(optStats.optimizedIndices / 3) + " tris, ACMR " +
                std::to_string(optStats.acmrBefore) + " -> " + std::to_string(optStats.acmrAfter) +
                (tanOk ? (", MikkTSpace=" + std::to_string(tangents.size()) + " tangents)") : ")"));
        }
    }

    {
        std::lock_guard<std::mutex> lock(gCacheMutex);
        gMeshCache[filePath] = mesh;
    }
    return mesh;
}

void ModelLoader::ClearCache() {
    std::lock_guard<std::mutex> lock(gCacheMutex);
    gMeshCache.clear();
}

// ==============================================================================
// 1. Native Wavefront .obj parser
// ==============================================================================
bool ModelLoader::LoadObj(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    outMesh = MeshData{};
    std::string objText;
    if (!PakVfs::ReadTextOrDisk(filePath, objText, outError)) {
        outError = "Failed to open OBJ file: " + filePath;
        return false;
    }

    const size_t textSize = objText.size();
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    std::vector<std::array<float, 2>> uvs;
    positions.reserve(std::max<size_t>(64, textSize / 96));
    normals.reserve(std::max<size_t>(64, textSize / 128));
    uvs.reserve(std::max<size_t>(64, textSize / 160));
    outMesh.vertices.reserve(std::max<size_t>(128, textSize / 48));
    outMesh.indices.reserve(std::max<size_t>(128, textSize / 32));
    bool missingNormals = false;

    auto resolveIndex = [](int rawIdx, size_t count) -> int {
        if (rawIdx > 0) return rawIdx - 1;
        if (rawIdx < 0) return static_cast<int>(count) + rawIdx;
        return -1;
    };

    auto skipHorizWs = [](const char*& p, const char* end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) ++p;
    };

    auto parseFloat = [&](const char*& p, const char* end) -> float {
        skipHorizWs(p, end);
        if (p >= end) return 0.0f;
        char* next = nullptr;
        const float val = std::strtof(p, &next);
        if (next == p) return 0.0f;
        p = next;
        return val;
    };

    auto parseInt = [](const char*& p, const char* end) -> int {
        int sign = 1;
        if (p < end && *p == '-') { sign = -1; ++p; }
        else if (p < end && *p == '+') { ++p; }
        int val = 0;
        while (p < end && static_cast<unsigned>(*p - '0') <= 9u) {
            val = val * 10 + (*p - '0');
            ++p;
        }
        return sign * val;
    };

    std::vector<uint32_t> faceVerts;
    faceVerts.reserve(8);

    const char* cur = objText.data();
    const char* const textEnd = cur + textSize;

    while (cur < textEnd) {
        const char* lineEnd = static_cast<const char*>(std::memchr(cur, '\n', static_cast<size_t>(textEnd - cur)));
        if (!lineEnd) lineEnd = textEnd;

        const char* p = cur;
        cur = (lineEnd < textEnd) ? (lineEnd + 1) : textEnd;

        skipHorizWs(p, lineEnd);
        if (p >= lineEnd || *p == '#') continue;

        const char c0 = p[0];
        if (c0 == 'v' && p + 1 < lineEnd) {
            const char c1 = p[1];
            if (c1 == ' ' || c1 == '\t') {
                p += 2;
                const float x = parseFloat(p, lineEnd);
                const float y = parseFloat(p, lineEnd);
                const float z = parseFloat(p, lineEnd);
                positions.push_back({x, y, -z}); // RH -> LH
            } else if (c1 == 'n' && p + 2 < lineEnd && (p[2] == ' ' || p[2] == '\t')) {
                p += 3;
                const float x = parseFloat(p, lineEnd);
                const float y = parseFloat(p, lineEnd);
                const float z = parseFloat(p, lineEnd);
                normals.push_back(Normalize3({x, y, -z}));
            } else if (c1 == 't' && p + 2 < lineEnd && (p[2] == ' ' || p[2] == '\t')) {
                p += 3;
                const float u = parseFloat(p, lineEnd);
                const float v = parseFloat(p, lineEnd);
                uvs.push_back({u, 1.0f - v});
            }
        } else if (c0 == 'f' && p + 1 < lineEnd && (p[1] == ' ' || p[1] == '\t')) {
            p += 2;
            faceVerts.clear();
            while (p < lineEnd) {
                skipHorizWs(p, lineEnd);
                if (p >= lineEnd || *p == '#') break;

                int vi = 0, vti = 0, vni = 0;
                vi = parseInt(p, lineEnd);
                if (p < lineEnd && *p == '/') {
                    ++p;
                    if (p < lineEnd && *p != '/' && *p != ' ' && *p != '\t' && *p != '\r') {
                        vti = parseInt(p, lineEnd);
                    }
                    if (p < lineEnd && *p == '/') {
                        ++p;
                        if (p < lineEnd && *p != ' ' && *p != '\t' && *p != '\r') {
                            vni = parseInt(p, lineEnd);
                        }
                    }
                }
                while (p < lineEnd && *p != ' ' && *p != '\t' && *p != '\r') ++p;

                const int pi = resolveIndex(vi, positions.size());
                if (pi < 0 || static_cast<size_t>(pi) >= positions.size()) continue;

                MeshVertex v{};
                v.position = positions[static_cast<size_t>(pi)];
                const int ti = resolveIndex(vti, uvs.size());
                if (ti >= 0 && static_cast<size_t>(ti) < uvs.size()) {
                    v.uv = uvs[static_cast<size_t>(ti)];
                }
                const int ni = resolveIndex(vni, normals.size());
                if (ni >= 0 && static_cast<size_t>(ni) < normals.size()) {
                    v.normal = normals[static_cast<size_t>(ni)];
                } else {
                    v.normal = {0.0f, 1.0f, 0.0f};
                    missingNormals = true;
                }

                const uint32_t outIdx = static_cast<uint32_t>(outMesh.vertices.size());
                outMesh.vertices.push_back(v);
                faceVerts.push_back(outIdx);
            }

            // Fan triangulate with flipped winding for RH -> LH.
            for (size_t i = 1; i + 1 < faceVerts.size(); ++i) {
                outMesh.indices.push_back(faceVerts[0]);
                outMesh.indices.push_back(faceVerts[i + 1]);
                outMesh.indices.push_back(faceVerts[i]);
            }
        }
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) {
        outError = "OBJ file contains no valid triangles: " + filePath;
        return false;
    }

    ComputeBoundsAndNormals(outMesh, missingNormals);
    return true;
}

// ==============================================================================
// 2. Native .gltf 2.0 loader
// ==============================================================================
bool ModelLoader::LoadGltf(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    std::string basePath;
    int matFilter = -1;
    SplitMaterialFilterSuffix(filePath, basePath, matFilter);
    std::vector<uint8_t> bytes;
    if (!ReadBinaryFile(basePath, bytes, outError)) {
        return false;
    }
    const std::string jsonText(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const std::filesystem::path baseDir = PathFromUtf8(basePath).parent_path();
    return ParseGltfDocument(jsonText, {}, baseDir, outMesh, outError, matFilter);
}

// ==============================================================================
// 3. Native .glb binary glTF 2.0 loader (with KHR_draco_mesh_compression support)
// ==============================================================================
bool ModelLoader::LoadGlb(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    std::string basePath;
    int matFilter = -1;
    SplitMaterialFilterSuffix(filePath, basePath, matFilter);
    std::vector<uint8_t> bytes;
    if (!ReadBinaryFile(basePath, bytes, outError)) {
        return false;
    }
    if (bytes.size() < 20) {
        outError = "GLB file header is truncated.";
        return false;
    }

    uint32_t magic = 0, version = 0, totalLen = 0;
    std::memcpy(&magic, bytes.data() + 0, 4);
    std::memcpy(&version, bytes.data() + 4, 4);
    std::memcpy(&totalLen, bytes.data() + 8, 4);

    if (magic != 0x46546C67u /* "glTF" */) {
        outError = "Invalid GLB magic signature.";
        return false;
    }
    if (version != 2u) {
        outError = "Unsupported GLB version: " + std::to_string(version);
        return false;
    }

    std::string jsonChunk;
    std::vector<uint8_t> binChunk;
    size_t offset = 12;
    const size_t limit = std::min<size_t>(bytes.size(), totalLen);

    while (offset + 8 <= limit) {
        uint32_t chunkLen = 0, chunkType = 0;
        std::memcpy(&chunkLen, bytes.data() + offset, 4);
        std::memcpy(&chunkType, bytes.data() + offset + 4, 4);
        offset += 8;
        if (offset + chunkLen > bytes.size()) {
            outError = "GLB chunk exceeds file boundary.";
            return false;
        }
        if (chunkType == 0x4E4F534Au /* "JSON" */) {
            jsonChunk.assign(reinterpret_cast<const char*>(bytes.data() + offset), chunkLen);
        } else if (chunkType == 0x004E4942u /* "BIN\0" */) {
            binChunk.assign(bytes.data() + offset, bytes.data() + offset + chunkLen);
        }
        offset += chunkLen;
    }

    if (jsonChunk.empty()) {
        outError = "GLB file contains no JSON chunk.";
        return false;
    }

    const std::filesystem::path baseDir = PathFromUtf8(basePath).parent_path();
    return ParseGltfDocument(jsonChunk, binChunk, baseDir, outMesh, outError, matFilter);
}

// ==============================================================================
// 4. FBX loader powered by ufbx v0.25.0
// ==============================================================================
bool ModelLoader::LoadFbx(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    outMesh = MeshData{};
    std::vector<uint8_t> fbxBytes;
    if (!PakVfs::ReadFileOrDisk(filePath, fbxBytes, outError)) {
        return false;
    }
    ufbx_load_opts opts{};
    opts.target_axes = ufbx_axes_left_handed_y_up;
    opts.target_unit_meters = 1.0f;

    ufbx_error error{};
    ufbx_scene* scene = ufbx_load_memory(fbxBytes.data(), fbxBytes.size(), &opts, &error);
    if (!scene) {
        char buf[512]{};
        ufbx_format_error(buf, sizeof(buf), &error);
        outError = std::string("ufbx failed to load FBX: ") + buf;
        return false;
    }

    std::vector<uint32_t> triIndices;
    bool missingNormals = false;

    for (size_t i = 0; i < scene->nodes.count; ++i) {
        const ufbx_node* node = scene->nodes.data[i];
        if (!node->mesh) continue;
        const ufbx_mesh* mesh = node->mesh;

        const size_t maxTris = mesh->max_face_triangles * 3;
        if (triIndices.size() < maxTris) triIndices.resize(maxTris);

        for (size_t f = 0; f < mesh->num_faces; ++f) {
            const ufbx_face face = mesh->faces.data[f];
            const size_t numTris = ufbx_triangulate_face(triIndices.data(), triIndices.size(), mesh, face);
            for (size_t t = 0; t < numTris * 3; ++t) {
                const uint32_t idx = triIndices[t];
                const ufbx_vec3 pLocal = ufbx_get_vertex_vec3(&mesh->vertex_position, idx);
                const ufbx_vec3 pWorld = ufbx_transform_position(&node->geometry_to_world, pLocal);

                MeshVertex v{};
                v.position = {
                    static_cast<float>(pWorld.x),
                    static_cast<float>(pWorld.y),
                    static_cast<float>(pWorld.z)
                };
                if (mesh->vertex_normal.exists) {
                    const ufbx_vec3 nLocal = ufbx_get_vertex_vec3(&mesh->vertex_normal, idx);
                    const ufbx_vec3 nWorld = ufbx_transform_direction(&node->geometry_to_world, nLocal);
                    v.normal = Normalize3({
                        static_cast<float>(nWorld.x),
                        static_cast<float>(nWorld.y),
                        static_cast<float>(nWorld.z)
                    });
                } else {
                    v.normal = {0.0f, 1.0f, 0.0f};
                    missingNormals = true;
                }
                if (mesh->vertex_uv.exists) {
                    const ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, idx);
                    v.uv = {static_cast<float>(uv.x), static_cast<float>(1.0 - uv.y)};
                }
                const uint32_t outIdx = static_cast<uint32_t>(outMesh.vertices.size());
                outMesh.vertices.push_back(v);
                outMesh.indices.push_back(outIdx);
            }
        }
    }

    ufbx_free_scene(scene);

    if (outMesh.vertices.empty() || outMesh.indices.empty()) {
        outError = "FBX file contains no triangle mesh geometry: " + filePath;
        return false;
    }

    ComputeBoundsAndNormals(outMesh, missingNormals);
    return true;
}

// ==============================================================================
// 5. Alembic (.abc) loader powered by Alembic 1.8.13 (Ogawa + Imath)
// ==============================================================================
bool ModelLoader::LoadAlembic(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    outMesh = MeshData{};
    try {
        Alembic::AbcCoreFactory::IFactory factory;
        Alembic::AbcCoreFactory::IFactory::CoreType coreType = Alembic::AbcCoreFactory::IFactory::kUnknown;
        Alembic::Abc::IArchive archive = factory.getArchive(filePath, coreType);
        if (!archive.valid()) {
            outError = "Alembic failed to open archive (expected Ogawa .abc): " + filePath;
            return false;
        }
        bool missingNormals = false;
        Imath::M44d identity;
        identity.makeIdentity();
        TraverseAlembicObject(archive.getTop(), identity, outMesh, missingNormals);

        if (outMesh.vertices.empty() || outMesh.indices.empty()) {
            outError = "Alembic archive contains no IPolyMesh geometry: " + filePath;
            return false;
        }
        ComputeBoundsAndNormals(outMesh, missingNormals);
        return true;
    } catch (const std::exception& ex) {
        outError = std::string("Alembic exception: ") + ex.what();
        return false;
    }
}

// ==============================================================================
// 6. Unreal Engine .uasset StaticMesh loader
// ==============================================================================
bool ModelLoader::LoadUasset(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    return UnrealAssetLoader::LoadStaticMesh(filePath, outMesh, outError);
}

// ==============================================================================
// 7. OpenUSD (.usd/.usda/.usdc/.usdz) loader via PiOpenUsdBridge (OpenUSD 25.08)
// ==============================================================================
bool ModelLoader::LoadUsd(const std::string& filePath, MeshData& outMesh, std::string& outError) {
    return UsdLoader::LoadMesh(filePath, outMesh, outError);
}

} // namespace Pi
