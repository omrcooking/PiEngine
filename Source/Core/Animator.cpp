#include "Core/Animator.hpp"
#include "Core/Logger.hpp"
#include "Core/PakVfs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>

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

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src) {}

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
        if (end == start) return false;
        i_ = static_cast<size_t>(end - s_.c_str());
        return true;
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (s_.compare(i_, 4, "true") == 0)  { i_ += 4; out = true;  return true; }
        if (s_.compare(i_, 5, "false") == 0) { i_ += 5; out = false; return true; }
        return false;
    }

    bool SkipValue() {
        const char c = Peek();
        if (c == '"') { std::string tmp; return ParseString(tmp); }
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
        double num = 0.0;
        return ParseNumber(num);
    }

private:
    const std::string& s_;
    size_t i_ = 0;
};

} // namespace

const char* AnimPropertyName(AnimProperty prop) {
    switch (prop) {
    case AnimProperty::PosX:              return "PosX";
    case AnimProperty::PosY:              return "PosY";
    case AnimProperty::PosZ:              return "PosZ";
    case AnimProperty::RotX:              return "RotX";
    case AnimProperty::RotY:              return "RotY";
    case AnimProperty::RotZ:              return "RotZ";
    case AnimProperty::ScaleX:            return "ScaleX";
    case AnimProperty::ScaleY:            return "ScaleY";
    case AnimProperty::ScaleZ:            return "ScaleZ";
    case AnimProperty::ColorR:            return "ColorR";
    case AnimProperty::ColorG:            return "ColorG";
    case AnimProperty::ColorB:            return "ColorB";
    case AnimProperty::EmissiveIntensity: return "EmissiveIntensity";
    case AnimProperty::LightIntensity:    return "LightIntensity";
    default:                              return "PosY";
    }
}

bool AnimPropertyFromName(const std::string& name, AnimProperty& outProp) {
    for (uint8_t i = 0; i <= static_cast<uint8_t>(AnimProperty::LightIntensity); ++i) {
        const auto p = static_cast<AnimProperty>(i);
        if (name == AnimPropertyName(p)) {
            outProp = p;
            return true;
        }
    }
    return false;
}

float GetEntityAnimProperty(const Entity& entity, AnimProperty prop) {
    switch (prop) {
    case AnimProperty::PosX:              return entity.transform.position[0];
    case AnimProperty::PosY:              return entity.transform.position[1];
    case AnimProperty::PosZ:              return entity.transform.position[2];
    case AnimProperty::RotX:              return entity.transform.rotationDeg[0];
    case AnimProperty::RotY:              return entity.transform.rotationDeg[1];
    case AnimProperty::RotZ:              return entity.transform.rotationDeg[2];
    case AnimProperty::ScaleX:            return entity.transform.scale[0];
    case AnimProperty::ScaleY:            return entity.transform.scale[1];
    case AnimProperty::ScaleZ:            return entity.transform.scale[2];
    case AnimProperty::ColorR:            return entity.material.baseColor[0];
    case AnimProperty::ColorG:            return entity.material.baseColor[1];
    case AnimProperty::ColorB:            return entity.material.baseColor[2];
    case AnimProperty::EmissiveIntensity: return entity.material.emissiveIntensity;
    case AnimProperty::LightIntensity:    return entity.light.intensity;
    default:                              return 0.0f;
    }
}

