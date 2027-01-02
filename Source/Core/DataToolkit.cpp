#include "Core/DataToolkit.hpp"

#include "lz4.h"
#include "tinyxml2.h"
#include "utf8.h"
#include "rapidjson/document.h"
#include "rapidjson/error/en.h"
#define STB_PERLIN_IMPLEMENTATION
#include "stb_perlin.h"
#include "TinySHA1.hpp"
#define XXH_INLINE_ALL
#include "xxhash.h"

namespace Pi {

bool DataToolkit::CompressLz4(const std::vector<uint8_t>& src, std::vector<uint8_t>& outDst) {
    outDst.clear();
    if (src.empty()) return false;
    const int maxDst = LZ4_compressBound(static_cast<int>(src.size()));
    if (maxDst <= 0) return false;
    outDst.resize(static_cast<size_t>(maxDst));
    const int compressed = LZ4_compress_default(
        reinterpret_cast<const char*>(src.data()),
        reinterpret_cast<char*>(outDst.data()),
        static_cast<int>(src.size()),
        maxDst);
    if (compressed <= 0) {
        outDst.clear();
        return false;
    }
    outDst.resize(static_cast<size_t>(compressed));
    return true;
}

bool DataToolkit::DecompressLz4(const std::vector<uint8_t>& src, size_t expectedSize, std::vector<uint8_t>& outDst) {
    outDst.clear();
    if (src.empty() || expectedSize == 0) return false;
    outDst.resize(expectedSize);
    const int decoded = LZ4_decompress_safe(
        reinterpret_cast<const char*>(src.data()),
        reinterpret_cast<char*>(outDst.data()),
        static_cast<int>(src.size()),
        static_cast<int>(expectedSize));
    if (decoded < 0 || static_cast<size_t>(decoded) != expectedSize) {
        outDst.clear();
        return false;
    }
    return true;
}

uint64_t DataToolkit::Hash64(const void* data, size_t size, uint64_t seed) {
    return static_cast<uint64_t>(XXH64(data, size, seed));
}

uint64_t DataToolkit::HashString64(const std::string& text, uint64_t seed) {
    return static_cast<uint64_t>(XXH64(text.data(), text.size(), seed));
}

bool DataToolkit::ValidateXml(const std::string& xmlText, std::string& outRootTag, std::string& outError) {
    outRootTag.clear();
    outError.clear();
    tinyxml2::XMLDocument doc;
    const tinyxml2::XMLError err = doc.Parse(xmlText.c_str(), xmlText.size());
    if (err != tinyxml2::XML_SUCCESS) {
        outError = doc.ErrorStr() ? doc.ErrorStr() : "XML parse error";
        return false;
    }
    const tinyxml2::XMLElement* root = doc.RootElement();
    if (!root || !root->Name()) {
        outError = "XML missing root element";
        return false;
    }
    outRootTag = root->Name();
    return true;
}

bool DataToolkit::IsValidUtf8(const std::string& text) {
    return utf8::is_valid(text.begin(), text.end());
}

size_t DataToolkit::Utf8CodepointCount(const std::string& text) {
    if (!IsValidUtf8(text)) return 0;
    return static_cast<size_t>(utf8::distance(text.begin(), text.end()));
}

bool DataToolkit::ValidateJson(const std::string& jsonText, std::string& outError) {
    outError.clear();
    rapidjson::Document doc;
    doc.Parse(jsonText.c_str(), jsonText.size());
    if (doc.HasParseError()) {
        outError = rapidjson::GetParseError_En(doc.GetParseError());
        return false;
    }
    return true;
}

bool DataToolkit::GetJsonStringField(const std::string& jsonText, const std::string& key, std::string& outValue) {
    outValue.clear();
    rapidjson::Document doc;
    doc.Parse(jsonText.c_str(), jsonText.size());
    if (doc.HasParseError() || !doc.IsObject()) return false;
    auto it = doc.FindMember(key.c_str());
    if (it == doc.MemberEnd() || !it->value.IsString()) return false;
    outValue.assign(it->value.GetString(), it->value.GetStringLength());
    return true;
}

float DataToolkit::PerlinNoise2D(float x, float y, float z) {
    return stb_perlin_noise3(x, y, z, 0, 0, 0);
}

std::string DataToolkit::Sha1Hex(const void* data, size_t size) {
    sha1::SHA1 s;
    if (data && size > 0) {
        s.processBytes(data, size);
    }
    sha1::SHA1::digest8_t digest{};
    s.getDigestBytes(digest);
    static const char* kHex = "0123456789abcdef";
    std::string out(40, '0');
    for (int i = 0; i < 20; ++i) {
        out[i * 2] = kHex[(digest[i] >> 4) & 0xF];
        out[i * 2 + 1] = kHex[digest[i] & 0xF];
    }
    return out;
}

std::string DataToolkit::Sha1StringHex(const std::string& text) {
    return Sha1Hex(text.data(), text.size());
}

} // namespace Pi
