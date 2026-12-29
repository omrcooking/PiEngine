#include "Core/SaveGame.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace Pi {

namespace {

std::mutex gSavePathMutex;
std::string gSaveAppName = "PiEngine";
std::string gSaveOverrideDir;

std::string HexEncode(const std::string& in) {
    if (in.empty()) return "-";
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(in.size() * 2);
    for (unsigned char c : in) {
        out.push_back(kHex[(c >> 4) & 0xF]);
        out.push_back(kHex[c & 0xF]);
    }
    return out;
}

bool HexDecode(const std::string& in, std::string& out) {
    if (in == "-") {
        out.clear();
        return true;
    }
    if (in.size() % 2 != 0) return false;
    auto nib = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        return -1;
    };
    out.clear();
    out.reserve(in.size() / 2);
    for (size_t i = 0; i < in.size(); i += 2) {
        const int hi = nib(in[i]);
        const int lo = nib(in[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return true;
}

} // namespace

void SaveGame::SetAppName(const std::string& appName) {
    std::lock_guard<std::mutex> lock(gSavePathMutex);
    gSaveAppName = SanitizeName(appName);
    if (gSaveAppName.empty()) gSaveAppName = "PiEngine";
}

void SaveGame::SetOverrideDirectory(const std::string& dirPath) {
    std::lock_guard<std::mutex> lock(gSavePathMutex);
    gSaveOverrideDir = dirPath;
}

std::string SaveGame::SanitizeName(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name) {
        if (std::isalnum(c) || c == '_' || c == '-' || c == '.') out.push_back(static_cast<char>(c));
        else if (c == ' ') out.push_back('_');
    }
    return out;
}

std::string SaveGame::GetSavesDirectory() {
    namespace fs = std::filesystem;
    std::lock_guard<std::mutex> lock(gSavePathMutex);
    if (!gSaveOverrideDir.empty()) return gSaveOverrideDir;
#ifdef _WIN32
    char* localApp = nullptr;
    size_t len = 0;
    if (_dupenv_s(&localApp, &len, "LOCALAPPDATA") == 0 && localApp && len > 0) {
        const fs::path p = fs::path(localApp) / gSaveAppName / "Saves";
        free(localApp);
        return p.generic_string();
    }
    if (localApp) free(localApp);
#endif
    std::error_code ec;
    return (fs::temp_directory_path(ec) / gSaveAppName / "Saves").generic_string();
}

std::string SaveGame::SlotFilePath(const std::string& slotName) {
    namespace fs = std::filesystem;
    const std::string safe = SanitizeName(slotName);
    return (fs::path(GetSavesDirectory()) / ((safe.empty() ? "slot0" : safe) + ".pisave")).generic_string();
}

void SaveGame::Clear() {
    numbers_.clear();
    strings_.clear();
    bools_.clear();
    vec3s_.clear();
    entitySnapshots_.clear();
}

void SaveGame::SetNumber(const std::string& key, double value) { numbers_[key] = value; }
double SaveGame::GetNumber(const std::string& key, double fallback) const {
    const auto it = numbers_.find(key);
    return (it != numbers_.end()) ? it->second : fallback;
}

void SaveGame::SetString(const std::string& key, const std::string& value) { strings_[key] = value; }
std::string SaveGame::GetString(const std::string& key, const std::string& fallback) const {
    const auto it = strings_.find(key);
    return (it != strings_.end()) ? it->second : fallback;
}

void SaveGame::SetBool(const std::string& key, bool value) { bools_[key] = value; }
bool SaveGame::GetBool(const std::string& key, bool fallback) const {
    const auto it = bools_.find(key);
    return (it != bools_.end()) ? it->second : fallback;
}

void SaveGame::SetVec3(const std::string& key, const std::array<float, 3>& value) { vec3s_[key] = value; }
std::array<float, 3> SaveGame::GetVec3(const std::string& key, const std::array<float, 3>& fallback) const {
    const auto it = vec3s_.find(key);
    return (it != vec3s_.end()) ? it->second : fallback;
}

void SaveGame::CaptureEntityTransforms(const Scene& scene) {
    entitySnapshots_.clear();
    entitySnapshots_.reserve(scene.Entities().size());
    for (const Entity& e : scene.Entities()) {
        SavedEntityTransform s;
        s.name = e.name;
        s.position = e.transform.position;
        s.rotationDeg = e.transform.rotationDeg;
        s.scale = e.transform.scale;
        s.visible = e.visible;
        entitySnapshots_.push_back(std::move(s));
    }
}

uint32_t SaveGame::ApplyEntityTransforms(Scene& scene) const {
    uint32_t applied = 0;
    for (const auto& s : entitySnapshots_) {
        if (Entity* e = scene.FindEntityByName(s.name)) {
            e->transform.position = s.position;
            e->transform.rotationDeg = s.rotationDeg;
            e->transform.scale = s.scale;
            e->visible = s.visible;
            ++applied;
        }
    }
    return applied;
}

bool SaveGame::SaveSlot(const std::string& slotName, std::string& outError) const {
    namespace fs = std::filesystem;
    const std::string dir = GetSavesDirectory();
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        outError = "Failed to create save directory: " + ec.message();
        return false;
    }