void SetEntityAnimProperty(Entity& entity, AnimProperty prop, float value) {
    switch (prop) {
    case AnimProperty::PosX:              entity.transform.position[0] = value; break;
    case AnimProperty::PosY:              entity.transform.position[1] = value; break;
    case AnimProperty::PosZ:              entity.transform.position[2] = value; break;
    case AnimProperty::RotX:              entity.transform.rotationDeg[0] = value; break;
    case AnimProperty::RotY:              entity.transform.rotationDeg[1] = value; break;
    case AnimProperty::RotZ:              entity.transform.rotationDeg[2] = value; break;
    case AnimProperty::ScaleX:            entity.transform.scale[0] = std::max(0.01f, value); break;
    case AnimProperty::ScaleY:            entity.transform.scale[1] = std::max(0.01f, value); break;
    case AnimProperty::ScaleZ:            entity.transform.scale[2] = std::max(0.01f, value); break;
    case AnimProperty::ColorR:            entity.material.baseColor[0] = std::clamp(value, 0.0f, 1.0f); break;
    case AnimProperty::ColorG:            entity.material.baseColor[1] = std::clamp(value, 0.0f, 1.0f); break;
    case AnimProperty::ColorB:            entity.material.baseColor[2] = std::clamp(value, 0.0f, 1.0f); break;
    case AnimProperty::EmissiveIntensity: entity.material.emissiveIntensity = std::max(0.0f, value); break;
    case AnimProperty::LightIntensity:    entity.light.intensity = std::max(0.0f, value); break;
    default: break;
    }
}

const char* AnimInterpName(AnimInterp interp) {
    switch (interp) {
    case AnimInterp::Linear:    return "Linear";
    case AnimInterp::EaseInOut: return "EaseInOut";
    case AnimInterp::Step:      return "Step";
    default:                    return "Linear";
    }
}

bool AnimInterpFromName(const std::string& name, AnimInterp& outInterp) {
    if (name == "Linear")    { outInterp = AnimInterp::Linear;    return true; }
    if (name == "EaseInOut") { outInterp = AnimInterp::EaseInOut; return true; }
    if (name == "Step")      { outInterp = AnimInterp::Step;      return true; }
    return false;
}

void AnimTrack::SortKeys() {
    std::sort(keys.begin(), keys.end(),
        [](const AnimKeyframe& a, const AnimKeyframe& b) { return a.time < b.time; });
}

float AnimTrack::Evaluate(float timeSec, float fallbackValue) const {
    if (keys.empty()) return fallbackValue;
    if (keys.size() == 1) return keys.front().value;
    if (timeSec <= keys.front().time) return keys.front().value;
    if (timeSec >= keys.back().time)  return keys.back().value;

    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        const AnimKeyframe& k0 = keys[i];
        const AnimKeyframe& k1 = keys[i + 1];
        if (timeSec >= k0.time && timeSec <= k1.time) {
            if (k0.interp == AnimInterp::Step) {
                return k0.value;
            }
            const float span = k1.time - k0.time;
            if (span <= 1e-6f) return k1.value;
            float t = std::clamp((timeSec - k0.time) / span, 0.0f, 1.0f);
            if (k0.interp == AnimInterp::EaseInOut) {
                t = t * t * (3.0f - 2.0f * t);
            }
            return k0.value + (k1.value - k0.value) * t;
        }
    }
    return keys.back().value;
}

void AnimTrack::SetOrAddKey(float timeSec, float value, AnimInterp interp) {
    const float clampedT = std::max(0.0f, timeSec);
    for (AnimKeyframe& k : keys) {
        if (std::fabs(k.time - clampedT) < 0.005f) {
            k.time = clampedT;
            k.value = value;
            k.interp = interp;
            SortKeys();
            return;
        }
    }
    keys.push_back({clampedT, value, interp});
    SortKeys();
}

bool AnimTrack::RemoveKeyAtIndex(size_t index) {
    if (index >= keys.size()) return false;
    keys.erase(keys.begin() + static_cast<ptrdiff_t>(index));
    return true;
}

AnimTrack* AnimationClip::FindTrack(AnimProperty prop) {
    for (auto& t : tracks) {
        if (t.property == prop) return &t;
    }
    return nullptr;
}

const AnimTrack* AnimationClip::FindTrack(AnimProperty prop) const {
    for (const auto& t : tracks) {
        if (t.property == prop) return &t;
    }
    return nullptr;
}

