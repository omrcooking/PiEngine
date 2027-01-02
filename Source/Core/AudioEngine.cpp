#include "Core/AudioEngine.hpp"
#include "Core/Logger.hpp"
#include "Core/PakVfs.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace Pi {

namespace {

[[maybe_unused]] std::wstring Utf8ToWide(const std::string& utf8) {
#ifdef _WIN32
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
#else
    (void)utf8;
    return {};
#endif
}

// -----------------------------------------------------------------------------
// Real Custom miniaudio Node: Schroeder Algorithmic Stereo Reverb
// (4 parallel damped feedback comb filters + 2 series all-pass filters)
// -----------------------------------------------------------------------------
struct CombFilter {
    std::vector<float> buf;
    size_t idx = 0;
    float store = 0.0f;
    float feedback = 0.78f;
    float damp = 0.25f;

    void Init(size_t delaySamples) {
        buf.assign(std::max<size_t>(1, delaySamples), 0.0f);
        idx = 0;
        store = 0.0f;
    }
    float Process(float x) {
        const float out = buf[idx];
        store = out * (1.0f - damp) + store * damp;
        buf[idx] = x + store * feedback;
        if (++idx >= buf.size()) idx = 0;
        return out;
    }
};

struct AllPassFilter {
    std::vector<float> buf;
    size_t idx = 0;
    float feedback = 0.5f;

    void Init(size_t delaySamples) {
        buf.assign(std::max<size_t>(1, delaySamples), 0.0f);
        idx = 0;
    }
    float Process(float x) {
        const float bufOut = buf[idx];
        const float out = -x + bufOut;
        buf[idx] = x + bufOut * feedback;
        if (++idx >= buf.size()) idx = 0;
        return out;
    }
};

struct PiReverbNode {
    ma_node_base base{};
    ma_uint32 channels = 2;
    std::atomic<float> wetMix{0.0f};
    std::vector<CombFilter> combs[4];
    std::vector<AllPassFilter> allpasses[2];
    bool initialized = false;
};

void PiReverbProcessPcmFrames(ma_node* pNode, const float** ppFramesIn, ma_uint32* pFrameCountIn,
                              float** ppFramesOut, ma_uint32* pFrameCountOut) {
    auto* rev = reinterpret_cast<PiReverbNode*>(pNode);
    const ma_uint32 frames = std::min(*pFrameCountIn, *pFrameCountOut);
    const ma_uint32 ch = rev->channels;
    const float* in = ppFramesIn[0];
    float* out = ppFramesOut[0];
    const float wet = std::clamp(rev->wetMix.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float dry = 1.0f - wet * 0.45f;

    if (wet <= 0.001f) {
        std::copy(in, in + static_cast<size_t>(frames) * ch, out);
        *pFrameCountOut = frames;
        return;
    }

    for (ma_uint32 f = 0; f < frames; ++f) {
        for (ma_uint32 c = 0; c < ch; ++c) {
            const float x = in[f * ch + c];
            float sum = 0.0f;
            sum += rev->combs[0][c].Process(x);
            sum += rev->combs[1][c].Process(x);
            sum += rev->combs[2][c].Process(x);
            sum += rev->combs[3][c].Process(x);
            float y = sum * 0.25f;
            y = rev->allpasses[0][c].Process(y);
            y = rev->allpasses[1][c].Process(y);
            out[f * ch + c] = std::clamp(x * dry + y * wet * 0.65f, -1.0f, 1.0f);
        }
    }
    *pFrameCountOut = frames;
}

ma_node_vtable gPiReverbVTable = {
    PiReverbProcessPcmFrames,
    nullptr,
    1, // input bus count
    1, // output bus count
    0
};

bool InitReverbNode(ma_node_graph* graph, ma_uint32 channels, ma_uint32 sampleRate, PiReverbNode& node) {
    if (channels == 0 || sampleRate == 0) return false;
    node.channels = channels;
    const float srScale = static_cast<float>(sampleRate) / 44100.0f;
    static constexpr int kCombDelays[4] = {1116, 1188, 1277, 1356};
    static constexpr int kApDelays[2] = {556, 441};
    for (int i = 0; i < 4; ++i) {
        node.combs[i].resize(channels);
        for (ma_uint32 c = 0; c < channels; ++c) {
            const size_t spread = (c % 2 == 1) ? 23u : 0u;
            node.combs[i][c].Init(static_cast<size_t>(kCombDelays[i] * srScale) + spread);
        }
    }
    for (int i = 0; i < 2; ++i) {
        node.allpasses[i].resize(channels);
        for (ma_uint32 c = 0; c < channels; ++c) {
            const size_t spread = (c % 2 == 1) ? 23u : 0u;
            node.allpasses[i][c].Init(static_cast<size_t>(kApDelays[i] * srScale) + spread);
        }
    }

    ma_uint32 inCh[1]{channels};
    ma_uint32 outCh[1]{channels};
    ma_node_config cfg = ma_node_config_init();
    cfg.vtable = &gPiReverbVTable;
    cfg.pInputChannels = inCh;
    cfg.pOutputChannels = outCh;
    if (ma_node_init(graph, &cfg, nullptr, &node.base) != MA_SUCCESS) {
        return false;
    }
    node.initialized = true;
    return true;
}

void UninitReverbNode(PiReverbNode& node) {
    if (node.initialized) {
        ma_node_uninit(&node.base, nullptr);
        node.initialized = false;
    }
}

struct ActiveEntitySound {
    ma_sound sound{};
    ma_decoder decoder{};
    std::vector<uint8_t> memoryData;
    bool hasDecoder = false;
    bool initialized = false;

    ~ActiveEntitySound() {
        if (initialized) {
            ma_sound_uninit(&sound);
        }
        if (hasDecoder) {
            ma_decoder_uninit(&decoder);
        }
    }
};

} // namespace

struct AudioEngine::Impl {
    bool initialized = false;
    bool dspGraphReady = false;
    ma_engine engine{};
    AudioDeviceInfo deviceInfo{};
    float masterVolume = 0.85f;
    float busVolumes[4]{1.0f, 0.85f, 1.0f, 0.75f}; // Master, Music, SFX, Ambient
    float reverbMix = 0.0f;
    float lowPassHz = 20000.0f;
    bool wasInReverbVolume = false;