    const std::string path = SlotFilePath(slotName);
    std::ofstream os(path, std::ios::out | std::ios::trunc);
    if (!os.is_open()) {
        outError = "Failed to open save slot for writing: " + path;
        return false;
    }

    os << "PISAVE 1\n";
    os << std::setprecision(10);
    for (const auto& [k, v] : numbers_) {
        os << "N " << HexEncode(k) << " " << v << "\n";
    }
    for (const auto& [k, v] : strings_) {
        os << "S " << HexEncode(k) << " " << HexEncode(v) << "\n";
    }
    for (const auto& [k, v] : bools_) {
        os << "B " << HexEncode(k) << " " << (v ? 1 : 0) << "\n";
    }
    for (const auto& [k, v] : vec3s_) {
        os << "V " << HexEncode(k) << " " << v[0] << " " << v[1] << " " << v[2] << "\n";
    }
    for (const auto& e : entitySnapshots_) {
        os << "E " << HexEncode(e.name)
           << " " << e.position[0] << " " << e.position[1] << " " << e.position[2]
           << " " << e.rotationDeg[0] << " " << e.rotationDeg[1] << " " << e.rotationDeg[2]
           << " " << e.scale[0] << " " << e.scale[1] << " " << e.scale[2]
           << " " << (e.visible ? 1 : 0) << "\n";
    }
    if (!os.good()) {
        outError = "Write error saving slot: " + path;
        return false;
    }
    return true;
}

bool SaveGame::LoadSlot(const std::string& slotName, std::string& outError) {
    const std::string path = SlotFilePath(slotName);
    std::ifstream is(path);
    if (!is.is_open()) {
        outError = "Save slot not found: " + path;
        return false;
    }

    std::string magic;
    int version = 0;
    if (!(is >> magic >> version) || magic != "PISAVE" || version != 1) {
        outError = "Invalid .pisave header in: " + path;
        return false;
    }

    Clear();
    std::string tag;
    while (is >> tag) {
        if (tag == "N") {
            std::string kh; double v = 0.0;
            if (!(is >> kh >> v)) break;
            std::string k;
            if (HexDecode(kh, k)) numbers_[k] = v;
        } else if (tag == "S") {
            std::string kh, vh;
            if (!(is >> kh >> vh)) break;
            std::string k, v;
            if (HexDecode(kh, k) && HexDecode(vh, v)) strings_[k] = v;
        } else if (tag == "B") {
            std::string kh; int v = 0;
            if (!(is >> kh >> v)) break;
            std::string k;
            if (HexDecode(kh, k)) bools_[k] = (v != 0);
        } else if (tag == "V") {
            std::string kh; float x = 0, y = 0, z = 0;
            if (!(is >> kh >> x >> y >> z)) break;
            std::string k;
            if (HexDecode(kh, k)) vec3s_[k] = {x, y, z};
        } else if (tag == "E") {
            std::string nh;
            SavedEntityTransform e;
            int vis = 1;
            if (!(is >> nh
                     >> e.position[0] >> e.position[1] >> e.position[2]
                     >> e.rotationDeg[0] >> e.rotationDeg[1] >> e.rotationDeg[2]
                     >> e.scale[0] >> e.scale[1] >> e.scale[2]
                     >> vis)) {
                break;
            }
            if (HexDecode(nh, e.name)) {
                e.visible = (vis != 0);
                entitySnapshots_.push_back(std::move(e));
            }
        }
    }
    return true;
}

bool SaveGame::SlotExists(const std::string& slotName) {
    std::error_code ec;
    return std::filesystem::exists(SlotFilePath(slotName), ec);
}

bool SaveGame::DeleteSlot(const std::string& slotName) {
    std::error_code ec;
    return std::filesystem::remove(SlotFilePath(slotName), ec);
}

std::vector<std::string> SaveGame::ListSlots() {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path dir = GetSavesDirectory();
    if (!fs::exists(dir, ec)) return out;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        if (entry.path().extension() == ".pisave") {
            out.push_back(entry.path().stem().string());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace Pi