AnimTrack& AnimationClip::EnsureTrack(AnimProperty prop) {
    if (AnimTrack* existing = FindTrack(prop)) return *existing;
    AnimTrack tr;
    tr.property = prop;
    tracks.push_back(std::move(tr));
    return tracks.back();
}

void AnimationClip::ApplyToEntity(Entity& entity, float timeSec) const {
    for (const AnimTrack& t : tracks) {
        if (t.keys.empty()) continue;
        const float cur = GetEntityAnimProperty(entity, t.property);
        SetEntityAnimProperty(entity, t.property, t.Evaluate(timeSec, cur));
    }
}

void AnimationClip::SortAllTracks() {
    for (AnimTrack& t : tracks) t.SortKeys();
}

void AnimationClip::RecalculateDurationMin() {
    float maxT = duration;
    for (const AnimTrack& t : tracks) {
        for (const AnimKeyframe& k : t.keys) {
            maxT = std::max(maxT, k.time);
        }
    }
    duration = std::max(0.1f, maxT);
}

bool AnimationClip::SaveToFile(const std::string& filePath, std::string& outError) const {
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to open animation file for writing: " + filePath;
        return false;
    }

    out << std::fixed << std::setprecision(4);
    out << "{\n";
    out << "  \"format\": \"pianim\",\n";
    out << "  \"version\": 1,\n";
    out << "  \"name\": \"" << JsonEscape(name) << "\",\n";
    out << "  \"duration\": " << std::max(0.1f, duration) << ",\n";
    out << "  \"loop\": " << (loop ? "true" : "false") << ",\n";
    out << "  \"tracks\": [\n";
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const AnimTrack& tr = tracks[ti];
        out << "    {\n";
        out << "      \"property\": \"" << AnimPropertyName(tr.property) << "\",\n";
        out << "      \"keys\": [\n";
        for (size_t ki = 0; ki < tr.keys.size(); ++ki) {
            const AnimKeyframe& k = tr.keys[ki];
            out << "        {\"time\": " << k.time
                << ", \"value\": " << k.value
                << ", \"interp\": \"" << AnimInterpName(k.interp) << "\"}"
                << (ki + 1 < tr.keys.size() ? "," : "") << "\n";
        }
        out << "      ]\n";
        out << "    }" << (ti + 1 < tracks.size() ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";

    if (!out.good()) {
        outError = "I/O error writing animation file: " + filePath;
        return false;
    }
    return true;
}

