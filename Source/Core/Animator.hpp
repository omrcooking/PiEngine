#pragma once

#include "Core/Scene.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

enum class AnimProperty : uint8_t {
    PosX = 0,
    PosY = 1,
    PosZ = 2,
    RotX = 3,
    RotY = 4,
    RotZ = 5,
    ScaleX = 6,
    ScaleY = 7,
    ScaleZ = 8,
    ColorR = 9,
    ColorG = 10,
    ColorB = 11,
    EmissiveIntensity = 12,
    LightIntensity = 13
};

const char* AnimPropertyName(AnimProperty prop);
bool AnimPropertyFromName(const std::string& name, AnimProperty& outProp);
float GetEntityAnimProperty(const Entity& entity, AnimProperty prop);
void SetEntityAnimProperty(Entity& entity, AnimProperty prop, float value);

enum class AnimInterp : uint8_t {
    Linear = 0,
    EaseInOut = 1,
    Step = 2
};

const char* AnimInterpName(AnimInterp interp);
bool AnimInterpFromName(const std::string& name, AnimInterp& outInterp);

struct AnimKeyframe {
    float time = 0.0f;
    float value = 0.0f;
    AnimInterp interp = AnimInterp::Linear;
};

struct AnimTrack {
    AnimProperty property = AnimProperty::PosY;
    std::vector<AnimKeyframe> keys;

    void SortKeys();
    float Evaluate(float timeSec, float fallbackValue) const;
    void SetOrAddKey(float timeSec, float value, AnimInterp interp = AnimInterp::Linear);
    bool RemoveKeyAtIndex(size_t index);
};

class AnimationClip {
public:
    std::string name = "New Animation";
    float duration = 2.0f;
    bool loop = true;
    std::vector<AnimTrack> tracks;

    AnimTrack* FindTrack(AnimProperty prop);
    const AnimTrack* FindTrack(AnimProperty prop) const;
    AnimTrack& EnsureTrack(AnimProperty prop);

    void ApplyToEntity(Entity& entity, float timeSec) const;
    void SortAllTracks();
    void RecalculateDurationMin();

    bool SaveToFile(const std::string& filePath, std::string& outError) const;
    bool LoadFromFileOrPak(const std::string& filePath, std::string& outError);

    static AnimationClip CreateStarterClip(const Entity& targetEntity, const std::string& name = "StarterAnim");
};

class AnimationPlayer {
public:
    void Start(const Scene& scene);
    void Stop();
    bool IsPlaying() const { return playing_; }

    void Step(Scene& scene, float dtSec);

    void PlayEntity(uint32_t entityId, const std::string& clipPath, bool loop = true, float speed = 1.0f);
    void PauseEntity(uint32_t entityId);
    void SetEntityTime(uint32_t entityId, float timeSec);
    float GetEntityTime(uint32_t entityId) const;

    void ClearClipCache();
    std::shared_ptr<AnimationClip> LoadClipCached(const std::string& clipPath);

private:
    struct InstanceState {
        std::string clipPath;
        float time = 0.0f;
        float speed = 1.0f;
        bool loop = true;
        bool playing = true;
        bool overrideActive = false;
    };

    bool playing_ = false;
    std::unordered_map<uint32_t, InstanceState> instances_;
    std::unordered_map<std::string, std::shared_ptr<AnimationClip>> clipCache_;
};

} // namespace Pi
