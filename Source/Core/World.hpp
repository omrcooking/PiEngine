#pragma once

#include <cstdint>
#include <functional>

namespace Pi {

class Scene;
class PhysicsWorld;
class AnimationPlayer;
class SplineRunner;
class EnhancedInputManager;
class AiSystem;
class NavGrid;
class NetDriver;
class ScriptEngine;
class AudioEngine;
class InputSystem;
class Camera;

struct WorldSubsystems {
    Scene* scene = nullptr;
    PhysicsWorld* physics = nullptr;
    AnimationPlayer* animPlayer = nullptr;
    SplineRunner* splineRunner = nullptr;
    EnhancedInputManager* enhancedInput = nullptr;
    AiSystem* aiSystem = nullptr;
    NavGrid* navGrid = nullptr;
    NetDriver* netDriver = nullptr;
    ScriptEngine* scripts = nullptr;
    AudioEngine* audio = nullptr;
    InputSystem* input = nullptr;

    // Optional hooks invoked around script update (e.g. editor AI debug draw / HUD clear)
    std::function<void()> onBeforeScripts;
};

struct WorldTickResult {
    bool hasPlayCamera = false;
    uint32_t mainCameraEntityId = 0;
    double elapsedPlayTimeSec = 0.0;
    uint64_t tickCount = 0;
};

// Single canonical simulation step shared by Editor Play Mode and Standalone Runtime.
// Zero Qt6 and zero Win32 dependencies.
class World {
public:
    explicit World(WorldSubsystems systems = {});

    void Bind(const WorldSubsystems& systems);
    void ResetTimers();

    // Resets transient runtime systems (animation, spline, AI) without touching scene data.
    void ResetTransientSystems();

    // Starts simulation subsystems for Play mode / standalone launch.
    void StartPlay();

    // Stops simulation subsystems (physics, audio, animation) and resets transient state.
    void StopPlay();

    // Advances the full simulation by deltaTimeSec when playing == true.
    // When playing == false (e.g. Edit mode), still keeps LookAt cameras synced and updates the audio listener.
    WorldTickResult Tick(float deltaTimeSec, bool playing, Camera* activeCamera);

    double ElapsedPlayTimeSec() const { return elapsedPlayTimeSec_; }
    uint64_t TickCount() const { return tickCount_; }

private:
    WorldSubsystems sys_{};
    double elapsedPlayTimeSec_ = 0.0;
    uint64_t tickCount_ = 0;
};

} // namespace Pi