bool AnimationClip::LoadFromFileOrPak(const std::string& filePath, std::string& outError) {
    std::string text;
    if (!PakVfs::ReadTextOrDisk(filePath, text, outError)) {
        outError = "Failed to read animation clip: " + filePath;
        return false;
    }

    JsonParser p(text);
    if (!p.Consume('{')) {
        outError = "Invalid .pianim JSON root object.";
        return false;
    }

    AnimationClip loaded;
    loaded.tracks.clear();

    if (!p.Consume('}')) {
        while (true) {
            std::string key;
            if (!p.ParseString(key) || !p.Consume(':')) {
                outError = "Malformed .pianim key/value pair.";
                return false;
            }
            if (key == "name") {
                if (!p.ParseString(loaded.name)) { outError = "Invalid animation name."; return false; }
            } else if (key == "duration") {
                double d = 2.0;
                if (!p.ParseNumber(d)) { outError = "Invalid animation duration."; return false; }
                loaded.duration = std::max(0.1f, static_cast<float>(d));
            } else if (key == "loop") {
                if (!p.ParseBool(loaded.loop)) { outError = "Invalid animation loop flag."; return false; }
            } else if (key == "tracks") {
                if (!p.Consume('[')) { outError = "Expected tracks array."; return false; }
                if (!p.Consume(']')) {
                    while (true) {
                        if (!p.Consume('{')) { outError = "Expected track object."; return false; }
                        AnimTrack tr;
                        bool hasProp = false;
                        if (!p.Consume('}')) {
                            while (true) {
                                std::string tkey;
                                if (!p.ParseString(tkey) || !p.Consume(':')) {
                                    outError = "Malformed track field.";
                                    return false;
                                }
                                if (tkey == "property") {
                                    std::string propName;
                                    if (!p.ParseString(propName) || !AnimPropertyFromName(propName, tr.property)) {
                                        outError = "Unknown animation track property: " + propName;
                                        return false;
                                    }
                                    hasProp = true;
                                } else if (tkey == "keys") {
                                    if (!p.Consume('[')) { outError = "Expected keys array."; return false; }
                                    if (!p.Consume(']')) {
                                        while (true) {
                                            if (!p.Consume('{')) { outError = "Expected keyframe object."; return false; }
                                            AnimKeyframe kf{};
                                            if (!p.Consume('}')) {
                                                while (true) {
                                                    std::string kkey;
                                                    if (!p.ParseString(kkey) || !p.Consume(':')) {
                                                        outError = "Malformed keyframe field.";
                                                        return false;
                                                    }
                                                    if (kkey == "time") {
                                                        double v = 0.0;
                                                        if (!p.ParseNumber(v)) { outError = "Invalid keyframe time."; return false; }
                                                        kf.time = std::max(0.0f, static_cast<float>(v));
                                                    } else if (kkey == "value") {
                                                        double v = 0.0;
                                                        if (!p.ParseNumber(v)) { outError = "Invalid keyframe value."; return false; }
                                                        kf.value = static_cast<float>(v);
                                                    } else if (kkey == "interp") {
                                                        std::string iname;
                                                        if (!p.ParseString(iname) || !AnimInterpFromName(iname, kf.interp)) {
                                                            kf.interp = AnimInterp::Linear;
                                                        }
                                                    } else {
                                                        if (!p.SkipValue()) { outError = "Failed skipping keyframe field."; return false; }
                                                    }
                                                    if (p.Consume(',')) continue;
                                                    if (!p.Consume('}')) { outError = "Expected '}' closing keyframe."; return false; }
                                                    break;
                                                }
                                            }
                                            tr.keys.push_back(kf);
                                            if (p.Consume(',')) continue;
                                            if (!p.Consume(']')) { outError = "Expected ']' closing keys array."; return false; }
                                            break;
                                        }
                                    }
                                } else {
                                    if (!p.SkipValue()) { outError = "Failed skipping track field."; return false; }
                                }
                                if (p.Consume(',')) continue;
                                if (!p.Consume('}')) { outError = "Expected '}' closing track."; return false; }
                                break;
                            }
                        }
                        if (hasProp) {
                            tr.SortKeys();
                            loaded.tracks.push_back(std::move(tr));
                        }
                        if (p.Consume(',')) continue;
                        if (!p.Consume(']')) { outError = "Expected ']' closing tracks array."; return false; }
                        break;
                    }
                }
            } else {
                if (!p.SkipValue()) { outError = "Failed skipping .pianim field: " + key; return false; }
            }
            if (p.Consume(',')) continue;
            if (!p.Consume('}')) { outError = "Expected '}' closing .pianim root."; return false; }
            break;
        }
    }

    loaded.SortAllTracks();
    *this = std::move(loaded);
    return true;
}

AnimationClip AnimationClip::CreateStarterClip(const Entity& targetEntity, const std::string& name) {
    (void)targetEntity;
    AnimationClip clip;
    clip.name = name;
    clip.duration = 2.0f;
    clip.loop = true;
    return clip;
}

void AnimationPlayer::Start(const Scene& scene) {
    instances_.clear();
    clipCache_.clear();
    playing_ = true;

    for (const Entity& e : scene.Entities()) {
        if (!e.animation.enabled || !e.animation.playOnStart || e.animation.clipPath.empty()) continue;
        InstanceState st;
        st.clipPath = e.animation.clipPath;
        st.time = 0.0f;
        st.speed = std::max(0.0f, e.animation.speed);
        st.loop = e.animation.loop;
        st.playing = true;
        instances_[e.id] = std::move(st);
        LoadClipCached(e.animation.clipPath);
    }
}

