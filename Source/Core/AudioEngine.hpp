#pragma once

#include "Core/Camera.hpp"
#include "Core/Scene.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace Pi {

struct AudioDeviceInfo {
    std::string name;
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool Initialize(std::string& outError);
    void Shutdown();

    bool IsInitialized() const;
    const AudioDeviceInfo& DeviceInfo() const;

    void SetMasterVolume(float volume);
    float MasterVolume() const;

    // Submix buses (Master, Music, SFX, Ambient) & real-time DSP (Schroeder Reverb + Low-Pass Filter)
    void SetBusVolume(AudioBus bus, float volume);
    float GetBusVolume(AudioBus bus) const;
    void SetReverbMix(float mix01);
    float GetReverbMix() const;
    void SetLowPassHz(float cutoffHz);
    float GetLowPassHz() const;
    void UpdateReverbVolumes(const Scene& scene, const Camera& camera);
    bool IsDspGraphReady() const;

    void UpdateListener(const Camera& camera);
    void SyncEntityPositions(const Scene& scene);

    bool PlayEntityClip(const Entity& entity, std::string& outError);
    void StopEntityClip(uint32_t entityId);
    void PlayStartClips(const Scene& scene);
    void StopAll();

    // Generates a real 440 Hz sine tone via miniaudio's ma_waveform node.
    bool PlayTestTone(float frequencyHz = 440.0f, uint32_t durationMs = 350);

    // Continuous low-passed sawtooth tone for dynamic engine/thruster audio (volume <= 0 silences).
    void SetContinuousTone(float frequencyHz, float volume);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
