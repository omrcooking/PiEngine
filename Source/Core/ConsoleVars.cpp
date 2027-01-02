#include "Core/ConsoleVars.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace Pi {

namespace {

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string Trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string FormatValue(const CVarInfo& info) {
    std::ostringstream os;
    if (info.isBool) {
        os << (info.value > 0.5f ? "1" : "0");
    } else if (info.isInt) {
        os << static_cast<int>(std::lround(info.value));
    } else {
        os << std::fixed << std::setprecision(2) << info.value;
    }
    return os.str();
}

bool ParseBoolOrFloat(const std::string& tok, float& outVal) {
    const std::string lt = ToLower(tok);
    if (lt == "true" || lt == "on" || lt == "yes") {
        outVal = 1.0f;
        return true;
    }
    if (lt == "false" || lt == "off" || lt == "no") {
        outVal = 0.0f;
        return true;
    }
    char* endPtr = nullptr;
    const double d = std::strtod(tok.c_str(), &endPtr);
    if (endPtr == tok.c_str() || (endPtr && *endPtr != '\0')) {
        return false;
    }
    outVal = static_cast<float>(d);
    return std::isfinite(outVal);
}

} // namespace

ConsoleVars& ConsoleVars::Instance() {
    static ConsoleVars instance;
    return instance;
}

ConsoleVars::ConsoleVars() {
    RegisterDefault("r.fxaa",             1.0f,  0.0f,   1.0f,   "FXAA 3.11 edge anti-aliasing in post-process (0/1)", true, false);
    RegisterDefault("r.lensflare",        0.35f, 0.0f,   2.0f,   "Screen-space lens flare ghost intensity (0..2)", false, false);
    RegisterDefault("r.autoexposure",     0.0f,  0.0f,   1.0f,   "Eye-adaptation auto exposure using 3x3 luminance grid (0/1)", true, false);
    RegisterDefault("r.panini",           0.0f,  0.0f,   1.0f,   "Panini projection wide-angle distortion compensation (0..1)", false, false);
    RegisterDefault("r.planarMix",        1.0f,  0.0f,   1.0f,   "Planar reflection mix strength scale (0..1; not raymarched SSR)", false, false);
    RegisterDefault("r.screenpercentage", 100.0f, 50.0f, 100.0f, "Dynamic resolution screen percentage (50..100)", false, false);
    RegisterDefault("r.scalability",      2.0f,  0.0f,   4.0f,   "Quality preset: 0=Low, 1=Medium, 2=High, 3=Epic, 4=Cinematic", false, true);
    RegisterDefault("r.bloom",            1.0f,  0.0f,   1.0f,   "Emissive bloom pass toggle (0/1)", true, false);
    RegisterDefault("r.shadows",          1.0f,  0.0f,   1.0f,   "Soft directional shadow map pass toggle (0/1)", true, false);
    RegisterDefault("r.clouds",           1.0f,  0.0f,   1.0f,   "Volumetric raymarched clouds toggle (0/1)", true, false);
    RegisterDefault("r.ssao",             1.0f,  0.0f,   1.0f,   "Screen-space ambient occlusion toggle (0/1)", true, false);
    RegisterDefault("r.raytracing",       1.0f,  0.0f,   1.0f,   "Hardware DXR 1.1 inline ray-traced shadows, AO & reflections (0/1, requires 1x MSAA / DLSS)", true, false);
    RegisterDefault("r.rt.shadows",       0.50f, 0.0f,   1.0f,   "Hardware DXR 1.1 sun shadow ray strength (0..1)", false, false);
    RegisterDefault("r.rt.ao",            0.55f, 0.0f,   1.0f,   "Hardware DXR 1.1 hemisphere AO strength (0..1)", false, false);
    RegisterDefault("r.rt.reflections",   1.0f,  0.0f,   1.0f,   "Hardware DXR 1.1 hit-colored reflection rays (0/1)", true, false);
    RegisterDefault("r.rt.temporal",      0.78f, 0.0f,   0.95f,  "DXR 1.1 temporal accumulation blend weight (0=off, 0.78=smooth)", false, false);
    RegisterDefault("r.vignette",         0.0f,  0.0f,   1.0f,   "Additional vignette intensity override (0..1)", false, false);
}

void ConsoleVars::RegisterDefault(const char* name, float defVal, float minVal, float maxVal,
                                  const char* desc, bool isBool, bool isInt) {
    const std::string key = ToLower(name);
    CVarInfo info;
    info.name = name;
    info.value = defVal;
    info.defaultValue = defVal;
    info.minValue = minVal;
    info.maxValue = maxVal;
    info.description = desc ? desc : "";
    info.isBool = isBool;
    info.isInt = isInt;
    vars_[key] = std::move(info);
    order_.push_back(key);
}

bool ConsoleVars::Has(const std::string& name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return vars_.find(ToLower(name)) != vars_.end();
}

