#include "Core/CameraPath.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace Pi {

namespace {

std::array<float, 3> CatmullRom3(
    const std::array<float, 3>& p0,
    const std::array<float, 3>& p1,
    const std::array<float, 3>& p2,
    const std::array<float, 3>& p3,
    float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    std::array<float, 3> out{};
    for (int i = 0; i < 3; ++i) {
        out[i] = 0.5f * (
            (2.0f * p1[i]) +
            (-p0[i] + p2[i]) * t +
            (2.0f * p0[i] - 5.0f * p1[i] + 4.0f * p2[i] - p3[i]) * t2 +
            (-p0[i] + 3.0f * p1[i] - 3.0f * p2[i] + p3[i]) * t3
        );
    }
    return out;
}

std::array<float, 3> EvalSeries(
    const std::vector<std::array<float, 3>>& pts,
    float u01,
    bool closedLoop) {
    const size_t n = pts.size();
    if (n == 0) return {0.0f, 0.0f, 0.0f};
    if (n == 1) return pts[0];
    if (n == 2) {
        const float t = std::clamp(u01, 0.0f, 1.0f);
        return {
            pts[0][0] + (pts[1][0] - pts[0][0]) * t,
            pts[0][1] + (pts[1][1] - pts[0][1]) * t,
            pts[0][2] + (pts[1][2] - pts[0][2]) * t
        };
    }

    const size_t segCount = closedLoop ? n : (n - 1);
    const float clamped = closedLoop
        ? (u01 - std::floor(u01))
        : std::clamp(u01, 0.0f, 1.0f);
    const float scaled = clamped * static_cast<float>(segCount);
    size_t seg = std::min(static_cast<size_t>(std::floor(scaled)), segCount - 1);
    const float localT = scaled - static_cast<float>(seg);

    auto getPt = [&](int idx) -> const std::array<float, 3>& {
        if (closedLoop) {
            const int ni = static_cast<int>(n);
            return pts[static_cast<size_t>(((idx % ni) + ni) % ni)];
        }
        return pts[static_cast<size_t>(std::clamp(idx, 0, static_cast<int>(n) - 1))];
    };

    const int i1 = static_cast<int>(seg);
    return CatmullRom3(getPt(i1 - 1), getPt(i1), getPt(i1 + 1), getPt(i1 + 2), localT);
}

float EvalScalarSeries(
    const std::vector<float>& vals,
    float u01,
    bool closedLoop) {
    const size_t n = vals.size();
    if (n == 0) return 52.0f;
    if (n == 1) return vals[0];
    const size_t segCount = closedLoop ? n : (n - 1);
    const float clamped = closedLoop
        ? (u01 - std::floor(u01))
        : std::clamp(u01, 0.0f, 1.0f);
    const float scaled = clamped * static_cast<float>(segCount);
    const size_t i0 = std::min(static_cast<size_t>(std::floor(scaled)), segCount - 1);
    const size_t i1 = closedLoop ? ((i0 + 1) % n) : std::min(i0 + 1, n - 1);
    const float t = scaled - static_cast<float>(i0);
    return vals[i0] + (vals[i1] - vals[i0]) * t;
}

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

class MiniJson {
public:
    explicit MiniJson(const std::string& s) : s_(s) {}

    void SkipWs() {
        while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\r' || s_[p_] == '\n')) ++p_;
    }

    bool Consume(char c) {
        SkipWs();
        if (p_ < s_.size() && s_[p_] == c) { ++p_; return true; }
        return false;
    }

