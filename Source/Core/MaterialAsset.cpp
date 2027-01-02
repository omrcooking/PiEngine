#include "Core/MaterialAsset.hpp"
#include "Core/PakVfs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>

namespace Pi {

namespace {

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:   out.push_back(c); break;
        }
    }
    return out;
}

class JsonReader {
public:
    explicit JsonReader(const std::string& src) : s_(src) {}

    void SkipWs() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }

    bool Consume(char ch) {
        SkipWs();
        if (i_ < s_.size() && s_[i_] == ch) { ++i_; return true; }
        return false;
    }

    char Peek() {
        SkipWs();
        return i_ < s_.size() ? s_[i_] : '\0';
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_;
        out.clear();
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') return true;
            if (c == '\\' && i_ < s_.size()) {
                const char e = s_[i_++];
                switch (e) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                default:   out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(double& out) {
        SkipWs();
        const char* start = s_.c_str() + i_;
        char* end = nullptr;
        out = std::strtod(start, &end);
        if (end == start || !std::isfinite(out)) return false;
        i_ = static_cast<size_t>(end - s_.c_str());
        return true;
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (s_.compare(i_, 4, "true") == 0)  { i_ += 4; out = true;  return true; }
        if (s_.compare(i_, 5, "false") == 0) { i_ += 5; out = false; return true; }
        return false;
    }

    bool ParseVec3(std::array<float, 3>& out) {
        if (!Consume('[')) return false;
        double x = 0, y = 0, z = 0;
        if (!ParseNumber(x) || !Consume(',') || !ParseNumber(y) || !Consume(',') || !ParseNumber(z) || !Consume(']')) {
            return false;
        }
        out = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        return true;
    }

    bool SkipValue() {
        const char c = Peek();
        if (c == '"') { std::string t; return ParseString(t); }
        if (c == '{') {
            Consume('{');
            if (Consume('}')) return true;
            while (true) {
                std::string k;
                if (!ParseString(k) || !Consume(':') || !SkipValue()) return false;
                if (Consume(',')) continue;
                return Consume('}');
            }
        }
        if (c == '[') {
            Consume('[');
            if (Consume(']')) return true;
            while (true) {
                if (!SkipValue()) return false;
                if (Consume(',')) continue;
                return Consume(']');
            }
        }
        if (c == 't' || c == 'f') { bool b = false; return ParseBool(b); }
        if (s_.compare(i_, 4, "null") == 0) { i_ += 4; return true; }
        double num = 0;
        return ParseNumber(num);
    }

private:
    const std::string& s_;
    size_t i_ = 0;
};

} // namespace

MaterialComponent MaterialAsset::CreateDefaultMaterial() {
    MaterialComponent m;
    m.baseColor = {0.72f, 0.76f, 0.84f};
    m.roughness = 0.38f;
    m.metallic = 0.15f;
    return m;
}

