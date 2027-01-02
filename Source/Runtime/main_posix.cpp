// PiRuntime POSIX Entry Point (Linux / macOS — ZERO Qt6, ZERO Win32 dependency)
// Mounts encrypted game.pak, loads startup scene, wires World::Tick with Physics/Audio/Scripting.

#include "Core/AudioEngine.hpp"
#include "Core/Camera.hpp"
#include "Core/IRenderer.hpp"
#include "Core/Logger.hpp"
#include "Core/PakVfs.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"
#include "Core/ScriptEngine.hpp"
#include "Core/World.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    namespace fs = std::filesystem;

#ifdef __APPLE__
    Pi::GraphicsBackend backend = Pi::GraphicsBackend::Metal;
#else
    Pi::GraphicsBackend backend = Pi::GraphicsBackend::Vulkan;
#endif
    std::string scenePath;
    std::string pakPath;
    bool selfCheck = false;
    int tickFrames = 0;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--backend" && i + 1 < argc) {
            backend = Pi::ParseGraphicsBackend(argv[++i], backend);
        } else if (arg == "--scene" && i + 1 < argc) {
            scenePath = argv[++i];
        } else if (arg == "--pak" && i + 1 < argc) {
            pakPath = argv[++i];
        } else if (arg == "--self-check") {
            selfCheck = true;
        } else if (arg == "--tick-frames" && i + 1 < argc) {
            tickFrames = std::max(0, std::stoi(argv[++i]));
        }
    }

    const fs::path exeDir = (argc > 0 && argv[0]) ? fs::path(argv[0]).parent_path() : fs::current_path();
    if (pakPath.empty()) {
        const fs::path localPak = exeDir / "game.pak";
        const fs::path macPak = exeDir / "../Resources/game.pak";
        if (fs::exists(localPak)) pakPath = localPak.string();
        else if (fs::exists(macPak)) pakPath = macPak.string();
    }

    if (!pakPath.empty()) {
        std::string pakErr;
        if (!Pi::PakVfs::Instance().MountPak(pakPath, pakErr)) {
            std::cerr << "[PiRuntime] Failed to mount game.pak: " << pakErr << "\n";
            return 1;
        }
        std::cout << "[PiRuntime] Mounted encrypted game.pak (" << Pi::PakVfs::Instance().EntryCount() << " entries)\n";
    }

    std::string rErr;
    auto renderer = Pi::CreateRenderer(backend, rErr);
    if (!renderer) {
        std::cerr << "[PiRuntime] Renderer unavailable for " << Pi::GraphicsBackendName(backend) << ": " << rErr << "\n";
        return 2;
    }

    std::cout << "[PiRuntime] Ready (backend=" << Pi::GraphicsBackendName(backend)
              << ", available=" << (Pi::IsGraphicsBackendAvailableOnHost(backend) ? "yes" : "no") << ")\n";

    if (selfCheck) {
        return 0;
    }

    if (!scenePath.empty()) {
        Pi::Scene scene;
        std::string sErr;
        if (!Pi::SceneSerializer::LoadFromFile(scene, scenePath, sErr)) {
            std::cerr << "[PiRuntime] Failed to load scene '" << scenePath << "': " << sErr << "\n";
            return 3;
        }
        std::cout << "[PiRuntime] Loaded scene '" << scenePath << "' (" << scene.Entities().size() << " entities)\n";
        if (tickFrames > 0) {
            Pi::PhysicsWorld physics;
            Pi::AudioEngine audio;
            Pi::ScriptEngine scripts;
            Pi::Camera camera;
            Pi::WorldSubsystems sys{};
            sys.scene = &scene;
            sys.physics = &physics;
            sys.audio = &audio;
            sys.scripts = &scripts;
            Pi::World world(sys);
            std::string pErr;
            if (!physics.Start(scene, pErr)) {
                std::cerr << "[PiRuntime] Physics start warning: " << pErr << "\n";
            }
            world.StartPlay();
            for (int f = 0; f < tickFrames; ++f) {
                world.Tick(1.0f / 60.0f, true, &camera);
            }
            world.StopPlay();
            physics.Stop();
            std::cout << "[PiRuntime] Simulated " << tickFrames << " frames via World::Tick.\n";
        }
    }

    return 0;
}
