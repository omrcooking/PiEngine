#include "Core/World.hpp"

#include "Core/AiSystem.hpp"
#include "Core/Animator.hpp"
#include "Core/AudioEngine.hpp"
#include "Core/Camera.hpp"
#include "Core/EnhancedInput.hpp"
#include "Core/InputSystem.hpp"
#include "Core/NavGrid.hpp"
#include "Core/NetDriver.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Scene.hpp"
#include "Core/ScriptEngine.hpp"
#include "Core/Spline.hpp"
#include "Core/TimeOfDay.hpp"

#include <algorithm>

namespace Pi {

World::World(WorldSubsystems systems) : sys_(std::move(systems)) {}

void World::Bind(const WorldSubsystems& systems) {
    sys_ = systems;
}

void World::ResetTimers() {
    elapsedPlayTimeSec_ = 0.0;
    tickCount_ = 0;
}

void World::ResetTransientSystems() {
    if (sys_.splineRunner) sys_.splineRunner->Reset();
    if (sys_.aiSystem) sys_.aiSystem->Reset();
    ResetTimers();
}

void World::StartPlay() {
    ResetTransientSystems();
    if (sys_.scene) {
        if (sys_.audio) sys_.audio->PlayStartClips(*sys_.scene);
        if (sys_.animPlayer) sys_.animPlayer->Start(*sys_.scene);
        if (sys_.scripts) sys_.scripts->RunStartScripts(*sys_.scene);
    }
}

void World::StopPlay() {
    if (sys_.physics) sys_.physics->Stop();
    if (sys_.audio) sys_.audio->StopAll();
    if (sys_.animPlayer) sys_.animPlayer->Stop();
    ResetTransientSystems();
}

WorldTickResult World::Tick(float deltaTimeSec, bool playing, Camera* activeCamera) {
    WorldTickResult res{};
    if (!sys_.scene) return res;

    const float dt = std::clamp(deltaTimeSec, 0.0f, 0.1f);
    if (sys_.input) {
        sys_.input->Poll();
    }

    if (playing) {
        if (sys_.physics && sys_.physics->IsRunning()) {
            sys_.physics->Step(*sys_.scene, dt, sys_.input);
        }
        if (sys_.animPlayer) {
            sys_.animPlayer->Step(*sys_.scene, dt);
        }
        if (sys_.splineRunner) {
            sys_.splineRunner->Step(*sys_.scene, dt);
        }
        TimeOfDay::Step(*sys_.scene, dt);
        if (sys_.enhancedInput && sys_.input) {
            sys_.enhancedInput->Evaluate(*sys_.input, dt);
        }
        if (sys_.aiSystem) {
            const NavGrid* ng = (sys_.navGrid && sys_.navGrid->IsBaked()) ? sys_.navGrid : nullptr;
            sys_.aiSystem->Step(*sys_.scene, ng, dt);
        }
        if (sys_.netDriver) {
            sys_.netDriver->Poll(*sys_.scene, dt);
        }
        if (sys_.onBeforeScripts) {
            sys_.onBeforeScripts();
        }
        if (sys_.scripts) {
            sys_.scripts->CallLuaOnUpdate(dt);
        }

        Camera::SyncLookAtEntities(*sys_.scene);

        if (activeCamera) {
            for (const Entity& e : sys_.scene->Entities()) {
                if (e.camera.enabled && e.camera.isMain) {
                    res.hasPlayCamera = activeCamera->UpdateFromComponent(*sys_.scene, e, dt);
                    res.mainCameraEntityId = e.id;
                    break;
                }
            }
        }

        elapsedPlayTimeSec_ += static_cast<double>(dt);
        ++tickCount_;
    } else {
        Camera::SyncLookAtEntities(*sys_.scene);
    }

    if (sys_.audio && sys_.audio->IsInitialized() && activeCamera) {
        sys_.audio->UpdateListener(*activeCamera);
        sys_.audio->UpdateReverbVolumes(*sys_.scene, *activeCamera);
        sys_.audio->SyncEntityPositions(*sys_.scene);
    }

    if (sys_.input) {
        sys_.input->EndFrame();
    }

    res.elapsedPlayTimeSec = elapsedPlayTimeSec_;
    res.tickCount = tickCount_;
    return res;
}

} // namespace Pi