    // Submix buses (Music, SFX, Ambient) -> masterLpf -> reverbNode -> endpoint
    ma_sound_group busGroups[3]{};
    bool busGroupsInit[3]{false, false, false};
    ma_lpf_node masterLpf{};
    bool masterLpfInit = false;
    PiReverbNode reverbNode{};

    std::unordered_map<uint32_t, std::unique_ptr<ActiveEntitySound>> entitySounds;

    // Dedicated waveform test tone resources.
    ma_waveform testWaveform{};
    ma_sound testSound{};
    bool testToneActive = false;

    // Continuous low-passed sawtooth engine/ambient tone.
    ma_waveform engineWaveform{};
    ma_lpf_node engineLpf{};
    ma_sound engineSound{};
    bool engineToneActive = false;

    ma_sound_group* GroupForBus(AudioBus bus) {
        if (bus == AudioBus::Music && busGroupsInit[0]) return &busGroups[0];
        if (bus == AudioBus::SFX && busGroupsInit[1]) return &busGroups[1];
        if (bus == AudioBus::Ambient && busGroupsInit[2]) return &busGroups[2];
        return nullptr;
    }

    void CleanupTestTone() {
        if (testToneActive) {
            ma_sound_uninit(&testSound);
            ma_waveform_uninit(&testWaveform);
            testToneActive = false;
        }
    }

    void CleanupEngineTone() {
        if (engineToneActive) {
            ma_sound_uninit(&engineSound);
            ma_lpf_node_uninit(&engineLpf, nullptr);
            ma_waveform_uninit(&engineWaveform);
            engineToneActive = false;
        }
    }