float ConsoleVars::GetFloat(const std::string& name, float fallback) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = vars_.find(ToLower(name));
    return (it != vars_.end()) ? it->second.value : fallback;
}

bool ConsoleVars::GetBool(const std::string& name, bool fallback) const {
    return GetFloat(name, fallback ? 1.0f : 0.0f) > 0.5f;
}

int ConsoleVars::GetInt(const std::string& name, int fallback) const {
    return static_cast<int>(std::lround(GetFloat(name, static_cast<float>(fallback))));
}

bool ConsoleVars::SetFloat(const std::string& name, float value, std::string* outMessage) {
    const std::string key = ToLower(name);
    ChangeCallback cb;
    std::string canonicalName;
    if (!std::isfinite(value)) {
        if (outMessage) *outMessage = "Value must be finite.";
        return false;
    }
    float clamped = value;
    std::string formatted;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = vars_.find(key);
        if (it == vars_.end()) {
            if (outMessage) *outMessage = "Unknown console variable: " + name;
            return false;
        }
        clamped = std::clamp(value, it->second.minValue, it->second.maxValue);
        if (it->second.isBool) {
            clamped = (clamped > 0.5f) ? 1.0f : 0.0f;
        } else if (it->second.isInt) {
            clamped = std::round(clamped);
        }
        it->second.value = clamped;
        canonicalName = it->second.name;
        formatted = FormatValue(it->second);
        cb = changeCallback_;
    }

    if (outMessage) {
        *outMessage = canonicalName + " = " + formatted;
    }
    if (cb) {
        cb(canonicalName, clamped);
    }
    return true;
}

bool ConsoleVars::Reset(const std::string& name) {
    float defVal = 0.0f;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = vars_.find(ToLower(name));
        if (it == vars_.end()) return false;
        defVal = it->second.defaultValue;
    }
    return SetFloat(name, defVal);
}

void ConsoleVars::ResetAll() {
    std::vector<std::pair<std::string, float>> defaults;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& k : order_) {
            const auto& info = vars_.at(k);
            defaults.emplace_back(info.name, info.defaultValue);
        }
    }
    for (const auto& [name, val] : defaults) {
        SetFloat(name, val);
    }
}

const char* ConsoleVars::ScalabilityPresetName(int level) {
    switch (std::clamp(level, 0, 4)) {
    case 0: return "Low";
    case 1: return "Medium";
    case 2: return "High";
    case 3: return "Epic";
    case 4: return "Cinematic";
    default: return "High";
    }
}

bool ConsoleVars::ApplyScalabilityPreset(int level, std::string* outMessage) {
    if (level < 0 || level > 4) {
        if (outMessage) *outMessage = "Scalability level must be 0..4 (Low, Medium, High, Epic, Cinematic).";
        return false;
    }

    struct Preset {
        float fxaa;
        float lensFlare;
        float autoExp;
        float ssr;
        float screenPct;
        float bloom;
        float shadows;
        float clouds;
        float ssao;
    };

    static constexpr Preset kPresets[5] = {
        // Low
        {0.0f, 0.0f, 0.0f, 0.0f,  70.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        // Medium
        {1.0f, 0.15f, 0.0f, 0.45f, 85.0f, 1.0f, 1.0f, 0.0f, 0.0f},
        // High
        {1.0f, 0.35f, 0.0f, 0.85f, 100.0f, 1.0f, 1.0f, 1.0f, 1.0f},
        // Epic
        {1.0f, 0.55f, 0.0f, 1.0f, 100.0f, 1.0f, 1.0f, 1.0f, 1.0f},
        // Cinematic
        {1.0f, 0.75f, 1.0f, 1.0f, 100.0f, 1.0f, 1.0f, 1.0f, 1.0f}
    };

    const Preset& p = kPresets[level];
    SetFloat("r.scalability", static_cast<float>(level));
    SetFloat("r.fxaa", p.fxaa);
    SetFloat("r.lensflare", p.lensFlare);
    SetFloat("r.autoexposure", p.autoExp);
    SetFloat("r.planarMix", p.ssr);
    SetFloat("r.screenpercentage", p.screenPct);
    SetFloat("r.bloom", p.bloom);
    SetFloat("r.shadows", p.shadows);
    SetFloat("r.clouds", p.clouds);
    SetFloat("r.ssao", p.ssao);

    if (outMessage) {
        std::ostringstream os;
        os << "Applied scalability preset " << level << " (" << ScalabilityPresetName(level)
           << "): screenPct=" << static_cast<int>(p.screenPct)
           << "% shadows=" << (p.shadows > 0.5f ? 1 : 0)
           << " clouds=" << (p.clouds > 0.5f ? 1 : 0)
           << " ssao=" << (p.ssao > 0.5f ? 1 : 0)
           << " bloom=" << (p.bloom > 0.5f ? 1 : 0)
           << " fxaa=" << (p.fxaa > 0.5f ? 1 : 0)
           << " lensflare=" << std::fixed << std::setprecision(2) << p.lensFlare
           << " ssr=" << p.ssr
           << " autoexp=" << (p.autoExp > 0.5f ? 1 : 0);
        *outMessage = os.str();
    }
    return true;
}

std::vector<CVarInfo> ConsoleVars::List() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<CVarInfo> out;
    out.reserve(order_.size());
    for (const auto& k : order_) {
        out.push_back(vars_.at(k));
    }
    return out;
}