    bool Peek(char c) {
        SkipWs();
        return p_ < s_.size() && s_[p_] == c;
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (p_ >= s_.size() || s_[p_] != '"') return false;
        ++p_;
        out.clear();
        while (p_ < s_.size()) {
            const char c = s_[p_++];
            if (c == '"') return true;
            if (c == '\\' && p_ < s_.size()) {
                const char n = s_[p_++];
                if (n == 'n') out.push_back('\n');
                else if (n == 'r') out.push_back('\r');
                else if (n == 't') out.push_back('\t');
                else out.push_back(n);
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(double& out) {
        SkipWs();
        const char* start = s_.c_str() + p_;
        char* end = nullptr;
        out = std::strtod(start, &end);
        if (end == start) return false;
        p_ = static_cast<size_t>(end - s_.c_str());
        return true;
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (s_.compare(p_, 4, "true") == 0) { out = true; p_ += 4; return true; }
        if (s_.compare(p_, 5, "false") == 0) { out = false; p_ += 5; return true; }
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
        SkipWs();
        if (p_ >= s_.size()) return false;
        const char c = s_[p_];
        if (c == '"') { std::string tmp; return ParseString(tmp); }
        if (c == '{') {
            ++p_;
            if (Consume('}')) return true;
            while (true) {
                std::string k;
                if (!ParseString(k) || !Consume(':') || !SkipValue()) return false;
                if (Consume('}')) return true;
                if (!Consume(',')) return false;
            }
        }
        if (c == '[') {
            ++p_;
            if (Consume(']')) return true;
            while (true) {
                if (!SkipValue()) return false;
                if (Consume(']')) return true;
                if (!Consume(',')) return false;
            }
        }
        if (c == 't' || c == 'f') { bool b = false; return ParseBool(b); }
        if (s_.compare(p_, 4, "null") == 0) { p_ += 4; return true; }
        double d = 0;
        return ParseNumber(d);
    }

private:
    const std::string& s_;
    size_t p_ = 0;
};

} // namespace

bool CameraPath::Evaluate(
    float t01,
    const Scene* scene,
    std::array<float, 3>& outPos,
    std::array<float, 3>& outTarget,
    float& outFovDeg) const {
    if (keyframes.empty()) return false;

    float u = std::clamp(t01, 0.0f, 1.0f);
    if (easeInOut) {
        u = u * u * (3.0f - 2.0f * u);
    }

    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> targets;
    std::vector<float> fovs;
    positions.reserve(keyframes.size());
    targets.reserve(keyframes.size());
    fovs.reserve(keyframes.size());
    for (const auto& kf : keyframes) {
        positions.push_back(kf.position);
        targets.push_back(kf.target);
        fovs.push_back(kf.fovDeg);
    }

    outPos = EvalSeries(positions, u, closedLoop);
    outFovDeg = std::clamp(EvalScalarSeries(fovs, u, closedLoop), 20.0f, 110.0f);

    if (lookMode == CameraLookMode::TrackEntity && scene && !trackEntityName.empty()) {
        if (const Entity* e = scene->FindEntityByName(trackEntityName)) {
            outTarget = scene->ComputeWorldTransform(e->id).position;
            return true;
        }
    }

    if (lookMode == CameraLookMode::PathTangent && keyframes.size() >= 2) {
        const float eps = 0.004f;
        const float u0 = closedLoop ? (u - eps) : std::max(0.0f, u - eps);
        const float u1 = closedLoop ? (u + eps) : std::min(1.0f, u + eps);
        const auto p0 = EvalSeries(positions, u0, closedLoop);
        const auto p1 = EvalSeries(positions, u1, closedLoop);
        const float dx = p1[0] - p0[0], dy = p1[1] - p0[1], dz = p1[2] - p0[2];
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len > 1e-5f) {
            outTarget = {
                outPos[0] + (dx / len) * 8.0f,
                outPos[1] + (dy / len) * 8.0f,
                outPos[2] + (dz / len) * 8.0f
            };
            return true;
        }
    }

    outTarget = EvalSeries(targets, u, closedLoop);
    return true;
}

std::vector<std::array<float, 3>> CameraPath::SampleCurve(int samplesPerSeg) const {
    std::vector<std::array<float, 3>> out;
    if (keyframes.size() < 2) {
        for (const auto& kf : keyframes) out.push_back(kf.position);
        return out;
    }
    const int sps = std::clamp(samplesPerSeg, 4, 48);
    const size_t segs = closedLoop ? keyframes.size() : (keyframes.size() - 1);
    const int total = static_cast<int>(segs) * sps;
    out.reserve(static_cast<size_t>(total) + 1);

    std::vector<std::array<float, 3>> positions;
    positions.reserve(keyframes.size());
    for (const auto& kf : keyframes) positions.push_back(kf.position);

    for (int i = 0; i <= total; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(total);
        out.push_back(EvalSeries(positions, u, closedLoop));
    }
    return out;
}

bool CameraPath::SaveToFile(const std::string& filePath, std::string& outError) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path fsPath(std::u8string_view(
        reinterpret_cast<const char8_t*>(filePath.data()), filePath.size()));
    if (fsPath.has_parent_path()) fs::create_directories(fsPath.parent_path(), ec);

    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to open camera path file for writing: " + filePath;
        return false;
    }