    void CleanupDspGraph() {
        for (int i = 0; i < 3; ++i) {
            if (busGroupsInit[i]) {
                ma_sound_group_uninit(&busGroups[i]);
                busGroupsInit[i] = false;
            }
        }
        UninitReverbNode(reverbNode);
        if (masterLpfInit) {
            ma_lpf_node_uninit(&masterLpf, nullptr);
            masterLpfInit = false;
        }
        dspGraphReady = false;
    }
};

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {}

AudioEngine::~AudioEngine() {
    Shutdown();
}

bool AudioEngine::Initialize(std::string& outError) {
    if (impl_->initialized) {
        return true;
    }

    ma_engine_config config = ma_engine_config_init();
    config.listenerCount = 1;

    const ma_result result = ma_engine_init(&config, &impl_->engine);
    if (result != MA_SUCCESS) {
        outError = "miniaudio engine init failed (code " + std::to_string(static_cast<int>(result)) + ").";
        Logger::Instance().Error(outError);
        return false;
    }

    impl_->initialized = true;
    ma_engine_set_volume(&impl_->engine, impl_->masterVolume);

    impl_->deviceInfo.sampleRate = ma_engine_get_sample_rate(&impl_->engine);
    impl_->deviceInfo.channels = ma_engine_get_channels(&impl_->engine);

    if (ma_device* device = ma_engine_get_device(&impl_->engine)) {
        impl_->deviceInfo.name = device->playback.name[0] != '\0'
            ? std::string(device->playback.name)
            : std::string("Default Playback Device");
    } else {
        impl_->deviceInfo.name = "Default Playback Device";
    }

    // Build real Submix + DSP node graph:
    //   [Music / SFX / Ambient Groups] -> [Master Low-Pass Filter] -> [Schroeder Reverb] -> [Endpoint]
    ma_node_graph* graph = ma_engine_get_node_graph(&impl_->engine);
    const ma_lpf_node_config lpfCfg = ma_lpf_node_config_init(
        impl_->deviceInfo.channels, impl_->deviceInfo.sampleRate, impl_->lowPassHz, 2);
    if (ma_lpf_node_init(graph, &lpfCfg, nullptr, &impl_->masterLpf) == MA_SUCCESS) {
        impl_->masterLpfInit = true;
        if (InitReverbNode(graph, impl_->deviceInfo.channels, impl_->deviceInfo.sampleRate, impl_->reverbNode)) {
            ma_node_attach_output_bus(&impl_->masterLpf, 0, &impl_->reverbNode.base, 0);
            ma_node_attach_output_bus(&impl_->reverbNode.base, 0, ma_engine_get_endpoint(&impl_->engine), 0);
            impl_->reverbNode.wetMix.store(impl_->reverbMix, std::memory_order_relaxed);
            impl_->dspGraphReady = true;
        } else {
            ma_node_attach_output_bus(&impl_->masterLpf, 0, ma_engine_get_endpoint(&impl_->engine), 0);
        }
    }

    for (int i = 0; i < 3; ++i) {
        if (ma_sound_group_init(&impl_->engine, 0, nullptr, &impl_->busGroups[i]) == MA_SUCCESS) {
            impl_->busGroupsInit[i] = true;
            ma_sound_group_set_volume(&impl_->busGroups[i], impl_->busVolumes[i + 1]);
            if (impl_->masterLpfInit) {
                ma_node_attach_output_bus(&impl_->busGroups[i], 0, &impl_->masterLpf, 0);
            }
        }
    }

    Logger::Instance().Info(
        "miniaudio initialized: " + impl_->deviceInfo.name +
        " (" + std::to_string(impl_->deviceInfo.sampleRate) + " Hz, " +
        std::to_string(impl_->deviceInfo.channels) + " ch, Submix+DSP=" +
        (impl_->dspGraphReady ? "ON" : "OFF") + ")");
    return true;
}

void AudioEngine::Shutdown() {
    if (!impl_->initialized) {
        return;
    }
    StopAll();
    impl_->CleanupTestTone();
    impl_->CleanupEngineTone();
    impl_->CleanupDspGraph();
    ma_engine_uninit(&impl_->engine);
    impl_->initialized = false;
    Logger::Instance().Info("miniaudio shut down.");
}

bool AudioEngine::IsInitialized() const { return impl_->initialized; }
bool AudioEngine::IsDspGraphReady() const { return impl_->dspGraphReady; }
const AudioDeviceInfo& AudioEngine::DeviceInfo() const { return impl_->deviceInfo; }

void AudioEngine::SetMasterVolume(float volume) {
    impl_->masterVolume = std::clamp(volume, 0.0f, 2.0f);
    impl_->busVolumes[0] = impl_->masterVolume;
    if (impl_->initialized) {
        ma_engine_set_volume(&impl_->engine, impl_->masterVolume);
    }
}

float AudioEngine::MasterVolume() const { return impl_->masterVolume; }

void AudioEngine::SetBusVolume(AudioBus bus, float volume) {
    const float clamped = std::clamp(volume, 0.0f, 2.0f);
    const size_t idx = std::min<size_t>(static_cast<size_t>(bus), 3u);
    impl_->busVolumes[idx] = clamped;
    if (bus == AudioBus::Master) {
        SetMasterVolume(clamped);
        return;
    }
    if (impl_->initialized) {
        if (ma_sound_group* grp = impl_->GroupForBus(bus)) {
            ma_sound_group_set_volume(grp, clamped);
        }
    }
}

float AudioEngine::GetBusVolume(AudioBus bus) const {
    const size_t idx = std::min<size_t>(static_cast<size_t>(bus), 3u);
    return impl_->busVolumes[idx];
}

void AudioEngine::SetReverbMix(float mix01) {
    impl_->reverbMix = std::clamp(mix01, 0.0f, 1.0f);
    impl_->reverbNode.wetMix.store(impl_->reverbMix, std::memory_order_relaxed);
}

float AudioEngine::GetReverbMix() const { return impl_->reverbMix; }

void AudioEngine::SetLowPassHz(float cutoffHz) {
    impl_->lowPassHz = std::clamp(cutoffHz, 200.0f, 20000.0f);
    if (impl_->initialized && impl_->masterLpfInit) {
        const ma_lpf_node_config lpfCfg = ma_lpf_node_config_init(
            impl_->deviceInfo.channels, impl_->deviceInfo.sampleRate, impl_->lowPassHz, 2);
        ma_lpf_node_reinit(&lpfCfg.lpf, &impl_->masterLpf);
    }
}

float AudioEngine::GetLowPassHz() const { return impl_->lowPassHz; }

void AudioEngine::UpdateReverbVolumes(const Scene& scene, const Camera& camera) {
    if (!impl_->initialized) return;
    const auto camPos = camera.GetPosition();
    float targetMix = 0.0f;
    float targetLpf = 20000.0f;
    bool inAny = false;

    for (const Entity& e : scene.Entities()) {
        if (!e.audio.enabled || !e.audio.isReverbVolume) continue;
        const auto wpos = scene.ComputeWorldTransform(e.id).position;
        const float dx = camPos[0] - wpos[0];
        const float dy = camPos[1] - wpos[1];
        const float dz = camPos[2] - wpos[2];
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float maxD = std::max(1.0f, e.audio.maxDistance);
        if (dist <= maxD) {
            const float fade = 1.0f - std::clamp(dist / maxD, 0.0f, 1.0f);
            targetMix = std::max(targetMix, e.audio.reverbMix * fade);
            const float volLpf = 20000.0f + (std::clamp(e.audio.lowPassHz, 200.0f, 20000.0f) - 20000.0f) * fade;
            targetLpf = std::min(targetLpf, volLpf);
            inAny = true;
        }
    }
    if (inAny) {
        impl_->wasInReverbVolume = true;
        SetReverbMix(targetMix);
        if (std::fabs(targetLpf - impl_->lowPassHz) > 80.0f) {
            SetLowPassHz(targetLpf);
        }
    } else if (impl_->wasInReverbVolume) {
        impl_->wasInReverbVolume = false;
        SetReverbMix(0.0f);
        SetLowPassHz(20000.0f);
    }
}

void AudioEngine::UpdateListener(const Camera& camera) {
    if (!impl_->initialized) return;
    const auto pos = camera.GetPosition();
    const auto fwd = camera.GetForward();
    const auto up = camera.GetUp();
    ma_engine_listener_set_position(&impl_->engine, 0, pos[0], pos[1], pos[2]);
    ma_engine_listener_set_direction(&impl_->engine, 0, fwd[0], fwd[1], fwd[2]);
    ma_engine_listener_set_world_up(&impl_->engine, 0, up[0], up[1], up[2]);
}

void AudioEngine::SyncEntityPositions(const Scene& scene) {
    if (!impl_->initialized || impl_->entitySounds.empty()) return;
    for (auto& [entityId, handle] : impl_->entitySounds) {
        if (!handle || !handle->initialized) continue;
        if (const Entity* entity = scene.FindEntity(entityId)) {
            const auto wpos = scene.ComputeWorldTransform(entity->id).position;
            ma_sound_set_position(&handle->sound, wpos[0], wpos[1], wpos[2]);
            ma_sound_set_volume(&handle->sound, entity->audio.volume);
            ma_sound_set_pitch(&handle->sound, entity->audio.pitch);
            ma_sound_set_looping(&handle->sound, entity->audio.loop ? MA_TRUE : MA_FALSE);
        }
    }
}

bool AudioEngine::PlayEntityClip(const Entity& entity, std::string& outError) {
    if (!impl_->initialized) {
        outError = "miniaudio engine is not initialized.";
        return false;
    }
    if (entity.audio.clipPath.empty()) {
        outError = "Entity '" + entity.name + "' has no audio clip path.";
        return false;
    }

    StopEntityClip(entity.id);

    auto handle = std::make_unique<ActiveEntitySound>();
    ma_sound_group* grp = impl_->GroupForBus(entity.audio.bus);
    ma_result res = MA_ERROR;
    if (PakVfs::Instance().HasMountedPaks() && PakVfs::Instance().Exists(entity.audio.clipPath)) {
        std::string pakErr;
        if (PakVfs::Instance().ReadFile(entity.audio.clipPath, handle->memoryData, pakErr) && !handle->memoryData.empty()) {
            res = ma_decoder_init_memory(handle->memoryData.data(), handle->memoryData.size(), nullptr, &handle->decoder);
            if (res == MA_SUCCESS) {
                handle->hasDecoder = true;
                res = ma_sound_init_from_data_source(
                    &impl_->engine, &handle->decoder, MA_SOUND_FLAG_DECODE, grp, &handle->sound);
            }
        }
    } else {
#ifdef _WIN32
        const std::wstring widePath = Utf8ToWide(entity.audio.clipPath);
        res = ma_sound_init_from_file_w(
            &impl_->engine, widePath.c_str(), MA_SOUND_FLAG_DECODE, grp, nullptr, &handle->sound);
#else
        res = ma_sound_init_from_file(
            &impl_->engine, entity.audio.clipPath.c_str(), MA_SOUND_FLAG_DECODE, grp, nullptr, &handle->sound);
#endif
    }

    if (res != MA_SUCCESS) {
        outError = "Failed to load audio clip '" + entity.audio.clipPath +
            "' (miniaudio error " + std::to_string(static_cast<int>(res)) + ").";
        Logger::Instance().Error(outError);
        return false;
    }

    handle->initialized = true;
    ma_sound_set_volume(&handle->sound, std::clamp(entity.audio.volume, 0.0f, 2.0f));
    ma_sound_set_pitch(&handle->sound, std::clamp(entity.audio.pitch, 0.1f, 4.0f));
    ma_sound_set_looping(&handle->sound, entity.audio.loop ? MA_TRUE : MA_FALSE);

    ma_sound_set_spatialization_enabled(&handle->sound, entity.audio.spatial ? MA_TRUE : MA_FALSE);
    if (entity.audio.spatial) {
        ma_sound_set_position(&handle->sound,
            entity.transform.position[0],
            entity.transform.position[1],
            entity.transform.position[2]);
        ma_sound_set_min_distance(&handle->sound, std::max(0.05f, entity.audio.minDistance));
        ma_sound_set_max_distance(&handle->sound, std::max(entity.audio.minDistance + 0.1f, entity.audio.maxDistance));
    }

    res = ma_sound_start(&handle->sound);
    if (res != MA_SUCCESS) {
        outError = "Failed to start playback for '" + entity.audio.clipPath + "'.";
        Logger::Instance().Error(outError);
        return false;
    }

    impl_->entitySounds[entity.id] = std::move(handle);
    Logger::Instance().Info("Playing audio clip for '" + entity.name + "' on bus " + AudioBusName(entity.audio.bus));
    return true;
}

void AudioEngine::StopEntityClip(uint32_t entityId) {
    if (!impl_->initialized) return;
    const auto it = impl_->entitySounds.find(entityId);
    if (it != impl_->entitySounds.end()) {
        if (it->second && it->second->initialized) ma_sound_stop(&it->second->sound);
        impl_->entitySounds.erase(it);
    }
}

void AudioEngine::PlayStartClips(const Scene& scene) {
    if (!impl_->initialized) return;
    for (const Entity& entity : scene.Entities()) {
        if (entity.audio.enabled && entity.audio.playOnStart && !entity.audio.clipPath.empty()) {
            std::string err;
            PlayEntityClip(entity, err);
        }
    }
}

void AudioEngine::StopAll() {
    if (!impl_->initialized) return;
    for (auto& [id, handle] : impl_->entitySounds) {
        (void)id;
        if (handle && handle->initialized) ma_sound_stop(&handle->sound);
    }
    impl_->entitySounds.clear();
    if (impl_->testToneActive) ma_sound_stop(&impl_->testSound);
    if (impl_->engineToneActive) {
        ma_sound_set_volume(&impl_->engineSound, 0.0f);
        ma_sound_stop(&impl_->engineSound);
    }
}

void AudioEngine::SetContinuousTone(float frequencyHz, float volume) {
    if (!impl_->initialized) return;
    const float vol = std::clamp(volume, 0.0f, 1.0f);
    const double freq = static_cast<double>(std::clamp(frequencyHz, 28.0f, 1200.0f));

    if (vol <= 0.0005f) {
        if (impl_->engineToneActive) {
            ma_sound_set_volume(&impl_->engineSound, 0.0f);
            ma_sound_stop(&impl_->engineSound);
        }
        return;
    }

    if (!impl_->engineToneActive) {
        const ma_uint32 sr = ma_engine_get_sample_rate(&impl_->engine);
        const ma_uint32 ch = ma_engine_get_channels(&impl_->engine);
        const ma_waveform_config wfCfg = ma_waveform_config_init(ma_format_f32, ch, sr, ma_waveform_type_sawtooth, 0.35, freq);
        if (ma_waveform_init(&wfCfg, &impl_->engineWaveform) != MA_SUCCESS) return;
        const ma_lpf_node_config lpfCfg = ma_lpf_node_config_init(ch, sr, 500.0, 2);
        if (ma_lpf_node_init(ma_engine_get_node_graph(&impl_->engine), &lpfCfg, nullptr, &impl_->engineLpf) != MA_SUCCESS) {
            ma_waveform_uninit(&impl_->engineWaveform);
            return;
        }
        if (ma_sound_init_from_data_source(&impl_->engine, &impl_->engineWaveform, 0, nullptr, &impl_->engineSound) != MA_SUCCESS) {
            ma_lpf_node_uninit(&impl_->engineLpf, nullptr);
            ma_waveform_uninit(&impl_->engineWaveform);
            return;
        }
        ma_sound_set_spatialization_enabled(&impl_->engineSound, MA_FALSE);
        ma_node_attach_output_bus(&impl_->engineSound, 0, &impl_->engineLpf, 0);
        if (impl_->masterLpfInit) {
            ma_node_attach_output_bus(&impl_->engineLpf, 0, &impl_->masterLpf, 0);
        } else {
            ma_node_attach_output_bus(&impl_->engineLpf, 0, ma_engine_get_endpoint(&impl_->engine), 0);
        }
        impl_->engineToneActive = true;
    }

    ma_waveform_set_frequency(&impl_->engineWaveform, freq);
    ma_sound_set_volume(&impl_->engineSound, vol);
    if (!ma_sound_is_playing(&impl_->engineSound)) ma_sound_start(&impl_->engineSound);
}

bool AudioEngine::PlayTestTone(float frequencyHz, uint32_t durationMs) {
    if (!impl_->initialized) return false;
    impl_->CleanupTestTone();

    const ma_uint32 sampleRate = ma_engine_get_sample_rate(&impl_->engine);
    const ma_uint32 channels = ma_engine_get_channels(&impl_->engine);
    const ma_waveform_config wfConfig = ma_waveform_config_init(
        ma_format_f32, channels, sampleRate, ma_waveform_type_sine, 0.22,
        static_cast<double>(std::clamp(frequencyHz, 60.0f, 4000.0f)));

    if (ma_waveform_init(&wfConfig, &impl_->testWaveform) != MA_SUCCESS) {
        Logger::Instance().Error("Failed to initialize miniaudio test waveform.");
        return false;
    }
    if (ma_sound_init_from_data_source(&impl_->engine, &impl_->testWaveform, 0, impl_->GroupForBus(AudioBus::SFX), &impl_->testSound) != MA_SUCCESS) {
        ma_waveform_uninit(&impl_->testWaveform);
        Logger::Instance().Error("Failed to bind miniaudio test waveform sound.");
        return false;
    }

    impl_->testToneActive = true;
    ma_sound_set_spatialization_enabled(&impl_->testSound, MA_FALSE);
    ma_sound_set_stop_time_in_milliseconds(&impl_->testSound, ma_engine_get_time_in_milliseconds(&impl_->engine) + durationMs);
    ma_sound_start(&impl_->testSound);
    Logger::Instance().Info(
        "Playing miniaudio test tone (" + std::to_string(static_cast<int>(frequencyHz)) +
        " Hz, " + std::to_string(durationMs) + " ms).");
    return true;
}

} // namespace Pi