void ConsoleVars::SetStatProvider(StatProvider cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    statProvider_ = std::move(cb);
}

ConsoleVars::StatProvider ConsoleVars::GetStatProvider() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return statProvider_;
}

void ConsoleVars::SetChangeCallback(ChangeCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    changeCallback_ = std::move(cb);
}

bool ConsoleVars::ExecuteCommand(const std::string& commandLine, std::string& outResponse) {
    const std::string trimmed = Trim(commandLine);
    if (trimmed.empty()) return false;

    std::istringstream iss(trimmed);
    std::string cmd;
    iss >> cmd;
    const std::string cmdLow = ToLower(cmd);

    std::string arg1;
    iss >> arg1;
    const std::string arg1Low = ToLower(arg1);

    if (cmdLow == "help" || cmdLow == "?") {
        outResponse =
            "Pi Engine Console Commands:\n"
            "  help                  Show this command list\n"
            "  cvar list             List all console variables with values and ranges\n"
            "  cvar reset            Reset all console variables to defaults\n"
            "  scalability <0..4>    Apply preset (Low, Medium, High, Epic, Cinematic)\n"
            "  stat fps|unit|scene   Show live engine performance / scene statistics\n"
            "  <cvar> [value]        Query or set a console variable (e.g. r.fxaa 1)\n"
            "  Any other input executes in the Lua 5.4.7 VM (prefix '=' to print).";
        return true;
    }

    if (cmdLow == "cvar") {
        if (arg1Low.empty() || arg1Low == "list") {
            const auto all = List();
            std::ostringstream os;
            os << "Console Variables (" << all.size() << "):\n";
            for (const auto& info : all) {
                os << "  " << std::left << std::setw(20) << info.name
                   << " = " << std::setw(7) << FormatValue(info)
                   << " [" << info.minValue << ".." << info.maxValue << "]  "
                   << info.description << "\n";
            }
            outResponse = os.str();
            if (!outResponse.empty() && outResponse.back() == '\n') outResponse.pop_back();
            return true;
        }
        if (arg1Low == "reset") {
            ResetAll();
            outResponse = "Reset all console variables to default values.";
            return true;
        }
        outResponse = "Usage: cvar list | cvar reset";
        return true;
    }

    if (cmdLow == "scalability") {
        if (arg1Low.empty()) {
            const int cur = GetInt("r.scalability", 2);
            outResponse = "r.scalability = " + std::to_string(cur) + " (" + ScalabilityPresetName(cur) + ")";
            return true;
        }
        int lvl = -1;
        if (arg1Low == "low" || arg1Low == "0") lvl = 0;
        else if (arg1Low == "medium" || arg1Low == "med" || arg1Low == "1") lvl = 1;
        else if (arg1Low == "high" || arg1Low == "2") lvl = 2;
        else if (arg1Low == "epic" || arg1Low == "3") lvl = 3;
        else if (arg1Low == "cinematic" || arg1Low == "cine" || arg1Low == "4") lvl = 4;
        ApplyScalabilityPreset(lvl, &outResponse);
        return true;
    }

    if (cmdLow == "stat") {
        const std::string kind = arg1Low.empty() ? "fps" : arg1Low;
        StatProvider provider;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            provider = statProvider_;
        }
        if (provider) {
            outResponse = provider(kind);
            if (outResponse.empty()) {
                outResponse = "Unknown stat group '" + kind + "'. Try: stat fps, stat unit, stat scene";
            }
        } else {
            outResponse = "No live stat provider attached (stat " + kind + ").";
        }
        return true;
    }

    // Check if first token matches a registered CVar
    if (Has(cmdLow)) {
        if (arg1.empty()) {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto& info = vars_.at(cmdLow);
            outResponse = info.name + " = " + FormatValue(info) + "  (" + info.description + ")";
            return true;
        }
        float val = 0.0f;
        if (!ParseBoolOrFloat(arg1, val)) {
            outResponse = "Invalid value '" + arg1 + "' for " + cmd;
            return true;
        }
        if (cmdLow == "r.scalability") {
            ApplyScalabilityPreset(static_cast<int>(std::lround(val)), &outResponse);
            return true;
        }
        SetFloat(cmdLow, val, &outResponse);
        return true;
    }

    return false;
}

} // namespace Pi