    out << std::fixed << std::setprecision(4);
    out << "{\n";
    out << "  \"format\": \"picam\",\n";
    out << "  \"version\": 1,\n";
    out << "  \"name\": \"" << EscapeJson(name) << "\",\n";
    out << "  \"lookMode\": " << static_cast<int>(lookMode) << ",\n";
    out << "  \"trackEntityName\": \"" << EscapeJson(trackEntityName) << "\",\n";
    out << "  \"closedLoop\": " << (closedLoop ? "true" : "false") << ",\n";
    out << "  \"easeInOut\": " << (easeInOut ? "true" : "false") << ",\n";
    out << "  \"durationSec\": " << durationSec << ",\n";
    out << "  \"keyframes\": [\n";
    for (size_t i = 0; i < keyframes.size(); ++i) {
        const auto& k = keyframes[i];
        out << "    { \"position\": [" << k.position[0] << ", " << k.position[1] << ", " << k.position[2] << "], "
            << "\"target\": [" << k.target[0] << ", " << k.target[1] << ", " << k.target[2] << "], "
            << "\"fovDeg\": " << k.fovDeg << " }" << (i + 1 < keyframes.size() ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    return true;
}

bool CameraPath::LoadFromFile(const std::string& filePath, std::string& outError) {
    namespace fs = std::filesystem;
    const fs::path fsPath(std::u8string_view(
        reinterpret_cast<const char8_t*>(filePath.data()), filePath.size()));
    std::ifstream in(fsPath, std::ios::binary);
    if (!in.is_open()) {
        outError = "Failed to open camera path file: " + filePath;
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();

    MiniJson p(text);
    if (!p.Consume('{')) { outError = "Invalid .picam JSON root."; return false; }

    CameraPath loaded;
    if (!p.Peek('}')) {
        while (true) {
            std::string key;
            if (!p.ParseString(key) || !p.Consume(':')) { outError = "Malformed .picam field."; return false; }
            if (key == "name") {
                if (!p.ParseString(loaded.name)) { outError = "Invalid name."; return false; }
            } else if (key == "trackEntityName") {
                if (!p.ParseString(loaded.trackEntityName)) { outError = "Invalid trackEntityName."; return false; }
            } else if (key == "lookMode") {
                double d = 0;
                if (!p.ParseNumber(d)) { outError = "Invalid lookMode."; return false; }
                loaded.lookMode = static_cast<CameraLookMode>(std::clamp(static_cast<int>(d), 0, 2));
            } else if (key == "closedLoop") {
                if (!p.ParseBool(loaded.closedLoop)) { outError = "Invalid closedLoop."; return false; }
            } else if (key == "easeInOut") {
                if (!p.ParseBool(loaded.easeInOut)) { outError = "Invalid easeInOut."; return false; }
            } else if (key == "durationSec") {
                double d = 4.0;
                if (!p.ParseNumber(d)) { outError = "Invalid durationSec."; return false; }
                loaded.durationSec = std::max(0.1f, static_cast<float>(d));
            } else if (key == "keyframes") {
                if (!p.Consume('[')) { outError = "Expected keyframes array."; return false; }
                if (!p.Peek(']')) {
                    while (true) {
                        if (!p.Consume('{')) { outError = "Expected keyframe object."; return false; }
                        CameraKeyframe kf;
                        if (!p.Peek('}')) {
                            while (true) {
                                std::string k2;
                                if (!p.ParseString(k2) || !p.Consume(':')) { outError = "Malformed keyframe."; return false; }
                                if (k2 == "position") { if (!p.ParseVec3(kf.position)) return false; }
                                else if (k2 == "target") { if (!p.ParseVec3(kf.target)) return false; }
                                else if (k2 == "fovDeg") {
                                    double fd = 52.0;
                                    if (!p.ParseNumber(fd)) return false;
                                    kf.fovDeg = std::clamp(static_cast<float>(fd), 20.0f, 110.0f);
                                } else {
                                    if (!p.SkipValue()) return false;
                                }
                                if (p.Consume('}')) break;
                                if (!p.Consume(',')) { outError = "Expected ',' in keyframe."; return false; }
                            }
                        } else {
                            p.Consume('}');
                        }
                        loaded.keyframes.push_back(kf);
                        if (p.Consume(']')) break;
                        if (!p.Consume(',')) { outError = "Expected ',' in keyframes."; return false; }
                    }
                } else {
                    p.Consume(']');
                }
            } else {
                if (!p.SkipValue()) { outError = "Failed skipping field: " + key; return false; }
            }
            if (p.Consume('}')) break;
            if (!p.Consume(',')) { outError = "Expected ',' in .picam root."; return false; }
        }
    }

    *this = std::move(loaded);
    return true;
}

} // namespace Pi