bool MaterialAsset::SaveToFile(const MaterialComponent& mat, const std::string& filePath, std::string& outError) {
    const std::filesystem::path fsPath(std::u8string_view(
        reinterpret_cast<const char8_t*>(filePath.data()), filePath.size()));
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to open material file for writing: " + filePath;
        return false;
    }

    out << std::fixed << std::setprecision(4);
    out << "{\n";
    out << "  \"format\": \"pimat\",\n";
    out << "  \"version\": 1,\n";
    out << "  \"baseColor\": [" << mat.baseColor[0] << ", " << mat.baseColor[1] << ", " << mat.baseColor[2] << "],\n";
    out << "  \"roughness\": " << mat.roughness << ",\n";
    out << "  \"metallic\": " << mat.metallic << ",\n";
    out << "  \"texturePath\": \"" << JsonEscape(mat.texturePath) << "\",\n";
    out << "  \"normalMapPath\": \"" << JsonEscape(mat.normalMapPath) << "\",\n";
    out << "  \"roughnessMapPath\": \"" << JsonEscape(mat.roughnessMapPath) << "\",\n";
    out << "  \"aoMapPath\": \"" << JsonEscape(mat.aoMapPath) << "\",\n";
    out << "  \"emissiveColor\": [" << mat.emissiveColor[0] << ", " << mat.emissiveColor[1] << ", " << mat.emissiveColor[2] << "],\n";
    out << "  \"emissiveIntensity\": " << mat.emissiveIntensity << ",\n";
    out << "  \"noiseStrength\": " << mat.noiseStrength << ",\n";
    out << "  \"noiseScale\": " << mat.noiseScale << ",\n";
    out << "  \"sssColor\": [" << mat.sssColor[0] << ", " << mat.sssColor[1] << ", " << mat.sssColor[2] << "],\n";
    out << "  \"sssStrength\": " << mat.sssStrength << ",\n";
    out << "  \"planarReflective\": " << (mat.planarReflective ? "true" : "false") << ",\n";
    out << "  \"reflectivity\": " << mat.reflectivity << ",\n";
    out << "  \"isWater\": " << (mat.isWater ? "true" : "false") << ",\n";
    out << "  \"waveSpeed\": " << mat.waveSpeed << ",\n";
    out << "  \"waveScale\": " << mat.waveScale << ",\n";
    out << "  \"waveStrength\": " << mat.waveStrength << "\n";
    out << "}\n";

    if (!out.good()) {
        outError = "I/O error writing material file: " + filePath;
        return false;
    }
    return true;
}

bool MaterialAsset::LoadFromFileOrPak(MaterialComponent& outMat, const std::string& filePath, std::string& outError) {
    std::string text;
    if (!PakVfs::ReadTextOrDisk(filePath, text, outError)) {
        outError = "Failed to read material asset: " + filePath;
        return false;
    }

    JsonReader r(text);
    if (!r.Consume('{')) {
        outError = "Invalid .pimat JSON root object.";
        return false;
    }

    MaterialComponent m;
    if (!r.Consume('}')) {
        while (true) {
            std::string key;
            if (!r.ParseString(key) || !r.Consume(':')) {
                outError = "Malformed .pimat field.";
                return false;
            }
            double num = 0.0;
            bool b = false;
            if (key == "baseColor") { if (!r.ParseVec3(m.baseColor)) { outError = "Invalid baseColor."; return false; } }
            else if (key == "roughness") { if (!r.ParseNumber(num)) { outError = "Invalid roughness."; return false; } m.roughness = std::clamp(static_cast<float>(num), 0.04f, 1.0f); }
            else if (key == "metallic") { if (!r.ParseNumber(num)) { outError = "Invalid metallic."; return false; } m.metallic = std::clamp(static_cast<float>(num), 0.0f, 1.0f); }
            else if (key == "texturePath") { if (!r.ParseString(m.texturePath)) { outError = "Invalid texturePath."; return false; } }
            else if (key == "normalMapPath") { if (!r.ParseString(m.normalMapPath)) { outError = "Invalid normalMapPath."; return false; } }
            else if (key == "roughnessMapPath") { if (!r.ParseString(m.roughnessMapPath)) { outError = "Invalid roughnessMapPath."; return false; } }
            else if (key == "aoMapPath") { if (!r.ParseString(m.aoMapPath)) { outError = "Invalid aoMapPath."; return false; } }
            else if (key == "emissiveColor") { if (!r.ParseVec3(m.emissiveColor)) { outError = "Invalid emissiveColor."; return false; } }
            else if (key == "emissiveIntensity") { if (!r.ParseNumber(num)) { outError = "Invalid emissiveIntensity."; return false; } m.emissiveIntensity = std::max(0.0f, static_cast<float>(num)); }
            else if (key == "noiseStrength") { if (!r.ParseNumber(num)) { outError = "Invalid noiseStrength."; return false; } m.noiseStrength = std::clamp(static_cast<float>(num), 0.0f, 2.0f); }
            else if (key == "noiseScale") { if (!r.ParseNumber(num)) { outError = "Invalid noiseScale."; return false; } m.noiseScale = std::max(0.1f, static_cast<float>(num)); }
            else if (key == "sssColor") { if (!r.ParseVec3(m.sssColor)) { outError = "Invalid sssColor."; return false; } }
            else if (key == "sssStrength") { if (!r.ParseNumber(num)) { outError = "Invalid sssStrength."; return false; } m.sssStrength = std::clamp(static_cast<float>(num), 0.0f, 2.0f); }
            else if (key == "planarReflective") { if (!r.ParseBool(b)) { outError = "Invalid planarReflective."; return false; } m.planarReflective = b; }
            else if (key == "reflectivity") { if (!r.ParseNumber(num)) { outError = "Invalid reflectivity."; return false; } m.reflectivity = std::clamp(static_cast<float>(num), 0.0f, 1.0f); }
            else if (key == "isWater") { if (!r.ParseBool(b)) { outError = "Invalid isWater."; return false; } m.isWater = b; }
            else if (key == "waveSpeed") { if (!r.ParseNumber(num)) { outError = "Invalid waveSpeed."; return false; } m.waveSpeed = std::max(0.0f, static_cast<float>(num)); }
            else if (key == "waveScale") { if (!r.ParseNumber(num)) { outError = "Invalid waveScale."; return false; } m.waveScale = std::max(0.05f, static_cast<float>(num)); }
            else if (key == "waveStrength") { if (!r.ParseNumber(num)) { outError = "Invalid waveStrength."; return false; } m.waveStrength = std::clamp(static_cast<float>(num), 0.0f, 4.0f); }
            else { if (!r.SkipValue()) { outError = "Failed skipping unknown .pimat key: " + key; return false; } }

            if (r.Consume(',')) continue;
            if (!r.Consume('}')) { outError = "Expected '}' closing .pimat object."; return false; }
            break;
        }
    }

    m.materialAssetPath = filePath;
    ValidateAndNormalize(m);
    outMat = std::move(m);
    return true;
}

