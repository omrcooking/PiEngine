#include "Core/Blueprint.hpp"
#include "Core/PakVfs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <unordered_set>

namespace Pi {

namespace {

// -----------------------------------------------------------------------------
// Minimal Self-Contained JSON Writer / Parser (zero external dependencies)
// -----------------------------------------------------------------------------
std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

std::string LuaEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "\\%03u", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

struct JsonVal {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JsonVal> arr;
    std::vector<std::pair<std::string, JsonVal>> obj;

    const JsonVal* Find(const char* key) const {
        if (kind != Kind::Object) return nullptr;
        for (const auto& kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    std::string Str(const char* key, const std::string& def = {}) const {
        const JsonVal* v = Find(key);
        return (v && v->kind == Kind::String) ? v->s : def;
    }
    double Num(const char* key, double def = 0.0) const {
        const JsonVal* v = Find(key);
        return (v && v->kind == Kind::Number) ? v->n : def;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src) {}

    bool Parse(JsonVal& out, std::string& err) {
        SkipWs();
        if (!ParseValue(out, err)) return false;
        SkipWs();
        return true;
    }

private:
    const std::string& s_;
    size_t i_ = 0;

    void SkipWs() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }

    bool ParseString(std::string& out, std::string& err) {
        if (i_ >= s_.size() || s_[i_] != '"') {
            err = "Expected string quote";
            return false;
        }
        ++i_;
        out.clear();
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i_ >= s_.size()) { err = "Truncated escape"; return false; }
                char e = s_[i_++];
                switch (e) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u':
                    if (i_ + 4 <= s_.size()) {
                        unsigned code = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = s_[i_++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= (h - '0');
                            else if (h >= 'a' && h <= 'f') code |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= (h - 'A' + 10);
                        }
                        if (code < 0x80) out.push_back(static_cast<char>(code));
                        else out.push_back('?');
                    }
                    break;
                default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool ParseValue(JsonVal& out, std::string& err) {
        SkipWs();
        if (i_ >= s_.size()) { err = "Unexpected EOF"; return false; }
        char c = s_[i_];
        if (c == '"') {
            out.kind = JsonVal::Kind::String;
            return ParseString(out.s, err);
        }
        if (c == '{') {
            ++i_;
            out.kind = JsonVal::Kind::Object;
            SkipWs();
            if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
            while (i_ < s_.size()) {
                SkipWs();
                std::string k;
                if (!ParseString(k, err)) return false;
                SkipWs();
                if (i_ >= s_.size() || s_[i_] != ':') { err = "Expected ':'"; return false; }
                ++i_;
                JsonVal val;
                if (!ParseValue(val, err)) return false;
                out.obj.emplace_back(std::move(k), std::move(val));
                SkipWs();
                if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
                if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
                err = "Expected ',' or '}'";
                return false;
            }
            err = "Unterminated object";
            return false;
        }
        if (c == '[') {
            ++i_;
            out.kind = JsonVal::Kind::Array;
            SkipWs();
            if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
            while (i_ < s_.size()) {
                JsonVal val;
                if (!ParseValue(val, err)) return false;
                out.arr.push_back(std::move(val));
                SkipWs();
                if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
                if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
                err = "Expected ',' or ']'";
                return false;
            }
            err = "Unterminated array";
            return false;
        }
        if (s_.compare(i_, 4, "true") == 0) { i_ += 4; out.kind = JsonVal::Kind::Bool; out.b = true; return true; }
        if (s_.compare(i_, 5, "false") == 0) { i_ += 5; out.kind = JsonVal::Kind::Bool; out.b = false; return true; }
        if (s_.compare(i_, 4, "null") == 0) { i_ += 4; out.kind = JsonVal::Kind::Null; return true; }
        const char* start = s_.c_str() + i_;
        char* endPtr = nullptr;
        double num = std::strtod(start, &endPtr);
        if (endPtr == start) { err = "Invalid JSON token"; return false; }
        i_ = static_cast<size_t>(endPtr - s_.c_str());
        out.kind = JsonVal::Kind::Number;
        out.n = num;
        return true;
    }
};

BlueprintPinType ParsePinType(const std::string& name) {
    if (name == "Exec") return BlueprintPinType::Exec;
    if (name == "Bool") return BlueprintPinType::Bool;
    if (name == "String") return BlueprintPinType::String;
    if (name == "Vec3") return BlueprintPinType::Vec3;
    return BlueprintPinType::Float;
}

std::string ParseVec3Components(const std::string& s, float& x, float& y, float& z) {
    x = y = z = 0.0f;
    std::string normalized = s;
    std::replace(normalized.begin(), normalized.end(), ',', ' ');
    std::istringstream iss(normalized);
    iss >> x >> y >> z;
    std::ostringstream oss;
    oss << x << ", " << y << ", " << z;
    return oss.str();
}

std::string LiteralLua(BlueprintPinType t, const std::string& raw) {
    switch (t) {
    case BlueprintPinType::Bool:
        return (raw == "true" || raw == "1" || raw == "True") ? "true" : "false";
    case BlueprintPinType::Float: {
        char* end = nullptr;
        const double v = std::strtod(raw.c_str(), &end);
        if (end == raw.c_str() || !std::isfinite(v)) return "0.0";
        std::ostringstream oss;
        oss << v;
        return oss.str();
    }
    case BlueprintPinType::String:
        return "\"" + LuaEscape(raw) + "\"";
    case BlueprintPinType::Vec3: {
        float x = 0, y = 0, z = 0;
        ParseVec3Components(raw, x, y, z);
        std::ostringstream oss;
        oss << "{" << x << ", " << y << ", " << z << "}";
        return oss.str();
    }
    default:
        return "nil";
    }
}

[[maybe_unused]] std::string SanitizeLuaIdent(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name) {
        if (std::isalnum(c) || c == '_') out.push_back(static_cast<char>(c));
        else out.push_back('_');
    }
    if (out.empty()) return "var";
    if (std::isdigit(static_cast<unsigned char>(out[0]))) out = "_" + out;
    return out;
}

// -----------------------------------------------------------------------------
// Node Helpers
// -----------------------------------------------------------------------------
BlueprintPinDef InPin(const char* name, BlueprintPinType t, const char* def = "") {
    return {name, t, BlueprintPinDir::Input, def};
}
BlueprintPinDef OutPin(const char* name, BlueprintPinType t) {
    return {name, t, BlueprintPinDir::Output, ""};
}

constexpr uint32_t kColEvent     = 0xB83242u;
constexpr uint32_t kColFlow      = 0x4B5872u;
constexpr uint32_t kColTransform = 0x3975D6u;
constexpr uint32_t kColPhysics   = 0x2B9E8Fu;
constexpr uint32_t kColInput     = 0x7E57C2u;
constexpr uint32_t kColMath      = 0x388E5Cu;
constexpr uint32_t kColVar       = 0xC88A2Bu;
constexpr uint32_t kColEngine    = 0xD96B2Bu;

} // namespace

const std::vector<BlueprintNodeDef>& BlueprintGraph::NodeRegistry() {
    static const std::vector<BlueprintNodeDef> kRegistry = {
        // --- Events ---
        {"Event.BeginPlay", "Event BeginPlay", "Events", kColEvent, false, {
            OutPin("Exec", BlueprintPinType::Exec),
            OutPin("Self", BlueprintPinType::String),
        }},
        {"Event.Tick", "Event Tick", "Events", kColEvent, false, {
            OutPin("Exec", BlueprintPinType::Exec),
            OutPin("DeltaTime", BlueprintPinType::Float),
            OutPin("Self", BlueprintPinType::String),
        }},
        {"Event.KeyPressed", "On Key Pressed", "Events", kColEvent, false, {
            InPin("Key", BlueprintPinType::String, "Space"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Event.KeyHeld", "On Key Held", "Events", kColEvent, false, {
            InPin("Key", BlueprintPinType::String, "W"),
            OutPin("Exec", BlueprintPinType::Exec),
            OutPin("DeltaTime", BlueprintPinType::Float),
        }},

        // --- Flow Control ---
        {"Flow.Branch", "Branch (If)", "Flow", kColFlow, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Condition", BlueprintPinType::Bool, "true"),
            OutPin("True", BlueprintPinType::Exec),
            OutPin("False", BlueprintPinType::Exec),
        }},
        {"Flow.Sequence", "Sequence", "Flow", kColFlow, false, {
            InPin("Exec", BlueprintPinType::Exec),
            OutPin("Then 0", BlueprintPinType::Exec),
            OutPin("Then 1", BlueprintPinType::Exec),
            OutPin("Then 2", BlueprintPinType::Exec),
        }},
        {"Flow.Delay", "Delay", "Flow", kColFlow, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Seconds", BlueprintPinType::Float, "1.0"),
            OutPin("Completed", BlueprintPinType::Exec),
        }},
        {"Flow.DoOnce", "Do Once", "Flow", kColFlow, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Reset", BlueprintPinType::Exec),
            OutPin("Completed", BlueprintPinType::Exec),
        }},
        {"Flow.FlipFlop", "Flip Flop", "Flow", kColFlow, false, {
            InPin("Exec", BlueprintPinType::Exec),
            OutPin("A", BlueprintPinType::Exec),
            OutPin("B", BlueprintPinType::Exec),
            OutPin("IsA", BlueprintPinType::Bool),
        }},
        {"Flow.ForLoop", "For Loop", "Flow", kColFlow, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Start", BlueprintPinType::Float, "0"),
            InPin("End", BlueprintPinType::Float, "4"),
            OutPin("Body", BlueprintPinType::Exec),
            OutPin("Index", BlueprintPinType::Float),
            OutPin("Completed", BlueprintPinType::Exec),
        }},
        {"Flow.Gate", "Gate", "Flow", kColFlow, false, {
            InPin("Enter", BlueprintPinType::Exec),
            InPin("Open", BlueprintPinType::Exec),
            InPin("Close", BlueprintPinType::Exec),
            InPin("StartOpen", BlueprintPinType::Bool, "true"),
            OutPin("Exit", BlueprintPinType::Exec),
        }},

        // --- Transform & Entity ---
        {"Entity.GetSelf", "Get Self Name", "Transform", kColTransform, true, {
            OutPin("Name", BlueprintPinType::String),
        }},
        {"Transform.GetPosition", "Get Position", "Transform", kColTransform, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("Pos", BlueprintPinType::Vec3),
        }},
        {"Transform.SetPosition", "Set Position", "Transform", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Pos", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Transform.AddPosition", "Add Position", "Transform", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Delta", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Transform.GetRotation", "Get Rotation", "Transform", kColTransform, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("Rot", BlueprintPinType::Vec3),
        }},
        {"Transform.SetRotation", "Set Rotation", "Transform", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Rot", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Transform.AddRotation", "Add Rotation", "Transform", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Delta", BlueprintPinType::Vec3, "0, 45, 0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Transform.SetScale", "Set Scale", "Transform", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Scale", BlueprintPinType::Vec3, "1, 1, 1"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Entity.SetVisible", "Set Visible", "Transform", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Visible", BlueprintPinType::Bool, "true"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Entity.SetColor", "Set Color", "Transform", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Color", BlueprintPinType::Vec3, "1, 0.3, 0.2"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},

        // --- Physics & Vehicle ---
        {"Physics.GetVelocity", "Get Velocity", "Physics", kColPhysics, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("Velocity", BlueprintPinType::Vec3),
        }},
        {"Physics.SetVelocity", "Set Velocity", "Physics", kColPhysics, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Velocity", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Physics.AddImpulse", "Add Impulse", "Physics", kColPhysics, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Impulse", BlueprintPinType::Vec3, "0, 8, 0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Physics.AddForce", "Add Force", "Physics", kColPhysics, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Force", BlueprintPinType::Vec3, "0, 0, 200"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Vehicle.SetInput", "Vehicle Drive", "Physics", kColPhysics, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Throttle", BlueprintPinType::Float, "0"),
            InPin("Brake", BlueprintPinType::Float, "0"),
            InPin("Steer", BlueprintPinType::Float, "0"),
            InPin("Handbrake", BlueprintPinType::Bool, "false"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Vehicle.GetTelemetry", "Vehicle Telemetry", "Physics", kColPhysics, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("SpeedKmh", BlueprintPinType::Float),
            OutPin("RPM", BlueprintPinType::Float),
            OutPin("Gear", BlueprintPinType::Float),
        }},

        // --- Input ---
        {"Input.IsKeyDown", "Is Key Down", "Input", kColInput, true, {
            InPin("Key", BlueprintPinType::String, "W"),
            OutPin("Down", BlueprintPinType::Bool),
        }},
        {"Input.WasKeyPressed", "Was Key Pressed", "Input", kColInput, true, {
            InPin("Key", BlueprintPinType::String, "Space"),
            OutPin("Pressed", BlueprintPinType::Bool),
        }},
        {"Input.GetAxes", "Get Vehicle Axes", "Input", kColInput, true, {
            OutPin("Throttle", BlueprintPinType::Float),
            OutPin("Brake", BlueprintPinType::Float),
            OutPin("Steer", BlueprintPinType::Float),
        }},

        // --- Math & Logic ---
        {"Const.Float", "Float", "Math", kColMath, true, {
            InPin("Value", BlueprintPinType::Float, "1.0"),
            OutPin("Out", BlueprintPinType::Float),
        }},
        {"Const.Bool", "Bool", "Math", kColMath, true, {
            InPin("Value", BlueprintPinType::Bool, "true"),
            OutPin("Out", BlueprintPinType::Bool),
        }},
        {"Const.String", "String", "Math", kColMath, true, {
            InPin("Value", BlueprintPinType::String, "Hello"),
            OutPin("Out", BlueprintPinType::String),
        }},
        {"Vec3.Make", "Make Vec3", "Math", kColMath, true, {
            InPin("X", BlueprintPinType::Float, "0"),
            InPin("Y", BlueprintPinType::Float, "0"),
            InPin("Z", BlueprintPinType::Float, "0"),
            OutPin("Vec3", BlueprintPinType::Vec3),
        }},
        {"Vec3.Break", "Break Vec3", "Math", kColMath, true, {
            InPin("Vec3", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("X", BlueprintPinType::Float),
            OutPin("Y", BlueprintPinType::Float),
            OutPin("Z", BlueprintPinType::Float),
        }},
        {"Math.Add", "Add (A + B)", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Float, "0"),
            InPin("B", BlueprintPinType::Float, "0"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.Sub", "Subtract (A - B)", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Float, "0"),
            InPin("B", BlueprintPinType::Float, "0"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.Mul", "Multiply (A * B)", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Float, "1"),
            InPin("B", BlueprintPinType::Float, "1"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.Div", "Divide (A / B)", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Float, "1"),
            InPin("B", BlueprintPinType::Float, "1"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.Clamp", "Clamp", "Math", kColMath, true, {
            InPin("Value", BlueprintPinType::Float, "0"),
            InPin("Min", BlueprintPinType::Float, "0"),
            InPin("Max", BlueprintPinType::Float, "1"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.Lerp", "Lerp", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Float, "0"),
            InPin("B", BlueprintPinType::Float, "1"),
            InPin("Alpha", BlueprintPinType::Float, "0.5"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.Sin", "Sin (rad)", "Math", kColMath, true, {
            InPin("X", BlueprintPinType::Float, "0"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.Cos", "Cos (rad)", "Math", kColMath, true, {
            InPin("X", BlueprintPinType::Float, "0"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Math.RandomRange", "Random Range", "Math", kColMath, true, {
            InPin("Min", BlueprintPinType::Float, "0"),
            InPin("Max", BlueprintPinType::Float, "1"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Vec3.Add", "Vec3 Add", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Vec3, "0, 0, 0"),
            InPin("B", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("Result", BlueprintPinType::Vec3),
        }},
        {"Vec3.Scale", "Vec3 Scale", "Math", kColMath, true, {
            InPin("V", BlueprintPinType::Vec3, "0, 0, 0"),
            InPin("S", BlueprintPinType::Float, "1"),
            OutPin("Result", BlueprintPinType::Vec3),
        }},
        {"Vec3.Distance", "Vec3 Distance", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Vec3, "0, 0, 0"),
            InPin("B", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("Dist", BlueprintPinType::Float),
        }},
        {"Logic.Compare", "Compare (A op B)", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Float, "0"),
            InPin("Op", BlueprintPinType::String, ">"),
            InPin("B", BlueprintPinType::Float, "0"),
            OutPin("Result", BlueprintPinType::Bool),
        }},
        {"Logic.And", "AND", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Bool, "true"),
            InPin("B", BlueprintPinType::Bool, "true"),
            OutPin("Result", BlueprintPinType::Bool),
        }},
        {"Logic.Or", "OR", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Bool, "false"),
            InPin("B", BlueprintPinType::Bool, "false"),
            OutPin("Result", BlueprintPinType::Bool),
        }},
        {"Logic.Not", "NOT", "Math", kColMath, true, {
            InPin("A", BlueprintPinType::Bool, "false"),
            OutPin("Result", BlueprintPinType::Bool),
        }},

        // --- Variables ---
        {"Var.Get", "Get Variable", "Variables", kColVar, true, {
            OutPin("Value", BlueprintPinType::Float),
        }},
        {"Var.Set", "Set Variable", "Variables", kColVar, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Value", BlueprintPinType::Float, "0"),
            OutPin("Exec", BlueprintPinType::Exec),
            OutPin("Value", BlueprintPinType::Float),
        }},

        // --- Engine / FX / HUD / Audio / Scene ---
        {"Debug.Print", "Print Log", "Engine", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Message", BlueprintPinType::String, "Hello from Blueprint!"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Audio.PlayTone", "Play Tone", "Engine", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("FreqHz", BlueprintPinType::Float, "440"),
            InPin("DurationMs", BlueprintPinType::Float, "220"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"FX.EmitParticle", "Emit Particle", "Engine", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Position", BlueprintPinType::Vec3, "0, 1, 0"),
            InPin("Velocity", BlueprintPinType::Vec3, "0, 4, 0"),
            InPin("Color", BlueprintPinType::Vec3, "1, 0.55, 0.15"),
            InPin("Size", BlueprintPinType::Float, "0.35"),
            InPin("LifeSec", BlueprintPinType::Float, "0.6"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"FX.ParciBurst", "Parci Burst", "Engine", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Count", BlueprintPinType::Float, "24"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"HUD.DrawText", "HUD Draw Text", "Engine", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Text", BlueprintPinType::String, "Pi Engine"),
            InPin("X", BlueprintPinType::Float, "24"),
            InPin("Y", BlueprintPinType::Float, "24"),
            InPin("Scale", BlueprintPinType::Float, "1.0"),
            InPin("Color", BlueprintPinType::Vec3, "1, 1, 1"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Scene.Load", "Load Scene", "Engine", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Path", BlueprintPinType::String, "Data/Scenes/Main.piscene"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Weather.SetRain", "Set Rain", "Engine", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Amount", BlueprintPinType::Float, "0.6"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"String.FromFloat", "Float to String", "Engine", kColEngine, true, {
            InPin("Value", BlueprintPinType::Float, "0"),
            OutPin("Text", BlueprintPinType::String),
        }},
        {"String.Concat", "Concat Strings", "Engine", kColEngine, true, {
            InPin("A", BlueprintPinType::String, ""),
            InPin("B", BlueprintPinType::String, ""),
            OutPin("Result", BlueprintPinType::String),
        }},
        // --- Hierarchy, Prefabs, Materials, Animation & Time ---
        {"Hierarchy.SetParent", "Set Parent", "Hierarchy", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Child", BlueprintPinType::String, ""),
            InPin("Parent", BlueprintPinType::String, ""),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Hierarchy.GetParent", "Get Parent", "Hierarchy", kColTransform, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("Parent", BlueprintPinType::String),
        }},
        {"Hierarchy.GetWorldPosition", "Get World Position", "Hierarchy", kColTransform, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("Pos", BlueprintPinType::Vec3),
        }},
        {"Hierarchy.SetTag", "Set Tag", "Hierarchy", kColTransform, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Tag", BlueprintPinType::String, ""),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Hierarchy.GetTag", "Get Tag", "Hierarchy", kColTransform, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("Tag", BlueprintPinType::String),
        }},
        {"Hierarchy.SpawnPrefab", "Spawn Prefab", "Hierarchy", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("PrefabPath", BlueprintPinType::String, ""),
            InPin("Position", BlueprintPinType::Vec3, "0, 0, 0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Material.ApplyAsset", "Apply Material (.pimat)", "Rendering", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("MaterialPath", BlueprintPinType::String, ""),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Animation.Play", "Play Animation", "Animation", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("ClipPath", BlueprintPinType::String, ""),
            InPin("Loop", BlueprintPinType::Bool, "true"),
            InPin("Speed", BlueprintPinType::Float, "1.0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Animation.Pause", "Pause Animation", "Animation", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Spline.Evaluate", "Evaluate Spline", "Spline", kColEngine, true, {
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("T", BlueprintPinType::Float, "0"),
            OutPin("Position", BlueprintPinType::Vec3),
        }},
        {"Spline.SetSpeed", "Set Spline Speed", "Spline", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Entity", BlueprintPinType::String, ""),
            InPin("Speed", BlueprintPinType::Float, "4.0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Navigation.GetNextPoint", "Get Next Nav Point", "Navigation", kColEngine, true, {
            InPin("StartX", BlueprintPinType::Float, "0"),
            InPin("StartZ", BlueprintPinType::Float, "0"),
            InPin("GoalX", BlueprintPinType::Float, "0"),
            InPin("GoalZ", BlueprintPinType::Float, "0"),
            OutPin("NextPoint", BlueprintPinType::Vec3),
        }},
        {"Camera.Shake", "Camera Shake", "Camera", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Intensity", BlueprintPinType::Float, "0.5"),
            InPin("Duration", BlueprintPinType::Float, "0.45"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Time.SetTimeOfDay", "Set Time of Day", "Time", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Hours", BlueprintPinType::Float, "12.0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Time.GetTimeOfDay", "Get Time of Day", "Time", kColEvent, true, {
            OutPin("Hours", BlueprintPinType::Float),
        }},
        {"UI.SetText", "UI Set Text", "UI", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Target", BlueprintPinType::String, ""),
            InPin("Text", BlueprintPinType::String, "Hello"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"UI.SetValue", "UI Set Value", "UI", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Target", BlueprintPinType::String, ""),
            InPin("Value", BlueprintPinType::Float, "0.75"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Save.Write", "Save Write Slot", "SaveGame", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Slot", BlueprintPinType::String, "slot1"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Save.Load", "Save Load Slot", "SaveGame", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Slot", BlueprintPinType::String, "slot1"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Save.SetNumber", "Save Set Number", "SaveGame", kColEngine, false, {
            InPin("Exec", BlueprintPinType::Exec),
            InPin("Key", BlueprintPinType::String, "score"),
            InPin("Value", BlueprintPinType::Float, "0"),
            OutPin("Exec", BlueprintPinType::Exec),
        }},
        {"Save.GetNumber", "Save Get Number", "SaveGame", kColEvent, true, {
            InPin("Key", BlueprintPinType::String, "score"),
            InPin("Default", BlueprintPinType::Float, "0"),
            OutPin("Value", BlueprintPinType::Float),
        }},
        {"Math.SinWave", "Sin Wave", "Math", kColMath, true, {
            InPin("Time", BlueprintPinType::Float, "0"),
            InPin("Frequency", BlueprintPinType::Float, "2.0"),
            InPin("Amplitude", BlueprintPinType::Float, "1.0"),
            OutPin("Value", BlueprintPinType::Float),
        }},
        {"Math.Abs", "Abs", "Math", kColMath, true, {
            InPin("X", BlueprintPinType::Float, "0"),
            OutPin("Result", BlueprintPinType::Float),
        }},
        {"Time.GetElapsed", "Get Elapsed Time", "Time", kColEvent, true, {
            OutPin("Seconds", BlueprintPinType::Float),
        }},
    };
    return kRegistry;
}

const BlueprintNodeDef* BlueprintGraph::FindNodeDef(const std::string& typeId) {
    for (const auto& d : NodeRegistry()) {
        if (d.typeId == typeId) return &d;
    }
    return nullptr;
}

bool BlueprintGraph::ArePinTypesCompatible(BlueprintPinType outType, BlueprintPinType inType) {
    if (outType == inType) return true;
    if (outType == BlueprintPinType::Exec || inType == BlueprintPinType::Exec) return false;
    if (inType == BlueprintPinType::String) return true; // Auto-stringify
    return false;
}

BlueprintGraph BlueprintGraph::CreateStarterGraph(const std::string& bpName) {
    BlueprintGraph g;
    g.name = bpName.empty() ? "NewBlueprint" : bpName;
    return g;
}

BlueprintNode* BlueprintGraph::FindNode(uint32_t id) {
    for (auto& n : nodes) if (n.id == id) return &n;
    return nullptr;
}

const BlueprintNode* BlueprintGraph::FindNode(uint32_t id) const {
    for (const auto& n : nodes) if (n.id == id) return &n;
    return nullptr;
}

const BlueprintVariable* BlueprintGraph::FindVariable(const std::string& varName) const {
    for (const auto& v : variables) if (v.name == varName) return &v;
    return nullptr;
}

std::vector<BlueprintPinDef> BlueprintGraph::ResolvePins(const BlueprintNode& node) const {
    const BlueprintNodeDef* def = FindNodeDef(node.typeId);
    if (!def) return {};
    std::vector<BlueprintPinDef> pins = def->pins;
    if ((node.typeId == "Var.Get" || node.typeId == "Var.Set") && !node.variableName.empty()) {
        if (const BlueprintVariable* v = FindVariable(node.variableName)) {
            for (auto& p : pins) {
                if (p.name == "Value") {
                    p.type = v->type;
                    if (p.dir == BlueprintPinDir::Input) p.defaultValue = v->defaultValue;
                }
            }
        }
    }
    return pins;
}

uint32_t BlueprintGraph::AddNode(const std::string& typeId, float x, float y, const std::string& varName) {
    const BlueprintNodeDef* def = FindNodeDef(typeId);
    if (!def) return 0;
    BlueprintNode n;
    n.id = nextNodeId++;
    n.typeId = typeId;
    n.x = x;
    n.y = y;
    n.variableName = varName;
    for (const auto& p : ResolvePins(n)) {
        if (p.dir == BlueprintPinDir::Input && p.type != BlueprintPinType::Exec) {
            n.pinDefaults[p.name] = p.defaultValue;
        }
    }
    nodes.push_back(std::move(n));
    return nodes.back().id;
}

void BlueprintGraph::RemoveNode(uint32_t nodeId) {
    nodes.erase(std::remove_if(nodes.begin(), nodes.end(), [nodeId](const BlueprintNode& n) {
        return n.id == nodeId;
    }), nodes.end());
    links.erase(std::remove_if(links.begin(), links.end(), [nodeId](const BlueprintLink& l) {
        return l.fromNode == nodeId || l.toNode == nodeId;
    }), links.end());
}

bool BlueprintGraph::AddLink(uint32_t fromNode, const std::string& fromPin, uint32_t toNode, const std::string& toPin, std::string* outErr) {
    if (fromNode == toNode) {
        if (outErr) *outErr = "Cannot connect a node to itself.";
        return false;
    }
    const BlueprintNode* na = FindNode(fromNode);
    const BlueprintNode* nb = FindNode(toNode);
    if (!na || !nb) {
        if (outErr) *outErr = "Missing source or target node.";
        return false;
    }
    const auto pinsA = ResolvePins(*na);
    const auto pinsB = ResolvePins(*nb);
    const BlueprintPinDef* pa = nullptr;
    const BlueprintPinDef* pb = nullptr;
    for (const auto& p : pinsA) if (p.name == fromPin && p.dir == BlueprintPinDir::Output) { pa = &p; break; }
    for (const auto& p : pinsB) if (p.name == toPin && p.dir == BlueprintPinDir::Input) { pb = &p; break; }
    if (!pa || !pb) {
        if (outErr) *outErr = "Invalid pin direction or name.";
        return false;
    }
    if (!ArePinTypesCompatible(pa->type, pb->type)) {
        if (outErr) *outErr = "Incompatible pin types.";
        return false;
    }
    if (pa->type == BlueprintPinType::Exec) {
        links.erase(std::remove_if(links.begin(), links.end(), [&](const BlueprintLink& l) {
            return l.fromNode == fromNode && l.fromPin == fromPin;
        }), links.end());
    } else {
        links.erase(std::remove_if(links.begin(), links.end(), [&](const BlueprintLink& l) {
            return l.toNode == toNode && l.toPin == toPin;
        }), links.end());
    }
    for (const auto& l : links) {
        if (l.fromNode == fromNode && l.fromPin == fromPin && l.toNode == toNode && l.toPin == toPin) {
            return true;
        }
    }
    links.push_back({nextLinkId++, fromNode, fromPin, toNode, toPin});
    return true;
}

void BlueprintGraph::RemoveLink(uint32_t linkId) {
    links.erase(std::remove_if(links.begin(), links.end(), [linkId](const BlueprintLink& l) {
        return l.id == linkId;
    }), links.end());
}

void BlueprintGraph::BreakPinLinks(uint32_t nodeId, const std::string& pinName) {
    links.erase(std::remove_if(links.begin(), links.end(), [&](const BlueprintLink& l) {
        return (l.fromNode == nodeId && l.fromPin == pinName) || (l.toNode == nodeId && l.toPin == pinName);
    }), links.end());
}

std::string BlueprintGraph::SaveToJson() const {
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"format\": \"piblueprint\",\n";
    oss << "  \"version\": 1,\n";
    oss << "  \"name\": \"" << JsonEscape(name) << "\",\n";
    oss << "  \"nextNodeId\": " << nextNodeId << ",\n";
    oss << "  \"nextLinkId\": " << nextLinkId << ",\n";
    oss << "  \"variables\": [\n";
    for (size_t i = 0; i < variables.size(); ++i) {
        const auto& v = variables[i];
        oss << "    {\"name\": \"" << JsonEscape(v.name) << "\", \"type\": \"" << BlueprintPinTypeName(v.type)
            << "\", \"default\": \"" << JsonEscape(v.defaultValue) << "\"}" << (i + 1 < variables.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";
    oss << "  \"nodes\": [\n";
    for (size_t i = 0; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        oss << "    {\"id\": " << n.id << ", \"type\": \"" << JsonEscape(n.typeId)
            << "\", \"x\": " << n.x << ", \"y\": " << n.y;
        if (!n.variableName.empty()) {
            oss << ", \"var\": \"" << JsonEscape(n.variableName) << "\"";
        }
        oss << ", \"defaults\": {";
        size_t di = 0;
        for (const auto& kv : n.pinDefaults) {
            if (di++ > 0) oss << ", ";
            oss << "\"" << JsonEscape(kv.first) << "\": \"" << JsonEscape(kv.second) << "\"";
        }
        oss << "}}" << (i + 1 < nodes.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";
    oss << "  \"links\": [\n";
    for (size_t i = 0; i < links.size(); ++i) {
        const auto& l = links[i];
        oss << "    {\"id\": " << l.id << ", \"fromNode\": " << l.fromNode
            << ", \"fromPin\": \"" << JsonEscape(l.fromPin) << "\", \"toNode\": " << l.toNode
            << ", \"toPin\": \"" << JsonEscape(l.toPin) << "\"}" << (i + 1 < links.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}\n";
    return oss.str();
}

bool BlueprintGraph::LoadFromJson(const std::string& json, std::string& outError) {
    JsonVal root;
    JsonParser parser(json);
    if (!parser.Parse(root, outError) || root.kind != JsonVal::Kind::Object) {
        if (outError.empty()) outError = "Blueprint JSON root must be an object.";
        return false;
    }

    *this = BlueprintGraph{};
    name = root.Str("name", "Blueprint");
    nextNodeId = std::max(1u, static_cast<uint32_t>(root.Num("nextNodeId", 1)));
    nextLinkId = std::max(1u, static_cast<uint32_t>(root.Num("nextLinkId", 1)));

    if (const JsonVal* vars = root.Find("variables"); vars && vars->kind == JsonVal::Kind::Array) {
        for (const auto& v : vars->arr) {
            if (v.kind != JsonVal::Kind::Object) continue;
            BlueprintVariable bv;
            bv.name = v.Str("name");
            bv.type = ParsePinType(v.Str("type", "Float"));
            bv.defaultValue = v.Str("default", "0");
            if (!bv.name.empty()) variables.push_back(std::move(bv));
        }
    }
    if (const JsonVal* ns = root.Find("nodes"); ns && ns->kind == JsonVal::Kind::Array) {
        for (const auto& nv : ns->arr) {
            if (nv.kind != JsonVal::Kind::Object) continue;
            BlueprintNode n;
            n.id = static_cast<uint32_t>(nv.Num("id", 0));
            n.typeId = nv.Str("type");
            n.x = static_cast<float>(nv.Num("x", 0));
            n.y = static_cast<float>(nv.Num("y", 0));
            n.variableName = nv.Str("var");
            if (const JsonVal* defs = nv.Find("defaults"); defs && defs->kind == JsonVal::Kind::Object) {
                for (const auto& kv : defs->obj) {
                    if (kv.second.kind == JsonVal::Kind::String) n.pinDefaults[kv.first] = kv.second.s;
                }
            }
            if (n.id > 0 && !n.typeId.empty()) {
                nextNodeId = std::max(nextNodeId, n.id + 1);
                nodes.push_back(std::move(n));
            }
        }
    }
    if (const JsonVal* ls = root.Find("links"); ls && ls->kind == JsonVal::Kind::Array) {
        for (const auto& lv : ls->arr) {
            if (lv.kind != JsonVal::Kind::Object) continue;
            BlueprintLink l;
            l.id = static_cast<uint32_t>(lv.Num("id", 0));
            l.fromNode = static_cast<uint32_t>(lv.Num("fromNode", 0));
            l.fromPin = lv.Str("fromPin");
            l.toNode = static_cast<uint32_t>(lv.Num("toNode", 0));
            l.toPin = lv.Str("toPin");
            if (l.id > 0 && l.fromNode > 0 && l.toNode > 0) {
                nextLinkId = std::max(nextLinkId, l.id + 1);
                links.push_back(std::move(l));
            }
        }
    }
    return true;
}

bool BlueprintGraph::SaveToFile(const std::string& path, std::string& outError) const {
    const std::string json = SaveToJson();
    std::ofstream out(
        std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(path.data()), path.size())),
        std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Could not write blueprint file: " + path;
        return false;
    }
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    return true;
}

bool BlueprintGraph::LoadFromFileOrPak(const std::string& path, std::string& outError) {
    std::string text;
    if (!PakVfs::ReadTextOrDisk(path, text, outError)) {
        return false;
    }
    return LoadFromJson(text, outError);
}

// -----------------------------------------------------------------------------
// Real Blueprint -> Lua 5.4 Compiler
// -----------------------------------------------------------------------------
BlueprintCompileResult BlueprintGraph::CompileToLua() const {
    BlueprintCompileResult res;

    auto findIncomingLink = [&](uint32_t nodeId, const std::string& pinName) -> const BlueprintLink* {
        for (const auto& l : links) {
            if (l.toNode == nodeId && l.toPin == pinName) return &l;
        }
        return nullptr;
    };
    auto findOutgoingLink = [&](uint32_t nodeId, const std::string& pinName) -> const BlueprintLink* {
        for (const auto& l : links) {
            if (l.fromNode == nodeId && l.fromPin == pinName) return &l;
        }
        return nullptr;
    };

    auto pinTypeOf = [&](const BlueprintNode& n, const std::string& pinName, BlueprintPinDir dir) -> BlueprintPinType {
        for (const auto& p : ResolvePins(n)) {
            if (p.name == pinName && p.dir == dir) return p.type;
        }
        return BlueprintPinType::Float;
    };

    auto rawDefault = [&](const BlueprintNode& n, const std::string& pinName) -> std::string {
        auto it = n.pinDefaults.find(pinName);
        if (it != n.pinDefaults.end()) return it->second;
        for (const auto& p : ResolvePins(n)) {
            if (p.name == pinName && p.dir == BlueprintPinDir::Input) return p.defaultValue;
        }
        return {};
    };

    std::unordered_set<uint32_t> evalStack;
    std::function<std::string(uint32_t, const std::string&, BlueprintPinType)> evalInput;
    std::function<std::string(uint32_t, const std::string&)> evalOutput;

    auto targetEntityExpr = [&](const BlueprintNode& n) -> std::string {
        if (findIncomingLink(n.id, "Entity")) {
            return "((function(v) return (v and v ~= '') and v or _self end)(" +
                   evalInput(n.id, "Entity", BlueprintPinType::String) + "))";
        }
        const std::string def = rawDefault(n, "Entity");
        return def.empty() ? "_self" : ("\"" + LuaEscape(def) + "\"");
    };

    evalOutput = [&](uint32_t nodeId, const std::string& outPin) -> std::string {
        const BlueprintNode* n = FindNode(nodeId);
        if (!n) return "0";
        if (evalStack.count(nodeId)) {
            res.errors.push_back("Cyclic data dependency detected at node #" + std::to_string(nodeId) + " (" + n->typeId + ").");
            return "0";
        }
        evalStack.insert(nodeId);
        auto popGuard = [&]() { evalStack.erase(nodeId); };

        const std::string& t = n->typeId;
        std::string out = "0";
        if (t == "Event.BeginPlay") {
            out = "_self";
        } else if (t == "Event.Tick") {
            out = (outPin == "DeltaTime") ? "_dt" : "_self";
        } else if (t == "Event.KeyHeld") {
            out = "_dt";
        } else if (t == "Flow.FlipFlop") {
            out = "(_flip[" + std::to_string(n->id) + "] == true)";
        } else if (t == "Flow.ForLoop") {
            out = "_idx_" + std::to_string(n->id);
        } else if (t == "Entity.GetSelf") {
            out = "_self";
        } else if (t == "Const.Float") {
            out = LiteralLua(BlueprintPinType::Float, rawDefault(*n, "Value"));
        } else if (t == "Const.Bool") {
            out = LiteralLua(BlueprintPinType::Bool, rawDefault(*n, "Value"));
        } else if (t == "Const.String") {
            out = LiteralLua(BlueprintPinType::String, rawDefault(*n, "Value"));
        } else if (t == "Var.Get") {
            if (!n->variableName.empty() && FindVariable(n->variableName)) {
                out = "_vars[\"" + LuaEscape(n->variableName) + "\"]";
            } else {
                res.warnings.push_back("Var.Get node #" + std::to_string(n->id) + " references missing variable '" + n->variableName + "'.");
                out = "0";
            }
        } else if (t == "Var.Set") {
            out = !n->variableName.empty() ? ("_vars[\"" + LuaEscape(n->variableName) + "\"]") : "0";
        } else if (t == "Vec3.Make") {
            out = "{" + evalInput(n->id, "X", BlueprintPinType::Float) + ", "
                      + evalInput(n->id, "Y", BlueprintPinType::Float) + ", "
                      + evalInput(n->id, "Z", BlueprintPinType::Float) + "}";
        } else if (t == "Vec3.Break") {
            const std::string v = evalInput(n->id, "Vec3", BlueprintPinType::Vec3);
            const int idx = (outPin == "X") ? 1 : (outPin == "Y" ? 2 : 3);
            out = "((" + v + ")[" + std::to_string(idx) + "] or 0)";
        } else if (t == "Math.Add") {
            out = "(" + evalInput(n->id, "A", BlueprintPinType::Float) + " + " + evalInput(n->id, "B", BlueprintPinType::Float) + ")";
        } else if (t == "Math.Sub") {
            out = "(" + evalInput(n->id, "A", BlueprintPinType::Float) + " - " + evalInput(n->id, "B", BlueprintPinType::Float) + ")";
        } else if (t == "Math.Mul") {
            out = "(" + evalInput(n->id, "A", BlueprintPinType::Float) + " * " + evalInput(n->id, "B", BlueprintPinType::Float) + ")";
        } else if (t == "Math.Div") {
            out = "(" + evalInput(n->id, "A", BlueprintPinType::Float) + " / ((function(b) return math.abs(b)<1e-6 and 1 or b end)(" + evalInput(n->id, "B", BlueprintPinType::Float) + ")))";
        } else if (t == "Math.Clamp") {
            out = "math.max(" + evalInput(n->id, "Min", BlueprintPinType::Float) + ", math.min(" + evalInput(n->id, "Max", BlueprintPinType::Float) + ", " + evalInput(n->id, "Value", BlueprintPinType::Float) + "))";
        } else if (t == "Math.Lerp") {
            const std::string a = evalInput(n->id, "A", BlueprintPinType::Float);
            const std::string b = evalInput(n->id, "B", BlueprintPinType::Float);
            const std::string k = evalInput(n->id, "Alpha", BlueprintPinType::Float);
            out = "((" + a + ") + ((" + b + ") - (" + a + ")) * (" + k + "))";
        } else if (t == "Math.Sin") {
            out = "math.sin(" + evalInput(n->id, "X", BlueprintPinType::Float) + ")";
        } else if (t == "Math.Cos") {
            out = "math.cos(" + evalInput(n->id, "X", BlueprintPinType::Float) + ")";
        } else if (t == "Math.RandomRange") {
            const std::string mn = evalInput(n->id, "Min", BlueprintPinType::Float);
            const std::string mx = evalInput(n->id, "Max", BlueprintPinType::Float);
            out = "((" + mn + ") + math.random() * ((" + mx + ") - (" + mn + ")))";
        } else if (t == "Vec3.Add") {
            out = "_vadd(" + evalInput(n->id, "A", BlueprintPinType::Vec3) + ", " + evalInput(n->id, "B", BlueprintPinType::Vec3) + ")";
        } else if (t == "Vec3.Scale") {
            out = "_vscale(" + evalInput(n->id, "V", BlueprintPinType::Vec3) + ", " + evalInput(n->id, "S", BlueprintPinType::Float) + ")";
        } else if (t == "Vec3.Distance") {
            out = "_vdist(" + evalInput(n->id, "A", BlueprintPinType::Vec3) + ", " + evalInput(n->id, "B", BlueprintPinType::Vec3) + ")";
        } else if (t == "Logic.Compare") {
            const std::string opRaw = rawDefault(*n, "Op");
            std::string op = ">";
            if (opRaw == "<" || opRaw == ">" || opRaw == "<=" || opRaw == ">=" || opRaw == "==" || opRaw == "~=" || opRaw == "!=") {
                op = (opRaw == "!=") ? "~=" : opRaw;
            }
            out = "(" + evalInput(n->id, "A", BlueprintPinType::Float) + " " + op + " " + evalInput(n->id, "B", BlueprintPinType::Float) + ")";
        } else if (t == "Logic.And") {
            out = "(" + evalInput(n->id, "A", BlueprintPinType::Bool) + " and " + evalInput(n->id, "B", BlueprintPinType::Bool) + ")";
        } else if (t == "Logic.Or") {
            out = "(" + evalInput(n->id, "A", BlueprintPinType::Bool) + " or " + evalInput(n->id, "B", BlueprintPinType::Bool) + ")";
        } else if (t == "Logic.Not") {
            out = "(not (" + evalInput(n->id, "A", BlueprintPinType::Bool) + "))";
        } else if (t == "Transform.GetPosition") {
            out = "{entity_get_pos(" + targetEntityExpr(*n) + ")}";
        } else if (t == "Transform.GetRotation") {
            out = "{entity_get_rot(" + targetEntityExpr(*n) + ")}";
        } else if (t == "Physics.GetVelocity") {
            out = "{entity_get_vel(" + targetEntityExpr(*n) + ")}";
        } else if (t == "Vehicle.GetTelemetry") {
            const int idx = (outPin == "SpeedKmh") ? 1 : (outPin == "RPM" ? 2 : 3);
            out = "(({vehicle_telemetry(" + targetEntityExpr(*n) + ")})[" + std::to_string(idx) + "] or 0)";
        } else if (t == "Input.IsKeyDown") {
            out = "input_key_down(" + evalInput(n->id, "Key", BlueprintPinType::String) + ")";
        } else if (t == "Input.WasKeyPressed") {
            out = "input_key_pressed(" + evalInput(n->id, "Key", BlueprintPinType::String) + ")";
        } else if (t == "Input.GetAxes") {
            if (outPin == "Throttle") out = "input_throttle()";
            else if (outPin == "Brake") out = "input_brake()";
            else out = "input_steer()";
        } else if (t == "String.FromFloat") {
            out = "string.format('%.2f', " + evalInput(n->id, "Value", BlueprintPinType::Float) + ")";
        } else if (t == "String.Concat") {
            out = "(tostring(" + evalInput(n->id, "A", BlueprintPinType::String) + ") .. tostring(" + evalInput(n->id, "B", BlueprintPinType::String) + "))";
        } else if (t == "Hierarchy.GetParent") {
            out = "entity_get_parent(" + targetEntityExpr(*n) + ")";
        } else if (t == "Hierarchy.GetWorldPosition") {
            out = "{entity_get_world_pos(" + targetEntityExpr(*n) + ")}";
        } else if (t == "Hierarchy.GetTag") {
            out = "entity_get_tag(" + targetEntityExpr(*n) + ")";
        } else if (t == "Math.SinWave") {
            out = "(math.sin((" + evalInput(n->id, "Time", BlueprintPinType::Float) + ") * (" +
                  evalInput(n->id, "Frequency", BlueprintPinType::Float) + ")) * (" +
                  evalInput(n->id, "Amplitude", BlueprintPinType::Float) + "))";
        } else if (t == "Math.Abs") {
            out = "math.abs(" + evalInput(n->id, "X", BlueprintPinType::Float) + ")";
        } else if (t == "Spline.Evaluate") {
            out = "{spline_eval(" + targetEntityExpr(*n) + ", " + evalInput(n->id, "T", BlueprintPinType::Float) + ")}";
        } else if (t == "Navigation.GetNextPoint") {
            out = "{nav_get_next_point(" + evalInput(n->id, "StartX", BlueprintPinType::Float) + ", " +
                  evalInput(n->id, "StartZ", BlueprintPinType::Float) + ", " +
                  evalInput(n->id, "GoalX", BlueprintPinType::Float) + ", " +
                  evalInput(n->id, "GoalZ", BlueprintPinType::Float) + ")}";
        } else if (t == "Time.GetElapsed") {
            out = "_elapsed";
        } else if (t == "Time.GetTimeOfDay") {
            out = "world_get_time_of_day()";
        } else if (t == "Save.GetNumber") {
            out = "save_get_number(" + evalInput(n->id, "Key", BlueprintPinType::String) + ", " +
                  evalInput(n->id, "Default", BlueprintPinType::Float) + ")";
        }
        popGuard();
        return out;
    };

    evalInput = [&](uint32_t nodeId, const std::string& inPin, BlueprintPinType expected) -> std::string {
        const BlueprintNode* n = FindNode(nodeId);
        if (!n) return LiteralLua(expected, "");
        if (const BlueprintLink* l = findIncomingLink(nodeId, inPin)) {
            const BlueprintNode* src = FindNode(l->fromNode);
            if (src) {
                const BlueprintPinType srcType = pinTypeOf(*src, l->fromPin, BlueprintPinDir::Output);
                std::string expr = evalOutput(l->fromNode, l->fromPin);
                if (expected == BlueprintPinType::String && srcType != BlueprintPinType::String) {
                    if (srcType == BlueprintPinType::Vec3) {
                        return "_vstr(" + expr + ")";
                    }
                    return "tostring(" + expr + ")";
                }
                return expr;
            }
        }
        return LiteralLua(expected, rawDefault(*n, inPin));
    };

    std::function<void(std::ostringstream&, uint32_t, const std::string&, int, int)> emitExec;
    emitExec = [&](std::ostringstream& out, uint32_t nodeId, const std::string& entryPin, int indent, int depth) {
        if (depth > 48) {
            res.errors.push_back("Execution chain exceeded max depth (possible infinite exec loop) at node #" + std::to_string(nodeId));
            return;
        }
        const BlueprintNode* n = FindNode(nodeId);
        if (!n) return;
        const std::string ind(static_cast<size_t>(indent) * 2, ' ');
        const std::string& t = n->typeId;

        auto emitNext = [&](const std::string& pinName, int extraIndent = 0) {
            if (const BlueprintLink* l = findOutgoingLink(nodeId, pinName)) {
                emitExec(out, l->toNode, l->toPin, indent + extraIndent, depth + 1);
            }
        };

        if (t == "Flow.Branch") {
            out << ind << "if " << evalInput(nodeId, "Condition", BlueprintPinType::Bool) << " then\n";
            emitNext("True", 1);
            out << ind << "else\n";
            emitNext("False", 1);
            out << ind << "end\n";
        } else if (t == "Flow.Sequence") {
            emitNext("Then 0");
            emitNext("Then 1");
            emitNext("Then 2");
        } else if (t == "Flow.Delay") {
            out << ind << "table.insert(_delays, { t = math.max(0.0, " << evalInput(nodeId, "Seconds", BlueprintPinType::Float)
                << "), fn = function(_dt, _self)\n";
            emitNext("Completed", 1);
            out << ind << "end })\n";
        } else if (t == "Flow.DoOnce") {
            if (entryPin == "Reset") {
                out << ind << "_once[" << nodeId << "] = false\n";
            } else {
                out << ind << "if not _once[" << nodeId << "] then\n";
                out << ind << "  _once[" << nodeId << "] = true\n";
                emitNext("Completed", 1);
                out << ind << "end\n";
            }
        } else if (t == "Flow.FlipFlop") {
            out << ind << "_flip[" << nodeId << "] = not _flip[" << nodeId << "]\n";
            out << ind << "if _flip[" << nodeId << "] then\n";
            emitNext("A", 1);
            out << ind << "else\n";
            emitNext("B", 1);
            out << ind << "end\n";
        } else if (t == "Flow.ForLoop") {
            const std::string idxVar = "_idx_" + std::to_string(nodeId);
            out << ind << "for " << idxVar << " = math.floor(" << evalInput(nodeId, "Start", BlueprintPinType::Float)
                << "), math.floor(" << evalInput(nodeId, "End", BlueprintPinType::Float) << ") do\n";
            emitNext("Body", 1);
            out << ind << "end\n";
            emitNext("Completed");
        } else if (t == "Flow.Gate") {
            if (entryPin == "Open") {
                out << ind << "_gate[" << nodeId << "] = true\n";
            } else if (entryPin == "Close") {
                out << ind << "_gate[" << nodeId << "] = false\n";
            } else {
                out << ind << "if _gate[" << nodeId << "] == nil then _gate[" << nodeId << "] = "
                    << evalInput(nodeId, "StartOpen", BlueprintPinType::Bool) << " end\n";
                out << ind << "if _gate[" << nodeId << "] then\n";
                emitNext("Exit", 1);
                out << ind << "end\n";
            }
        } else if (t == "Var.Set") {
            if (!n->variableName.empty() && FindVariable(n->variableName)) {
                const BlueprintVariable* v = FindVariable(n->variableName);
                out << ind << "_vars[\"" << LuaEscape(n->variableName) << "\"] = "
                    << evalInput(nodeId, "Value", v->type) << "\n";
            } else {
                res.warnings.push_back("Var.Set node #" + std::to_string(nodeId) + " references missing variable '" + n->variableName + "'.");
            }
            emitNext("Exec");
        } else if (t == "Debug.Print") {
            out << ind << "log(tostring(" << evalInput(nodeId, "Message", BlueprintPinType::String) << "))\n";
            emitNext("Exec");
        } else if (t == "Transform.SetPosition") {
            out << ind << "do local _v = " << evalInput(nodeId, "Pos", BlueprintPinType::Vec3)
                << "; entity_set_pos(" << targetEntityExpr(*n) << ", _v[1] or 0, _v[2] or 0, _v[3] or 0) end\n";
            emitNext("Exec");
        } else if (t == "Transform.AddPosition") {
            out << ind << "do local _e = " << targetEntityExpr(*n) << "; local _d = " << evalInput(nodeId, "Delta", BlueprintPinType::Vec3)
                << "; local _x,_y,_z = entity_get_pos(_e); if _x then entity_set_pos(_e, _x+(_d[1] or 0), _y+(_d[2] or 0), _z+(_d[3] or 0)) end end\n";
            emitNext("Exec");
        } else if (t == "Transform.SetRotation") {
            out << ind << "do local _v = " << evalInput(nodeId, "Rot", BlueprintPinType::Vec3)
                << "; entity_set_rot(" << targetEntityExpr(*n) << ", _v[1] or 0, _v[2] or 0, _v[3] or 0) end\n";
            emitNext("Exec");
        } else if (t == "Transform.AddRotation") {
            out << ind << "do local _e = " << targetEntityExpr(*n) << "; local _d = " << evalInput(nodeId, "Delta", BlueprintPinType::Vec3)
                << "; local _x,_y,_z = entity_get_rot(_e); if _x then entity_set_rot(_e, _x+(_d[1] or 0), _y+(_d[2] or 0), _z+(_d[3] or 0)) end end\n";
            emitNext("Exec");
        } else if (t == "Transform.SetScale") {
            out << ind << "do local _v = " << evalInput(nodeId, "Scale", BlueprintPinType::Vec3)
                << "; entity_set_scale(" << targetEntityExpr(*n) << ", _v[1] or 1, _v[2] or 1, _v[3] or 1) end\n";
            emitNext("Exec");
        } else if (t == "Entity.SetVisible") {
            out << ind << "entity_set_visible(" << targetEntityExpr(*n) << ", "
                << evalInput(nodeId, "Visible", BlueprintPinType::Bool) << ")\n";
            emitNext("Exec");
        } else if (t == "Entity.SetColor") {
            out << ind << "do local _c = " << evalInput(nodeId, "Color", BlueprintPinType::Vec3)
                << "; entity_set_color(" << targetEntityExpr(*n) << ", _c[1] or 1, _c[2] or 1, _c[3] or 1) end\n";
            emitNext("Exec");
        } else if (t == "Physics.SetVelocity") {
            out << ind << "do local _v = " << evalInput(nodeId, "Velocity", BlueprintPinType::Vec3)
                << "; entity_set_vel(" << targetEntityExpr(*n) << ", _v[1] or 0, _v[2] or 0, _v[3] or 0) end\n";
            emitNext("Exec");
        } else if (t == "Physics.AddImpulse") {
            out << ind << "do local _v = " << evalInput(nodeId, "Impulse", BlueprintPinType::Vec3)
                << "; entity_impulse(" << targetEntityExpr(*n) << ", _v[1] or 0, _v[2] or 0, _v[3] or 0) end\n";
            emitNext("Exec");
        } else if (t == "Physics.AddForce") {
            out << ind << "do local _v = " << evalInput(nodeId, "Force", BlueprintPinType::Vec3)
                << "; entity_force(" << targetEntityExpr(*n) << ", _v[1] or 0, _v[2] or 0, _v[3] or 0) end\n";
            emitNext("Exec");
        } else if (t == "Vehicle.SetInput") {
            out << ind << "vehicle_drive(" << targetEntityExpr(*n) << ", "
                << evalInput(nodeId, "Throttle", BlueprintPinType::Float) << ", "
                << evalInput(nodeId, "Brake", BlueprintPinType::Float) << ", "
                << evalInput(nodeId, "Steer", BlueprintPinType::Float) << ", "
                << evalInput(nodeId, "Handbrake", BlueprintPinType::Bool) << ")\n";
            emitNext("Exec");
        } else if (t == "Audio.PlayTone") {
            out << ind << "play_tone(" << evalInput(nodeId, "FreqHz", BlueprintPinType::Float) << ", "
                << evalInput(nodeId, "DurationMs", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        } else if (t == "FX.EmitParticle") {
            out << ind << "do local _p = " << evalInput(nodeId, "Position", BlueprintPinType::Vec3)
                << "; local _v = " << evalInput(nodeId, "Velocity", BlueprintPinType::Vec3)
                << "; local _c = " << evalInput(nodeId, "Color", BlueprintPinType::Vec3)
                << "; local _s = " << evalInput(nodeId, "Size", BlueprintPinType::Float)
                << "; particle_emit(_p[1] or 0,_p[2] or 0,_p[3] or 0, _v[1] or 0,_v[2] or 0,_v[3] or 0, _s, _s*2.2, "
                << evalInput(nodeId, "LifeSec", BlueprintPinType::Float)
                << ", _c[1] or 1,_c[2] or 0.5,_c[3] or 0.2, 0.9, true, 0, 1.8) end\n";
            emitNext("Exec");
        } else if (t == "FX.ParciBurst") {
            out << ind << "parci_burst(" << targetEntityExpr(*n) << ", math.floor("
                << evalInput(nodeId, "Count", BlueprintPinType::Float) << "))\n";
            emitNext("Exec");
        } else if (t == "HUD.DrawText") {
            out << ind << "do local _c = " << evalInput(nodeId, "Color", BlueprintPinType::Vec3)
                << "; hud_text(tostring(" << evalInput(nodeId, "Text", BlueprintPinType::String) << "), "
                << evalInput(nodeId, "X", BlueprintPinType::Float) << ", "
                << evalInput(nodeId, "Y", BlueprintPinType::Float) << ", "
                << evalInput(nodeId, "Scale", BlueprintPinType::Float)
                << ", _c[1] or 1,_c[2] or 1,_c[3] or 1, 1.0, 0) end\n";
            emitNext("Exec");
        } else if (t == "Scene.Load") {
            out << ind << "load_scene(" << evalInput(nodeId, "Path", BlueprintPinType::String) << ")\n";
            emitNext("Exec");
        } else if (t == "Weather.SetRain") {
            out << ind << "weather_set_rain(" << evalInput(nodeId, "Amount", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        } else if (t == "Hierarchy.SetParent") {
            out << ind << "entity_set_parent(" << evalInput(nodeId, "Child", BlueprintPinType::String) << ", "
                << evalInput(nodeId, "Parent", BlueprintPinType::String) << ")\n";
            emitNext("Exec");
        } else if (t == "Hierarchy.SetTag") {
            out << ind << "entity_set_tag(" << targetEntityExpr(*n) << ", "
                << evalInput(nodeId, "Tag", BlueprintPinType::String) << ")\n";
            emitNext("Exec");
        } else if (t == "Hierarchy.SpawnPrefab") {
            out << ind << "do local _p = " << evalInput(nodeId, "Position", BlueprintPinType::Vec3)
                << "; prefab_spawn(" << evalInput(nodeId, "PrefabPath", BlueprintPinType::String)
                << ", _p[1] or 0, _p[2] or 0, _p[3] or 0) end\n";
            emitNext("Exec");
        } else if (t == "Material.ApplyAsset") {
            out << ind << "entity_apply_material(" << targetEntityExpr(*n) << ", "
                << evalInput(nodeId, "MaterialPath", BlueprintPinType::String) << ")\n";
            emitNext("Exec");
        } else if (t == "Animation.Play") {
            out << ind << "anim_play(" << targetEntityExpr(*n) << ", "
                << evalInput(nodeId, "ClipPath", BlueprintPinType::String) << ", "
                << evalInput(nodeId, "Loop", BlueprintPinType::Bool) << ", "
                << evalInput(nodeId, "Speed", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        } else if (t == "Animation.Pause") {
            out << ind << "anim_pause(" << targetEntityExpr(*n) << ")\n";
            emitNext("Exec");
        } else if (t == "Spline.SetSpeed") {
            out << ind << "spline_set_speed(" << targetEntityExpr(*n) << ", " << evalInput(n->id, "Speed", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        } else if (t == "Camera.Shake") {
            out << ind << "camera_shake(" << evalInput(n->id, "Intensity", BlueprintPinType::Float) << ", "
                << evalInput(n->id, "Duration", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        } else if (t == "Time.SetTimeOfDay") {
            out << ind << "world_set_time_of_day(" << evalInput(n->id, "Hours", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        } else if (t == "UI.SetText") {
            out << ind << "ui_set_text(" << evalInput(n->id, "Target", BlueprintPinType::String) << ", "
                << evalInput(n->id, "Text", BlueprintPinType::String) << ")\n";
            emitNext("Exec");
        } else if (t == "UI.SetValue") {
            out << ind << "ui_set_value(" << evalInput(n->id, "Target", BlueprintPinType::String) << ", "
                << evalInput(n->id, "Value", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        } else if (t == "Save.Write") {
            out << ind << "save_write(" << evalInput(n->id, "Slot", BlueprintPinType::String) << ")\n";
            emitNext("Exec");
        } else if (t == "Save.Load") {
            out << ind << "save_load(" << evalInput(n->id, "Slot", BlueprintPinType::String) << ")\n";
            emitNext("Exec");
        } else if (t == "Save.SetNumber") {
            out << ind << "save_set_number(" << evalInput(n->id, "Key", BlueprintPinType::String) << ", "
                << evalInput(n->id, "Value", BlueprintPinType::Float) << ")\n";
            emitNext("Exec");
        }
    };

    std::string safeCommentName = name;
    for (char& ch : safeCommentName) {
        if (ch == '\r' || ch == '\n') ch = ' ';
    }
    std::ostringstream lua;
    lua << "-- Generated by Pi Engine Blueprint Compiler (" << safeCommentName << ")\n";
    lua << "local _vars = {\n";
    for (const auto& v : variables) {
        lua << "  [\"" << LuaEscape(v.name) << "\"] = " << LiteralLua(v.type, v.defaultValue) << ",\n";
    }
    lua << "}\n";
    lua << "local _once, _flip, _gate, _delays = {}, {}, {}, {}\n";
    lua << "local _elapsed = 0.0\n";
    lua << "local function _vadd(a, b) return {(a[1] or 0)+(b[1] or 0), (a[2] or 0)+(b[2] or 0), (a[3] or 0)+(b[3] or 0)} end\n";
    lua << "local function _vscale(v, s) return {(v[1] or 0)*s, (v[2] or 0)*s, (v[3] or 0)*s} end\n";
    lua << "local function _vdist(a, b) local dx=(a[1] or 0)-(b[1] or 0); local dy=(a[2] or 0)-(b[2] or 0); local dz=(a[3] or 0)-(b[3] or 0); return math.sqrt(dx*dx+dy*dy+dz*dz) end\n";
    lua << "local function _vstr(v) return string.format('(%.2f, %.2f, %.2f)', v[1] or 0, v[2] or 0, v[3] or 0) end\n\n";

    lua << "function on_start(me)\n";
    lua << "  local _self, _dt = me, 0.0\n";
    for (const auto& n : nodes) {
        if (n.typeId == "Event.BeginPlay") {
            if (const BlueprintLink* l = findOutgoingLink(n.id, "Exec")) {
                emitExec(lua, l->toNode, l->toPin, 1, 0);
            }
        }
    }
    lua << "end\n\n";

    lua << "function on_update(dt, me)\n";
    lua << "  local _self, _dt = me, dt\n";
    lua << "  _elapsed = _elapsed + dt\n";
    lua << "  for _i = #_delays, 1, -1 do\n";
    lua << "    local _d = _delays[_i]; _d.t = _d.t - dt\n";
    lua << "    if _d.t <= 0 then table.remove(_delays, _i); _d.fn(dt, me) end\n";
    lua << "  end\n";
    for (const auto& n : nodes) {
        if (n.typeId == "Event.Tick") {
            if (const BlueprintLink* l = findOutgoingLink(n.id, "Exec")) {
                emitExec(lua, l->toNode, l->toPin, 1, 0);
            }
        } else if (n.typeId == "Event.KeyPressed") {
            if (const BlueprintLink* l = findOutgoingLink(n.id, "Exec")) {
                lua << "  if input_key_pressed(" << evalInput(n.id, "Key", BlueprintPinType::String) << ") then\n";
                emitExec(lua, l->toNode, l->toPin, 2, 0);
                lua << "  end\n";
            }
        } else if (n.typeId == "Event.KeyHeld") {
            if (const BlueprintLink* l = findOutgoingLink(n.id, "Exec")) {
                lua << "  if input_key_down(" << evalInput(n.id, "Key", BlueprintPinType::String) << ") then\n";
                emitExec(lua, l->toNode, l->toPin, 2, 0);
                lua << "  end\n";
            }
        }
    }
    lua << "end\n";

    res.luaCode = lua.str();
    res.ok = res.errors.empty();
    return res;
}

} // namespace Pi