void AnimationPlayer::Stop() {
    playing_ = false;
    instances_.clear();
    clipCache_.clear();
}

void AnimationPlayer::Step(Scene& scene, float dtSec) {
    if (!playing_) return;
    dtSec = std::clamp(dtSec, 0.0f, 0.1f);

    for (Entity& e : scene.EntitiesMutable()) {
        if (!e.animation.enabled) continue;

        auto it = instances_.find(e.id);
        if (it == instances_.end()) {
            if (!e.animation.playOnStart || e.animation.clipPath.empty()) continue;
            InstanceState st;
            st.clipPath = e.animation.clipPath;
            st.time = 0.0f;
            st.speed = std::max(0.0f, e.animation.speed);
            st.loop = e.animation.loop;
            st.playing = true;
            st.overrideActive = false;
            it = instances_.emplace(e.id, std::move(st)).first;
        } else if (!it->second.overrideActive) {
            if (e.animation.clipPath.empty()) continue;
            if (it->second.clipPath != e.animation.clipPath) {
                it->second.clipPath = e.animation.clipPath;
                it->second.time = 0.0f;
                it->second.playing = e.animation.playOnStart;
            }
            it->second.speed = std::max(0.0f, e.animation.speed);
            it->second.loop = e.animation.loop;
        }

        InstanceState& st = it->second;
        if (st.clipPath.empty()) continue;

        auto clip = LoadClipCached(st.clipPath);
        if (!clip || clip->duration <= 0.001f) continue;

        if (st.playing) {
            st.time += dtSec * st.speed;
            if (st.loop) {
                st.time = std::fmod(st.time, clip->duration);
                if (st.time < 0.0f) st.time += clip->duration;
            } else if (st.time >= clip->duration) {
                st.time = clip->duration;
                st.playing = false;
            }
        }
        clip->ApplyToEntity(e, st.time);
    }
}

void AnimationPlayer::PlayEntity(uint32_t entityId, const std::string& clipPath, bool loop, float speed) {
    auto& st = instances_[entityId];
    if (!clipPath.empty() && st.clipPath != clipPath) {
        st.clipPath = clipPath;
        st.time = 0.0f;
    }
    st.loop = loop;
    st.speed = std::max(0.0f, speed);
    st.playing = true;
    st.overrideActive = true;
    if (!st.clipPath.empty()) LoadClipCached(st.clipPath);
}

void AnimationPlayer::PauseEntity(uint32_t entityId) {
    if (auto it = instances_.find(entityId); it != instances_.end()) {
        it->second.playing = false;
    }
}

void AnimationPlayer::SetEntityTime(uint32_t entityId, float timeSec) {
    auto& st = instances_[entityId];
    st.time = std::max(0.0f, timeSec);
}

float AnimationPlayer::GetEntityTime(uint32_t entityId) const {
    if (auto it = instances_.find(entityId); it != instances_.end()) {
        return it->second.time;
    }
    return 0.0f;
}

void AnimationPlayer::ClearClipCache() {
    clipCache_.clear();
}

std::shared_ptr<AnimationClip> AnimationPlayer::LoadClipCached(const std::string& clipPath) {
    if (clipPath.empty()) return nullptr;
    if (auto it = clipCache_.find(clipPath); it != clipCache_.end()) {
        return it->second;
    }
    auto clip = std::make_shared<AnimationClip>();
    std::string err;
    if (!clip->LoadFromFileOrPak(clipPath, err)) {
        Logger::Instance().Warn("[Animator] " + err);
        clipCache_[clipPath] = nullptr;
        return nullptr;
    }
    clipCache_[clipPath] = clip;
    return clip;
}

} // namespace Pi