void MaterialAsset::ValidateAndNormalize(MaterialComponent& mat) {
    auto safeClamp = [](float v, float lo, float hi, float fallback) -> float {
        return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    for (int i = 0; i < 3; ++i) {
        mat.baseColor[i]     = safeClamp(mat.baseColor[i], 0.0f, 1.0f, 0.8f);
        mat.emissiveColor[i] = safeClamp(mat.emissiveColor[i], 0.0f, 1.0f, 0.0f);
        mat.sssColor[i]      = safeClamp(mat.sssColor[i], 0.0f, 1.0f, 0.8f);
    }
    mat.roughness         = safeClamp(mat.roughness, 0.04f, 1.0f, 0.5f);
    mat.metallic          = safeClamp(mat.metallic, 0.0f, 1.0f, 0.0f);
    mat.emissiveIntensity = safeClamp(mat.emissiveIntensity, 0.0f, 64.0f, 0.0f);
    mat.noiseStrength     = safeClamp(mat.noiseStrength, 0.0f, 2.0f, 0.0f);
    mat.noiseScale        = safeClamp(mat.noiseScale, 0.1f, 1000.0f, 1.0f);
    mat.sssStrength       = safeClamp(mat.sssStrength, 0.0f, 2.0f, 0.0f);
    mat.reflectivity      = safeClamp(mat.reflectivity, 0.0f, 1.0f, 0.0f);
    mat.waveSpeed         = safeClamp(mat.waveSpeed, 0.0f, 50.0f, 1.0f);
    mat.waveScale         = safeClamp(mat.waveScale, 0.05f, 100.0f, 1.0f);
    mat.waveStrength      = safeClamp(mat.waveStrength, 0.0f, 4.0f, 0.25f);
}

bool MaterialAsset::ApplyToEntity(Entity& entity, const std::string& filePath, std::string& outError) {
    MaterialComponent loaded;
    if (!LoadFromFileOrPak(loaded, filePath, outError)) {
        return false;
    }
    entity.material = std::move(loaded);
    return true;
}

} // namespace Pi
