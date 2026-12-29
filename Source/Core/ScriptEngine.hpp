#pragma once

#include "Core/AudioEngine.hpp"
#include "Core/InputSystem.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Scene.hpp"

#include <array>
#include <functional>
#include <memory>
#include <string>

namespace Pi {

class NavGrid;
class AiSystem;
class EnhancedInputManager;
class SaveGame;
class NetDriver;

enum class ScriptLanguage : uint8_t {
    Unknown = 0,
    Muss = 1,
    Lua = 2,
    Blueprint = 3
};

struct ScriptParticleParams {
    float position[3]{0.0f, 0.0f, 0.0f};
    float velocity[3]{0.0f, 0.0f, 0.0f};
    float colorStart[4]{1.0f, 0.6f, 0.2f, 1.0f};
    float colorEnd[4]{0.3f, 0.3f, 0.35f, 0.0f};
    float sizeStart = 0.25f;
    float sizeEnd = 1.1f;
    float lifeSec = 0.6f;
    float gravity = 0.0f;
    float drag = 1.8f;
    bool additive = false;
};

struct ScriptHudCmd {
    int kind = 0; // 0=rect, 1=line, 2=disc, 3=arc, 4=text
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
    float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f;
    int segments = 24;
    std::string text;
};

class ScriptEngine {
public:
    ScriptEngine();
    ~ScriptEngine();

    ScriptEngine(const ScriptEngine&) = delete;
    ScriptEngine& operator=(const ScriptEngine&) = delete;

    void BindContext(Scene* scene, PhysicsWorld* physics, AudioEngine* audio, InputSystem* input = nullptr);
    void SetProjectRoot(const std::string& projectRoot);
    std::string ResolveScriptPath(const std::string& rawPath) const;
    void SetSceneChangedCallback(std::function<void()> callback);
    void SetParticleCallback(std::function<void(const ScriptParticleParams&)> callback);
    void SetHudCallback(std::function<void(const ScriptHudCmd&)> callback);
    void SetViewportSizeCallback(std::function<std::pair<float, float>()> callback);
    void SetRainCallback(std::function<void(float)> callback);
    void SetPostFxCallback(std::function<void(float, float, float)> callback);
    void SetTechniqueCallback(std::function<void(uint32_t, bool)> callback);
    void SetGrassCallbacks(
        std::function<void(bool)> setEnabled,
        std::function<void(float, float, float, float, float)> stamp,
        std::function<void(const std::string&, float)> setMask = {},
        std::function<void(const std::string&, float, float, float)> setHeightmap = {});
    void SetMirrorCallback(
        std::function<void(bool, const std::array<float, 3>&, const std::array<float, 3>&, float, float, float, float, const std::vector<std::string>&)> callback);
    void SetDeformCallbacks(
        std::function<bool(uint32_t, const std::string&, const std::array<float, 3>&, const std::array<float, 3>&, float, float)> deform,
        std::function<void(uint32_t)> reset);
    void SetParciCallbacks(
        std::function<void(const Entity&, uint32_t)> burst,
        std::function<uint32_t()> getActiveCount);
    void SetLoadSceneCallback(std::function<void(const std::string&)> callback);
    void SetAnimSetTimeCallback(std::function<void(uint32_t, float)> callback);
    void SetCameraShakeCallback(std::function<void(float, float)> callback);
    void SetNavGrid(NavGrid* navGrid);
    void SetAiSystem(AiSystem* ai);
    void SetEnhancedInput(EnhancedInputManager* enhancedInput);
    void SetSaveGame(SaveGame* saveGame);
    void SetNetDriver(NetDriver* netDriver);

    std::string FindMussLibDir() const;

    // Lua 5.4.7 embedded VM
    bool InitializeLua(std::string& outError);
    void ShutdownLua();
    bool IsLuaReady() const;
    bool ExecuteLuaString(const std::string& code, std::string& outError);
    bool ExecuteLuaFile(const std::string& filePath, std::string& outError);
    bool AttachAndStartEntityLua(uint32_t entityId, const std::string& entityName, const std::string& filePath, std::string& outError);
    void ClearEntityScripts();
    void CallLuaOnStart();
    void CallLuaOnUpdate(float deltaTimeSec);

    // Muss 0.5.0 Rust FFI (in-process) + CLI runner (omrcooking/muss)
    std::string MussFfiVersion() const;
    std::string FindMussExecutable() const;
    bool IsMussAvailable() const;
    std::string MussVersion() const;
    bool CheckMussFile(const std::string& filePath, std::string& outOutput, std::string& outError);
    bool CheckMussSourceFFI(
        const std::string& source,
        const std::string& virtualPath,
        std::string& outReport,
        uint32_t& outScore,
        uint32_t& outErrors,
        uint32_t& outWarnings);
    bool EmitMussIrFile(const std::string& filePath, int optLevel, std::string& outIr, std::string& outError);
    bool EmitMussCFile(const std::string& filePath, int optLevel, std::string& outC, std::string& outError);
    bool RunMussFile(const std::string& filePath, std::string& outOutput, std::string& outError, const std::string& selfEntityName = {});

    // Unified dispatch by extension (.muss / .lua)
    static ScriptLanguage DetectLanguage(const std::string& filePath);
    bool RunScriptFile(const std::string& filePath, std::string& outError, uint32_t selfEntityId = 0, const std::string& selfEntityName = {});
    void RunStartScripts(const Scene& scene);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
