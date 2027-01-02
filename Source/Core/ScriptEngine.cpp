#include "Core/Blueprint.hpp"
#include "Core/AiSystem.hpp"
#include "Core/ConsoleVars.hpp"
#include "Core/EnhancedInput.hpp"
#include "Core/NetDriver.hpp"
#include "Core/SaveGame.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/Parci.hpp"
#include "Core/PakVfs.hpp"
#include "Core/SceneSerializer.hpp"
#include "Core/ScriptEngine.hpp"
#include "Core/Spline.hpp"
#include "Core/NavGrid.hpp"
#include "Core/TimeOfDay.hpp"
#include "Core/Logger.hpp"
#if defined(PI_HAS_MUSS_FFI) && PI_HAS_MUSS_FFI
#include "pi_muss_ffi.h"
#endif

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

namespace Pi {

namespace {

std::string ToLowerExt(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

bool RunProcessCapture(
    const std::string& cmdLineUtf8,
    std::string& outOutput,
    int& outExitCode,
    std::string& outError) {
    outOutput.clear();
    outExitCode = -1;

    // Disable Muss background update check inside editor invocations.
    SetEnvironmentVariableW(L"MUSS_NO_UPDATE_CHECK", L"1");

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        outError = "Failed to create stdout capture pipe.";
        return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;

    PROCESS_INFORMATION pi{};
    std::wstring cmdW = Utf8ToWide(cmdLineUtf8);

    const BOOL started = CreateProcessW(
        nullptr,
        cmdW.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    CloseHandle(writePipe);

    if (!started) {
        CloseHandle(readPipe);
        outError = "Failed to start process: " + cmdLineUtf8;
        return false;
    }

    char buffer[4096];
    DWORD bytesRead = 0;
    while (ReadFile(readPipe, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
        outOutput.append(buffer, bytesRead);
    }

    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    outExitCode = static_cast<int>(exitCode);

    CloseHandle(readPipe);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}
#endif

Entity* FindEntityByName(Scene* scene, const std::string& name) {
    if (!scene || name.empty()) return nullptr;
    for (Entity& e : scene->EntitiesMutable()) {
        if (e.name == name) return &e;
    }
    return nullptr;
}

std::vector<std::string> SplitPipe(const std::string& line) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= line.size()) {
        const size_t pos = line.find('|', start);
        if (pos == std::string::npos) {
            parts.push_back(line.substr(start));
            break;
        }
        parts.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

PrimitiveType ParsePrimitiveName(const std::string& s) {
    if (s == "Sphere")  return PrimitiveType::Sphere;
    if (s == "Pyramid") return PrimitiveType::Pyramid;
    if (s == "Plane")   return PrimitiveType::Plane;
    return PrimitiveType::Cube;
}

} // namespace

struct ScriptEngine::Impl {
    struct EntityLuaEnv {
        uint32_t entityId = 0;
        std::string entityName;
        int envRef = LUA_NOREF;
    };

    Scene* scene = nullptr;
    PhysicsWorld* physics = nullptr;
    AudioEngine* audio = nullptr;
    InputSystem* input = nullptr;
    std::string projectRoot;
    std::function<void()> onSceneChanged;
    std::function<void(const ScriptParticleParams&)> onEmitParticle;
    std::function<void(const ScriptHudCmd&)> onHudCmd;
    std::function<std::pair<float, float>()> onGetViewportSize;
    std::function<void(float)> onSetRain;
    std::function<void(float, float, float)> onSetPostFx;
    std::function<void(uint32_t, bool)> onSetTechnique;
    std::function<void(bool)> onSetGrassEnabled;
    std::function<void(float, float, float, float, float)> onStampGrass;
    std::function<void(const std::string&, float)> onSetGrassMask;
    std::function<void(const std::string&, float, float, float)> onSetGrassHeightmap;
    std::function<void(bool, const std::array<float, 3>&, const std::array<float, 3>&, float, float, float, float, const std::vector<std::string>&)> onSetMirror;
    std::function<bool(uint32_t, const std::string&, const std::array<float, 3>&, const std::array<float, 3>&, float, float)> onDeformMesh;
    std::function<void(uint32_t)> onResetDeform;
    std::function<void(const Entity&, uint32_t)> onParciBurst;
    std::function<uint32_t()> onParciActiveCount;
    std::function<void(const std::string&)> onLoadScene;
    lua_State* L = nullptr;
    std::vector<EntityLuaEnv> entityEnvs;
    uint64_t envGeneration = 0;

    bool DispatchPiCommand(const std::string& line) {
        if (line.rfind("@PI|", 0) != 0) {
            return false;
        }
        const auto parts = SplitPipe(line);
        if (parts.size() < 2) {
            return true;
        }
        const std::string& cmd = parts[1];

        auto toFloat = [](const std::string& s) -> float {
            return static_cast<float>(std::strtod(s.c_str(), nullptr));
        };

        if (cmd == "LOG" && parts.size() >= 3) {
            Logger::Instance().Info("[Muss] " + parts[2]);
        } else if (cmd == "WARN" && parts.size() >= 3) {
            Logger::Instance().Warn("[Muss] " + parts[2]);
        } else if (cmd == "ERROR" && parts.size() >= 3) {
            Logger::Instance().Error("[Muss] " + parts[2]);
        } else if (cmd == "SET_POS" && parts.size() >= 6 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->transform.position = {toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5])};
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "SET_ROT" && parts.size() >= 6 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->transform.rotationDeg = {toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5])};
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "SET_SCALE" && parts.size() >= 6 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->transform.scale = {
                    std::max(0.01f, toFloat(parts[3])),
                    std::max(0.01f, toFloat(parts[4])),
                    std::max(0.01f, toFloat(parts[5]))
                };
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "SET_COLOR" && parts.size() >= 6 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->material.baseColor = {
                    std::clamp(toFloat(parts[3]), 0.0f, 1.0f),
                    std::clamp(toFloat(parts[4]), 0.0f, 1.0f),
                    std::clamp(toFloat(parts[5]), 0.0f, 1.0f)
                };
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "SET_VISIBLE" && parts.size() >= 4 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->visible = (parts[3] != "0");
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "IMPULSE" && parts.size() >= 6 && scene && physics) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                physics->ApplyImpulse(e->id, {toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5])});
            }
        } else if (cmd == "TONE" && parts.size() >= 4 && audio) {
            audio->PlayTestTone(toFloat(parts[2]), static_cast<uint32_t>(std::max(10, std::atoi(parts[3].c_str()))));
        } else if (cmd == "SPAWN" && parts.size() >= 4 && scene) {
            Entity& created = scene->CreateEntity(parts[2], ParsePrimitiveName(parts[3]));
            created.physics.enabled = (created.primitive != PrimitiveType::Plane);
            created.physics.motionType = (created.primitive == PrimitiveType::Plane)
                ? PhysicsMotionType::Static
                : PhysicsMotionType::Dynamic;
            Logger::Instance().Info("[Muss] Spawned entity '" + created.name + "' (" + PrimitiveTypeName(created.primitive) + ").");
            if (onSceneChanged) onSceneChanged();
        } else if (cmd == "DELETE" && parts.size() >= 3 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                scene->DeleteEntity(e->id);
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "GRAVITY" && parts.size() >= 5 && scene) {
            const std::array<float, 3> g{toFloat(parts[2]), toFloat(parts[3]), toFloat(parts[4])};
            scene->Physics().gravity = g;
            if (physics) physics->SetGravity(g);
            if (onSceneChanged) onSceneChanged();
        } else if (cmd == "FORCE" && parts.size() >= 6 && scene && physics) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                physics->ApplyForce(e->id, {toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5])});
            }
        } else if (cmd == "TORQUE" && parts.size() >= 6 && scene && physics) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                physics->ApplyTorque(e->id, {toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5])});
            }
        } else if (cmd == "SET_VEL" && parts.size() >= 6 && scene && physics) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                physics->SetLinearVelocity(e->id, {toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5])});
            }
        } else if (cmd == "VEHICLE_DRIVE" && parts.size() >= 7 && scene && physics) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                physics->SetVehicleInput(e->id, toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5]), parts[6] != "0");
            }
        } else if (cmd == "CAM_MODE" && parts.size() >= 4 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->camera.enabled = true;
                e->camera.mode = static_cast<CameraMode>(std::clamp(std::atoi(parts[3].c_str()), 0, 3));
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "CAM_TARGET" && parts.size() >= 4 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->camera.enabled = true;
                e->camera.targetEntityName = parts[3];
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "RUMBLE" && parts.size() >= 5 && input) {
            input->Rumble(toFloat(parts[2]), toFloat(parts[3]), static_cast<uint32_t>(std::max(10, std::atoi(parts[4].c_str()))));
        } else if (cmd == "SET_PARENT" && parts.size() >= 4 && scene) {
            if (Entity* ch = FindEntityByName(scene, parts[2])) {
                uint32_t pid = 0;
                if (!parts[3].empty()) {
                    if (Entity* p = FindEntityByName(scene, parts[3])) pid = p->id;
                }
                scene->SetParent(ch->id, pid);
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "SET_TAG" && parts.size() >= 4 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->tag = parts[3];
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "SPAWN_PREFAB" && parts.size() >= 6 && scene) {
            uint32_t rootId = 0;
            std::string err;
            if (SceneSerializer::SpawnPrefab(*scene, parts[2], {toFloat(parts[3]), toFloat(parts[4]), toFloat(parts[5])}, rootId, err)) {
                if (onSceneChanged) onSceneChanged();
            } else {
                Logger::Instance().Error("[Muss SPAWN_PREFAB] " + err);
            }
        } else if (cmd == "APPLY_MAT" && parts.size() >= 4 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                std::string err;
                if (MaterialAsset::ApplyToEntity(*e, parts[3], err)) {
                    if (onSceneChanged) onSceneChanged();
                } else {
                    Logger::Instance().Error("[Muss APPLY_MAT] " + err);
                }
            }
        } else if (cmd == "ANIM_PLAY" && parts.size() >= 6 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->animation.enabled = true;
                e->animation.clipPath = parts[3];
                e->animation.loop = (parts[4] != "0");
                e->animation.speed = std::max(0.0f, toFloat(parts[5]));
                if (onSceneChanged) onSceneChanged();
            }
        } else if (cmd == "ANIM_PAUSE" && parts.size() >= 3 && scene) {
            if (Entity* e = FindEntityByName(scene, parts[2])) {
                e->animation.enabled = false;
                if (onSceneChanged) onSceneChanged();
            }
        }
        return true;
    }

    static Impl* Get(lua_State* L) {
        return static_cast<Impl*>(lua_touserdata(L, lua_upvalueindex(1)));
    }

    static int LuaLogInfo(lua_State* L) {
        const char* msg = luaL_checkstring(L, 1);
        Logger::Instance().Info(std::string("[Lua] ") + msg);
        return 0;
    }

    static int LuaLogWarn(lua_State* L) {
        const char* msg = luaL_checkstring(L, 1);
        Logger::Instance().Warn(std::string("[Lua] ") + msg);
        return 0;
    }

    static int LuaLogError(lua_State* L) {
        const char* msg = luaL_checkstring(L, 1);
        Logger::Instance().Error(std::string("[Lua] ") + msg);
        return 0;
    }

    static int LuaEntityCount(lua_State* L) {
        Impl* self = Get(L);
        lua_pushinteger(L, self && self->scene ? static_cast<lua_Integer>(self->scene->Entities().size()) : 0);
        return 1;
    }

    static int LuaGetPos(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            lua_pushnumber(L, e->transform.position[0]);
            lua_pushnumber(L, e->transform.position[1]);
            lua_pushnumber(L, e->transform.position[2]);
            return 3;
        }
        return 0;
    }

    static int LuaSetPos(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->transform.position[0] = static_cast<float>(luaL_checknumber(L, 2));
            e->transform.position[1] = static_cast<float>(luaL_checknumber(L, 3));
            e->transform.position[2] = static_cast<float>(luaL_checknumber(L, 4));
        }
        return 0;
    }

    static int LuaGetRot(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            lua_pushnumber(L, e->transform.rotationDeg[0]);
            lua_pushnumber(L, e->transform.rotationDeg[1]);
            lua_pushnumber(L, e->transform.rotationDeg[2]);
            return 3;
        }
        return 0;
    }

    static int LuaSetRot(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->transform.rotationDeg[0] = static_cast<float>(luaL_checknumber(L, 2));
            e->transform.rotationDeg[1] = static_cast<float>(luaL_checknumber(L, 3));
            e->transform.rotationDeg[2] = static_cast<float>(luaL_checknumber(L, 4));
        }
        return 0;
    }

    static int LuaSetScale(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->transform.scale[0] = std::max(0.01f, static_cast<float>(luaL_checknumber(L, 2)));
            e->transform.scale[1] = std::max(0.01f, static_cast<float>(luaL_checknumber(L, 3)));
            e->transform.scale[2] = std::max(0.01f, static_cast<float>(luaL_checknumber(L, 4)));
        }
        return 0;
    }

    static int LuaSetColor(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->material.baseColor[0] = std::clamp(static_cast<float>(luaL_checknumber(L, 2)), 0.0f, 1.0f);
            e->material.baseColor[1] = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f);
            e->material.baseColor[2] = std::clamp(static_cast<float>(luaL_checknumber(L, 4)), 0.0f, 1.0f);
        }
        return 0;
    }

    static int LuaImpulse(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->physics) {
            if (Entity* e = FindEntityByName(self->scene, luaL_checkstring(L, 1))) {
                const float ix = static_cast<float>(luaL_checknumber(L, 2));
                const float iy = static_cast<float>(luaL_checknumber(L, 3));
                const float iz = static_cast<float>(luaL_checknumber(L, 4));
                lua_pushboolean(L, self->physics->ApplyImpulse(e->id, {ix, iy, iz}) ? 1 : 0);
                return 1;
            }
        }
        lua_pushboolean(L, 0);
        return 1;
    }

    static int LuaPlayTone(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->audio) {
            const float freq = static_cast<float>(luaL_optnumber(L, 1, 440.0));
            const uint32_t ms = static_cast<uint32_t>(luaL_optinteger(L, 2, 250));
            lua_pushboolean(L, self->audio->PlayTestTone(freq, ms) ? 1 : 0);
            return 1;
        }
        lua_pushboolean(L, 0);
        return 1;
    }

    static int LuaForce(lua_State* L) {
        Impl* self = Get(L);
        const char* name = luaL_checkstring(L, 1);
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        if (self && self->scene && self->physics) {
            if (Entity* e = FindEntityByName(self->scene, name)) {
                self->physics->ApplyForce(e->id, {x, y, z});
            }
        }
        return 0;
    }

    static int LuaSetVel(lua_State* L) {
        Impl* self = Get(L);
        const char* name = luaL_checkstring(L, 1);
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        if (self && self->scene && self->physics) {
            if (Entity* e = FindEntityByName(self->scene, name)) {
                self->physics->SetLinearVelocity(e->id, {x, y, z});
            }
        }
        return 0;
    }

    static int LuaGetVel(lua_State* L) {
        Impl* self = Get(L);
        const char* name = luaL_checkstring(L, 1);
        std::array<float, 3> v{0.0f, 0.0f, 0.0f};
        if (self && self->scene && self->physics) {
            if (Entity* e = FindEntityByName(self->scene, name)) {
                v = self->physics->GetLinearVelocity(e->id);
            }
        }
        lua_pushnumber(L, v[0]); lua_pushnumber(L, v[1]); lua_pushnumber(L, v[2]);
        return 3;
    }

    static int LuaRaycast(lua_State* L) {
        Impl* self = Get(L);
        const float ox = static_cast<float>(luaL_checknumber(L, 1));
        const float oy = static_cast<float>(luaL_checknumber(L, 2));
        const float oz = static_cast<float>(luaL_checknumber(L, 3));
        const float dx = static_cast<float>(luaL_checknumber(L, 4));
        const float dy = static_cast<float>(luaL_checknumber(L, 5));
        const float dz = static_cast<float>(luaL_checknumber(L, 6));
        const float maxD = static_cast<float>(luaL_optnumber(L, 7, 100.0));
        if (self && self->physics) {
            const RaycastHit h = self->physics->Raycast({ox, oy, oz}, {dx, dy, dz}, maxD);
            lua_pushboolean(L, h.hit ? 1 : 0);
            lua_pushnumber(L, h.distance);
            lua_pushinteger(L, static_cast<lua_Integer>(h.entityId));
            return 3;
        }
        lua_pushboolean(L, 0); lua_pushnumber(L, 0.0); lua_pushinteger(L, 0);
        return 3;
    }

    static int LuaVehicleDrive(lua_State* L) {
        Impl* self = Get(L);
        const char* name = luaL_checkstring(L, 1);
        const float throttle = static_cast<float>(luaL_checknumber(L, 2));
        const float brake = static_cast<float>(luaL_checknumber(L, 3));
        const float steer = static_cast<float>(luaL_checknumber(L, 4));
        const bool handbrake = lua_toboolean(L, 5) != 0;
        if (self && self->scene && self->physics) {
            if (Entity* e = FindEntityByName(self->scene, name)) {
                self->physics->SetVehicleInput(e->id, throttle, brake, steer, handbrake);
            }
        }
        return 0;
    }

    static int LuaVehicleTelemetry(lua_State* L) {
        Impl* self = Get(L);
        const char* name = luaL_checkstring(L, 1);
        VehicleTelemetry t{};
        if (self && self->scene && self->physics) {
            if (Entity* e = FindEntityByName(self->scene, name)) {
                t = self->physics->GetVehicleTelemetry(e->id);
            }
        }
        lua_pushnumber(L, t.speedKmh);
        lua_pushnumber(L, t.engineRpm);
        lua_pushinteger(L, t.gear);
        lua_pushinteger(L, t.groundedWheels);
        return 4;
    }

    static int LuaKeyDown(lua_State* L) {
        Impl* self = Get(L);
        const char* key = luaL_checkstring(L, 1);
        lua_pushboolean(L, (self && self->input && self->input->IsKeyDownByName(key)) ? 1 : 0);
        return 1;
    }

    static int LuaInputThrottle(lua_State* L) {
        Impl* self = Get(L);
        lua_pushnumber(L, (self && self->input) ? self->input->GetThrottle() : 0.0);
        return 1;
    }

    static int LuaInputBrake(lua_State* L) {
        Impl* self = Get(L);
        lua_pushnumber(L, (self && self->input) ? self->input->GetBrake() : 0.0);
        return 1;
    }

    static int LuaInputSteer(lua_State* L) {
        Impl* self = Get(L);
        lua_pushnumber(L, (self && self->input) ? self->input->GetSteer() : 0.0);
        return 1;
    }

    static int LuaInputHandbrake(lua_State* L) {
        Impl* self = Get(L);
        lua_pushboolean(L, (self && self->input && self->input->GetHandbrake()) ? 1 : 0);
        return 1;
    }

    static int LuaGamepadCount(lua_State* L) {
        Impl* self = Get(L);
        lua_pushinteger(L, (self && self->input) ? static_cast<lua_Integer>(self->input->GamepadCount()) : 0);
        return 1;
    }

    static int LuaGamepadRumble(lua_State* L) {
        Impl* self = Get(L);
        const float low = static_cast<float>(luaL_checknumber(L, 1));
        const float high = static_cast<float>(luaL_checknumber(L, 2));
        const uint32_t ms = static_cast<uint32_t>(std::max(10, static_cast<int>(luaL_checkinteger(L, 3))));
        lua_pushboolean(L, (self && self->input && self->input->Rumble(low, high, ms)) ? 1 : 0);
        return 1;
    }

    static int LuaSetCameraMode(lua_State* L) {
        Impl* self = Get(L);
        const char* name = luaL_checkstring(L, 1);
        const int mode = std::clamp(static_cast<int>(luaL_checkinteger(L, 2)), 0, 3);
        if (self && self->scene) {
            if (Entity* e = FindEntityByName(self->scene, name)) {
                e->camera.enabled = true;
                e->camera.mode = static_cast<CameraMode>(mode);
                if (self->onSceneChanged) self->onSceneChanged();
            }
        }
        return 0;
    }

    static int LuaSetCameraTarget(lua_State* L) {
        Impl* self = Get(L);
        const char* camName = luaL_checkstring(L, 1);
        const char* targetName = luaL_checkstring(L, 2);
        if (self && self->scene) {
            if (Entity* e = FindEntityByName(self->scene, camName)) {
                e->camera.enabled = true;
                e->camera.targetEntityName = targetName;
                if (self->onSceneChanged) self->onSceneChanged();
            }
        }
        return 0;
    }

    static int LuaParticleEmit(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->onEmitParticle) return 0;
        ScriptParticleParams p{};
        p.position[0] = static_cast<float>(luaL_checknumber(L, 1));
        p.position[1] = static_cast<float>(luaL_checknumber(L, 2));
        p.position[2] = static_cast<float>(luaL_checknumber(L, 3));
        p.velocity[0] = static_cast<float>(luaL_checknumber(L, 4));
        p.velocity[1] = static_cast<float>(luaL_checknumber(L, 5));
        p.velocity[2] = static_cast<float>(luaL_checknumber(L, 6));
        p.sizeStart   = static_cast<float>(luaL_checknumber(L, 7));
        p.sizeEnd     = static_cast<float>(luaL_checknumber(L, 8));
        p.lifeSec     = static_cast<float>(luaL_checknumber(L, 9));
        p.colorStart[0] = static_cast<float>(luaL_checknumber(L, 10));
        p.colorStart[1] = static_cast<float>(luaL_checknumber(L, 11));
        p.colorStart[2] = static_cast<float>(luaL_checknumber(L, 12));
        p.colorStart[3] = static_cast<float>(luaL_checknumber(L, 13));
        p.additive = lua_toboolean(L, 14) != 0;
        if (lua_gettop(L) >= 15) p.gravity = static_cast<float>(luaL_optnumber(L, 15, 0.0));
        if (lua_gettop(L) >= 16) p.drag    = static_cast<float>(luaL_optnumber(L, 16, 1.8));
        if (lua_gettop(L) >= 20) {
            p.colorEnd[0] = static_cast<float>(luaL_optnumber(L, 17, p.colorStart[0]));
            p.colorEnd[1] = static_cast<float>(luaL_optnumber(L, 18, p.colorStart[1]));
            p.colorEnd[2] = static_cast<float>(luaL_optnumber(L, 19, p.colorStart[2]));
            p.colorEnd[3] = static_cast<float>(luaL_optnumber(L, 20, 0.0));
        } else {
            p.colorEnd[0] = p.colorStart[0] * 0.4f;
            p.colorEnd[1] = p.colorStart[1] * 0.4f;
            p.colorEnd[2] = p.colorStart[2] * 0.4f;
            p.colorEnd[3] = 0.0f;
        }
        self->onEmitParticle(p);
        return 0;
    }

    static int LuaSetVisible(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->visible = lua_toboolean(L, 2) != 0;
        }
        return 0;
    }

    static int LuaSetCameraFov(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->camera.fovDeg = std::clamp(static_cast<float>(luaL_checknumber(L, 2)), 25.0f, 115.0f);
        }
        return 0;
    }

    static int LuaKeyPressed(lua_State* L) {
        Impl* self = Get(L);
        const char* key = luaL_checkstring(L, 1);
        const KeyCode kc = InputSystem::KeyFromName(key);
        lua_pushboolean(L, (self && self->input && self->input->WasKeyPressed(kc)) ? 1 : 0);
        return 1;
    }

    static int LuaMousePos(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->input) {
            const auto mp = self->input->MousePosition();
            lua_pushnumber(L, mp[0]);
            lua_pushnumber(L, mp[1]);
            return 2;
        }
        lua_pushnumber(L, 0.0);
        lua_pushnumber(L, 0.0);
        return 2;
    }

    static int LuaMouseDown(lua_State* L) {
        Impl* self = Get(L);
        const int btn = std::clamp(static_cast<int>(luaL_optinteger(L, 1, 0)), 0, 2);
        lua_pushboolean(L, (self && self->input && self->input->IsMouseButtonDown(static_cast<MouseButton>(btn))) ? 1 : 0);
        return 1;
    }

    static int LuaSetMesh(lua_State* L) {
        Impl* self = Get(L);
        const char* name = luaL_checkstring(L, 1);
        const char* path = luaL_checkstring(L, 2);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, name)) {
            e->primitive = PrimitiveType::CustomMesh;
            e->meshPath = path;
            if (self->onResetDeform) self->onResetDeform(e->id);
        }
        return 0;
    }

    static int LuaSetEmissive(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->material.emissiveColor = {
                std::clamp(static_cast<float>(luaL_checknumber(L, 2)), 0.0f, 1.0f),
                std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f),
                std::clamp(static_cast<float>(luaL_checknumber(L, 4)), 0.0f, 1.0f)
            };
            e->material.emissiveIntensity = std::max(0.0f, static_cast<float>(luaL_checknumber(L, 5)));
        }
        return 0;
    }

    static int LuaCreateEntity(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) { lua_pushinteger(L, 0); return 1; }
        const char* name = luaL_checkstring(L, 1);
        const char* type = luaL_optstring(L, 2, "Cube");
        if (Entity* existing = FindEntityByName(self->scene, name)) {
            existing->transform.position = {
                static_cast<float>(luaL_optnumber(L, 3, existing->transform.position[0])),
                static_cast<float>(luaL_optnumber(L, 4, existing->transform.position[1])),
                static_cast<float>(luaL_optnumber(L, 5, existing->transform.position[2]))
            };
            existing->transform.scale = {
                static_cast<float>(luaL_optnumber(L, 6, existing->transform.scale[0])),
                static_cast<float>(luaL_optnumber(L, 7, existing->transform.scale[1])),
                static_cast<float>(luaL_optnumber(L, 8, existing->transform.scale[2]))
            };
            existing->visible = true;
            lua_pushinteger(L, static_cast<lua_Integer>(existing->id));
            return 1;
        }
        PrimitiveType prim = ParsePrimitiveName(type);
        if (std::string(type) == "Cylinder") prim = PrimitiveType::Cylinder;
        else if (std::string(type) == "Capsule") prim = PrimitiveType::Capsule;
        else if (std::string(type) == "Empty") prim = PrimitiveType::Empty;
        Entity& e = self->scene->CreateEntity(name, prim);
        e.transform.position = {
            static_cast<float>(luaL_optnumber(L, 3, 0.0)),
            static_cast<float>(luaL_optnumber(L, 4, 0.0)),
            static_cast<float>(luaL_optnumber(L, 5, 0.0))
        };
        e.transform.scale = {
            static_cast<float>(luaL_optnumber(L, 6, 1.0)),
            static_cast<float>(luaL_optnumber(L, 7, 1.0)),
            static_cast<float>(luaL_optnumber(L, 8, 1.0))
        };
        lua_pushinteger(L, static_cast<lua_Integer>(e.id));
        return 1;
    }

    static int LuaDeleteEntity(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->scene) {
            if (Entity* e = FindEntityByName(self->scene, luaL_checkstring(L, 1))) {
                self->scene->DeleteEntity(e->id);
            }
        }
        return 0;
    }

    static int LuaSetCameraOffsets(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->camera.enabled = true;
            e->camera.followOffset = {
                static_cast<float>(luaL_checknumber(L, 2)),
                static_cast<float>(luaL_checknumber(L, 3)),
                static_cast<float>(luaL_checknumber(L, 4))
            };
            if (lua_gettop(L) >= 7) {
                e->camera.lookAtOffset = {
                    static_cast<float>(luaL_optnumber(L, 5, 0.0)),
                    static_cast<float>(luaL_optnumber(L, 6, 1.2)),
                    static_cast<float>(luaL_optnumber(L, 7, 6.0))
                };
            }
            if (lua_gettop(L) >= 8) {
                e->camera.smoothSpeed = std::max(0.5f, static_cast<float>(luaL_optnumber(L, 8, 7.0)));
            }
        }
        return 0;
    }

    static int LuaSetCameraDirect(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->camera.enabled = true;
            e->camera.mode = CameraMode::LookAt;
            e->transform.position = {
                static_cast<float>(luaL_checknumber(L, 2)),
                static_cast<float>(luaL_checknumber(L, 3)),
                static_cast<float>(luaL_checknumber(L, 4))
            };
            if (Entity* tgt = FindEntityByName(self->scene, e->camera.targetEntityName)) {
                e->camera.lookAtOffset = {
                    static_cast<float>(luaL_checknumber(L, 5)) - tgt->transform.position[0],
                    static_cast<float>(luaL_checknumber(L, 6)) - tgt->transform.position[1],
                    static_cast<float>(luaL_checknumber(L, 7)) - tgt->transform.position[2]
                };
            } else {
                e->camera.lookAtOffset = {
                    static_cast<float>(luaL_checknumber(L, 5)) - e->transform.position[0],
                    static_cast<float>(luaL_checknumber(L, 6)) - e->transform.position[1],
                    static_cast<float>(luaL_checknumber(L, 7)) - e->transform.position[2] - 5.0f
                };
            }
        }
        return 0;
    }

    static int LuaSetPostFx(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onSetPostFx) {
            const float radial = static_cast<float>(luaL_checknumber(L, 1));
            const float chroma = static_cast<float>(luaL_optnumber(L, 2, 0.0));
            const float vig = static_cast<float>(luaL_optnumber(L, 3, 0.24));
            self->onSetPostFx(radial, chroma, vig);
        }
        return 0;
    }

    static int LuaSetTechnique(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onSetTechnique) {
            const int idx = static_cast<int>(luaL_checkinteger(L, 1));
            const bool en = lua_toboolean(L, 2) != 0;
            if (idx >= 0 && idx < 9) self->onSetTechnique(static_cast<uint32_t>(idx), en);
        }
        return 0;
    }

    static int LuaParciSetEnabled(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->parci.enabled = (lua_toboolean(L, 2) != 0);
        }
        return 0;
    }

    static int LuaParciSetRate(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->parci.emitRate = std::max(0.0f, static_cast<float>(luaL_checknumber(L, 2)));
        }
        return 0;
    }

    static int LuaParciSetPreset(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            const std::string p = luaL_checkstring(L, 2);
            ParciPreset preset = ParciPreset::Fire;
            if (p == "Smoke") preset = ParciPreset::Smoke;
            else if (p == "Sparks") preset = ParciPreset::Sparks;
            else if (p == "Snow") preset = ParciPreset::Snow;
            else if (p == "MagicVortex" || p == "Magic Vortex") preset = ParciPreset::MagicVortex;
            else if (p == "Explosion") preset = ParciPreset::Explosion;
            else if (p == "Fountain") preset = ParciPreset::Fountain;
            else if (p == "Custom") preset = ParciPreset::Custom;
            ParciEngine::ApplyPreset(e->parci, preset);
        }
        return 0;
    }

    static int LuaParciBurst(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onParciBurst) {
            if (Entity* e = FindEntityByName(self->scene, luaL_checkstring(L, 1))) {
                const uint32_t count = static_cast<uint32_t>(std::max<lua_Integer>(1, luaL_optinteger(L, 2, e->parci.burstCount)));
                self->onParciBurst(*e, count);
            }
        }
        return 0;
    }

    static int LuaParciCount(lua_State* L) {
        Impl* self = Get(L);
        lua_pushinteger(L, (self && self->onParciActiveCount) ? static_cast<lua_Integer>(self->onParciActiveCount()) : 0);
        return 1;
    }

    static int LuaGrassSetEnabled(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onSetGrassEnabled) self->onSetGrassEnabled(lua_toboolean(L, 1) != 0);
        return 0;
    }

    static int LuaGrassSetMask(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onSetGrassMask) {
            self->onSetGrassMask(luaL_checkstring(L, 1), static_cast<float>(luaL_optnumber(L, 2, 900.0)));
        }
        return 0;
    }

    static int LuaGrassSetHeightmap(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onSetGrassHeightmap) {
            self->onSetGrassHeightmap(
                luaL_checkstring(L, 1),
                static_cast<float>(luaL_optnumber(L, 2, 60.0)),
                static_cast<float>(luaL_optnumber(L, 3, 0.0)),
                static_cast<float>(luaL_optnumber(L, 4, 22.0)));
        }
        return 0;
    }

    static int LuaGrassStamp(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onStampGrass) {
            self->onStampGrass(
                static_cast<float>(luaL_checknumber(L, 1)),
                static_cast<float>(luaL_checknumber(L, 2)),
                static_cast<float>(luaL_checknumber(L, 3)),
                static_cast<float>(luaL_optnumber(L, 4, 0.0)),
                static_cast<float>(luaL_optnumber(L, 5, 1.0)));
        }
        return 0;
    }

    static int LuaSetMirror(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->onSetMirror) return 0;
        const bool en = lua_toboolean(L, 1) != 0;
        const std::array<float, 3> eye{
            static_cast<float>(luaL_optnumber(L, 2, 0.0)),
            static_cast<float>(luaL_optnumber(L, 3, 1.5)),
            static_cast<float>(luaL_optnumber(L, 4, 0.0))
        };
        const std::array<float, 3> tgt{
            static_cast<float>(luaL_optnumber(L, 5, 0.0)),
            static_cast<float>(luaL_optnumber(L, 6, 1.2)),
            static_cast<float>(luaL_optnumber(L, 7, -10.0))
        };
        const float rx = static_cast<float>(luaL_optnumber(L, 8, 0.0));
        const float ry = static_cast<float>(luaL_optnumber(L, 9, 0.0));
        const float rw = static_cast<float>(luaL_optnumber(L, 10, 240.0));
        const float rh = static_cast<float>(luaL_optnumber(L, 11, 72.0));
        std::vector<std::string> excludeNames;
        if (lua_isstring(L, 12)) {
            const char* raw = lua_tostring(L, 12);
            if (raw && raw[0] != '\0') {
                std::string s(raw);
                size_t start = 0;
                while (start < s.size()) {
                    size_t comma = s.find(',', start);
                    std::string tok = (comma == std::string::npos) ? s.substr(start) : s.substr(start, comma - start);
                    while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t')) tok.erase(tok.begin());
                    while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t')) tok.pop_back();
                    if (!tok.empty()) excludeNames.push_back(std::move(tok));
                    if (comma == std::string::npos) break;
                    start = comma + 1;
                }
            }
        }
        self->onSetMirror(en, eye, tgt, rx, ry, rw, rh, excludeNames);
        return 0;
    }

    static int LuaMeshDeformImpact(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene || !self->onDeformMesh) { lua_pushboolean(L, 0); return 1; }
        Entity* e = FindEntityByName(self->scene, luaL_checkstring(L, 1));
        if (!e || e->meshPath.empty()) { lua_pushboolean(L, 0); return 1; }
        const std::array<float, 3> at{
            static_cast<float>(luaL_checknumber(L, 2)),
            static_cast<float>(luaL_checknumber(L, 3)),
            static_cast<float>(luaL_checknumber(L, 4))
        };
        const std::array<float, 3> dir{
            static_cast<float>(luaL_checknumber(L, 5)),
            static_cast<float>(luaL_checknumber(L, 6)),
            static_cast<float>(luaL_checknumber(L, 7))
        };
        const float radius = static_cast<float>(luaL_optnumber(L, 8, 1.1));
        const float depth = static_cast<float>(luaL_optnumber(L, 9, 0.25));
        lua_pushboolean(L, self->onDeformMesh(e->id, e->meshPath, at, dir, radius, depth) ? 1 : 0);
        return 1;
    }

    static int LuaMeshResetDeform(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->scene && self->onResetDeform) {
            if (Entity* e = FindEntityByName(self->scene, luaL_checkstring(L, 1))) {
                self->onResetDeform(e->id);
            }
        }
        return 0;
    }

    static int LoadLuaChunkVfsOrDisk(lua_State* L, const std::string& filePath, std::string& outError) {
        std::string code;
        if (!PakVfs::ReadTextOrDisk(filePath, code, outError)) {
            return LUA_ERRFILE;
        }
        const std::string chunkName = "@" + filePath;
        const int st = luaL_loadbufferx(L, code.data(), code.size(), chunkName.c_str(), "t");
        if (st != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            outError = err ? std::string(err) : ("Failed to compile Lua script: " + filePath);
        }
        return st;
    }

    static int LuaVfsLoadfile(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        std::string err;
        if (LoadLuaChunkVfsOrDisk(L, path, err) != LUA_OK) {
            lua_pushnil(L);
            lua_pushstring(L, err.c_str());
            return 2;
        }
        return 1;
    }

    static int LuaVfsDofile(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        const int base = lua_gettop(L);
        char errBuf[512]{};
        bool failed = false;
        {
            std::string err;
            if (LoadLuaChunkVfsOrDisk(L, path, err) != LUA_OK) {
                failed = true;
                const size_t n = std::min(err.size(), sizeof(errBuf) - 1);
                std::copy_n(err.data(), n, errBuf);
                errBuf[n] = '\0';
            }
        }
        if (failed) {
            return luaL_error(L, "%s", errBuf);
        }
        lua_call(L, 0, LUA_MULTRET);
        return lua_gettop(L) - base;
    }

    static int LuaLoadScene(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onLoadScene) {
            self->onLoadScene(luaL_checkstring(L, 1));
        }
        return 0;
    }

    static int LuaFileReadText(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        std::string content;
        std::string err;
        if (!PakVfs::ReadTextOrDisk(path, content, err)) {
            lua_pushboolean(L, 0); lua_pushstring(L, ""); return 2;
        }
        if (content.size() > 8u * 1024u * 1024u) content.resize(8u * 1024u * 1024u);
        lua_pushboolean(L, 1);
        lua_pushlstring(L, content.data(), content.size());
        return 2;
    }

    static int LuaHttpPost(lua_State* L) {
#ifdef _WIN32
        const char* urlPtr = luaL_checkstring(L, 1);
        size_t bodyLen = 0;
        const char* bodyPtr = luaL_checklstring(L, 2, &bodyLen);
        const std::string url(urlPtr);
        const std::wstring wUrl = Utf8ToWide(url);

        URL_COMPONENTSW uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t host[256]{}, path[1024]{};
        uc.lpszHostName = host; uc.dwHostNameLength = 256;
        uc.lpszUrlPath = path; uc.dwUrlPathLength = 1024;
        if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) {
            lua_pushboolean(L, 0); lua_pushstring(L, "Invalid URL"); return 2;
        }

        HINTERNET hSession = WinHttpOpen(L"PiEngine/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
        if (!hSession) { lua_pushboolean(L, 0); lua_pushstring(L, "WinHttpOpen failed"); return 2; }
        WinHttpSetTimeouts(hSession, 4000, 4000, 4000, 6000);
        HINTERNET hConn = WinHttpConnect(hSession, host, uc.nPort, 0);
        if (!hConn) { WinHttpCloseHandle(hSession); lua_pushboolean(L, 0); lua_pushstring(L, "Connect failed"); return 2; }
        const DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
        if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSession); lua_pushboolean(L, 0); lua_pushstring(L, "OpenRequest failed"); return 2; }

        const wchar_t* hdr = L"Content-Type: application/x-www-form-urlencoded\r\n";
        BOOL ok = WinHttpSendRequest(hReq, hdr, static_cast<DWORD>(-1L), const_cast<char*>(bodyPtr), static_cast<DWORD>(bodyLen), static_cast<DWORD>(bodyLen), 0);
        if (ok) ok = WinHttpReceiveResponse(hReq, nullptr);
        std::string resp;
        if (ok) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0 && resp.size() < 4u * 1024u * 1024u) {
                const size_t prev = resp.size();
                resp.resize(prev + avail);
                DWORD read = 0;
                if (!WinHttpReadData(hReq, resp.data() + prev, avail, &read)) { resp.resize(prev); break; }
                resp.resize(prev + read);
            }
        }
        WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSession);
        lua_pushboolean(L, ok && !resp.empty() ? 1 : 0);
        lua_pushlstring(L, resp.data(), resp.size());
        return 2;
#else
        (void)L;
        lua_pushboolean(L, 0); lua_pushstring(L, "Unsupported platform"); return 2;
#endif
    }

    static int LuaAudioSetTone(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->audio) {
            const float freq = static_cast<float>(luaL_checknumber(L, 1));
            const float vol = static_cast<float>(luaL_checknumber(L, 2));
            self->audio->SetContinuousTone(freq, vol);
        }
        return 0;
    }

    static int LuaWeatherSetRain(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onSetRain) {
            self->onSetRain(std::clamp(static_cast<float>(luaL_checknumber(L, 1)), 0.0f, 1.0f));
        }
        return 0;
    }

    static int LuaHudSize(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->onGetViewportSize) {
            const auto sz = self->onGetViewportSize();
            lua_pushnumber(L, sz.first);
            lua_pushnumber(L, sz.second);
            return 2;
        }
        lua_pushnumber(L, 1280.0);
        lua_pushnumber(L, 720.0);
        return 2;
    }

    static int LuaHudRect(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->onHudCmd) return 0;
        ScriptHudCmd c{};
        c.kind = 0;
        c.x = static_cast<float>(luaL_checknumber(L, 1));
        c.y = static_cast<float>(luaL_checknumber(L, 2));
        c.w = static_cast<float>(luaL_checknumber(L, 3));
        c.h = static_cast<float>(luaL_checknumber(L, 4));
        c.r = static_cast<float>(luaL_checknumber(L, 5));
        c.g = static_cast<float>(luaL_checknumber(L, 6));
        c.b = static_cast<float>(luaL_checknumber(L, 7));
        c.a = static_cast<float>(luaL_checknumber(L, 8));
        c.p0 = static_cast<float>(luaL_optnumber(L, 9, 0.0)); // skewPx
        self->onHudCmd(c);
        return 0;
    }

    static int LuaHudLine(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->onHudCmd) return 0;
        ScriptHudCmd c{};
        c.kind = 1;
        c.x = static_cast<float>(luaL_checknumber(L, 1));
        c.y = static_cast<float>(luaL_checknumber(L, 2));
        c.w = static_cast<float>(luaL_checknumber(L, 3));
        c.h = static_cast<float>(luaL_checknumber(L, 4));
        c.p0 = static_cast<float>(luaL_checknumber(L, 5)); // thickness
        c.r = static_cast<float>(luaL_checknumber(L, 6));
        c.g = static_cast<float>(luaL_checknumber(L, 7));
        c.b = static_cast<float>(luaL_checknumber(L, 8));
        c.a = static_cast<float>(luaL_checknumber(L, 9));
        self->onHudCmd(c);
        return 0;
    }

    static int LuaHudDisc(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->onHudCmd) return 0;
        ScriptHudCmd c{};
        c.kind = 2;
        c.x = static_cast<float>(luaL_checknumber(L, 1));
        c.y = static_cast<float>(luaL_checknumber(L, 2));
        c.w = static_cast<float>(luaL_checknumber(L, 3)); // radius
        c.r = static_cast<float>(luaL_checknumber(L, 4));
        c.g = static_cast<float>(luaL_checknumber(L, 5));
        c.b = static_cast<float>(luaL_checknumber(L, 6));
        c.a = static_cast<float>(luaL_checknumber(L, 7));
        c.segments = static_cast<int>(luaL_optinteger(L, 8, 24));
        self->onHudCmd(c);
        return 0;
    }

    static int LuaHudArc(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->onHudCmd) return 0;
        ScriptHudCmd c{};
        c.kind = 3;
        c.x = static_cast<float>(luaL_checknumber(L, 1));
        c.y = static_cast<float>(luaL_checknumber(L, 2));
        c.w = static_cast<float>(luaL_checknumber(L, 3));  // radius
        c.p0 = static_cast<float>(luaL_checknumber(L, 4)); // startDeg
        c.p1 = static_cast<float>(luaL_checknumber(L, 5)); // endDeg
        c.p2 = static_cast<float>(luaL_checknumber(L, 6)); // thickness
        c.r = static_cast<float>(luaL_checknumber(L, 7));
        c.g = static_cast<float>(luaL_checknumber(L, 8));
        c.b = static_cast<float>(luaL_checknumber(L, 9));
        c.a = static_cast<float>(luaL_checknumber(L, 10));
        c.segments = static_cast<int>(luaL_optinteger(L, 11, 24));
        self->onHudCmd(c);
        return 0;
    }

    static int LuaHudText(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->onHudCmd) return 0;
        ScriptHudCmd c{};
        c.kind = 4;
        c.text = luaL_checkstring(L, 1);
        c.x = static_cast<float>(luaL_checknumber(L, 2));
        c.y = static_cast<float>(luaL_checknumber(L, 3));
        c.p0 = static_cast<float>(luaL_optnumber(L, 4, 1.0)); // scale
        c.r = static_cast<float>(luaL_optnumber(L, 5, 1.0));
        c.g = static_cast<float>(luaL_optnumber(L, 6, 1.0));
        c.b = static_cast<float>(luaL_optnumber(L, 7, 1.0));
        c.a = static_cast<float>(luaL_optnumber(L, 8, 1.0));
        c.p1 = static_cast<float>(luaL_optinteger(L, 9, 0)); // 0=left,1=center,2=right
        self->onHudCmd(c);
        return 0;
    }

    static int LuaSetParent(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) { lua_pushboolean(L, 0); return 1; }
        Entity* child = FindEntityByName(self->scene, luaL_checkstring(L, 1));
        if (!child) { lua_pushboolean(L, 0); return 1; }
        const char* parentName = luaL_optstring(L, 2, "");
        uint32_t parentId = 0;
        if (parentName && parentName[0] != '\0') {
            Entity* parent = FindEntityByName(self->scene, parentName);
            if (!parent) { lua_pushboolean(L, 0); return 1; }
            parentId = parent->id;
        }
        const bool ok = self->scene->SetParent(child->id, parentId);
        if (ok && self->onSceneChanged) self->onSceneChanged();
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int LuaGetParent(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) { lua_pushstring(L, ""); return 1; }
        if (Entity* child = FindEntityByName(self->scene, luaL_checkstring(L, 1))) {
            if (child->parentId != 0) {
                if (Entity* p = self->scene->FindEntity(child->parentId)) {
                    lua_pushstring(L, p->name.c_str());
                    return 1;
                }
            }
        }
        lua_pushstring(L, "");
        return 1;
    }

    static int LuaSetTag(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->tag = luaL_optstring(L, 2, "");
            if (self->onSceneChanged) self->onSceneChanged();
        }
        return 0;
    }

    static int LuaGetTag(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            lua_pushstring(L, e->tag.c_str());
            return 1;
        }
        lua_pushstring(L, "");
        return 1;
    }

    static int LuaFindByTag(lua_State* L) {
        Impl* self = Get(L);
        lua_newtable(L);
        if (!self || !self->scene) return 1;
        const std::string tag = luaL_checkstring(L, 1);
        const std::vector<uint32_t> ids = self->scene->FindEntitiesByTag(tag);
        int idx = 1;
        for (uint32_t id : ids) {
            if (const Entity* e = self->scene->FindEntity(id)) {
                lua_pushstring(L, e->name.c_str());
                lua_rawseti(L, -2, idx++);
            }
        }
        return 1;
    }

    static int LuaGetWorldPos(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->scene) {
            if (Entity* e = FindEntityByName(self->scene, luaL_checkstring(L, 1))) {
                const TransformComponent wt = self->scene->ComputeWorldTransform(e->id);
                lua_pushnumber(L, wt.position[0]);
                lua_pushnumber(L, wt.position[1]);
                lua_pushnumber(L, wt.position[2]);
                return 3;
            }
        }
        return 0;
    }

    static int LuaPrefabSpawn(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) { lua_pushstring(L, ""); return 1; }
        const char* pathPtr = luaL_checkstring(L, 1);
        const std::array<float, 3> pos{
            static_cast<float>(luaL_optnumber(L, 2, 0.0)),
            static_cast<float>(luaL_optnumber(L, 3, 0.0)),
            static_cast<float>(luaL_optnumber(L, 4, 0.0))
        };
        const std::string path(pathPtr);
        uint32_t rootId = 0;
        std::string err;
        if (SceneSerializer::SpawnPrefab(*self->scene, path, pos, rootId, err)) {
            if (const Entity* root = self->scene->FindEntity(rootId)) {
                if (self->onSceneChanged) self->onSceneChanged();
                lua_pushstring(L, root->name.c_str());
                return 1;
            }
        } else {
            Logger::Instance().Error("[Lua prefab_spawn] " + err);
        }
        lua_pushstring(L, "");
        return 1;
    }

    static int LuaApplyMaterial(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) { lua_pushboolean(L, 0); return 1; }
        Entity* e = FindEntityByName(self->scene, luaL_checkstring(L, 1));
        if (!e) { lua_pushboolean(L, 0); return 1; }
        std::string err;
        const bool ok = MaterialAsset::ApplyToEntity(*e, luaL_checkstring(L, 2), err);
        if (ok && self->onSceneChanged) self->onSceneChanged();
        if (!ok) Logger::Instance().Error("[Lua entity_apply_material] " + err);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int LuaAnimPlay(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->animation.enabled = true;
            if (lua_gettop(L) >= 2 && lua_isstring(L, 2)) {
                e->animation.clipPath = lua_tostring(L, 2);
            }
            if (lua_gettop(L) >= 3) e->animation.loop = lua_toboolean(L, 3) != 0;
            if (lua_gettop(L) >= 4) e->animation.speed = std::max(0.0f, static_cast<float>(luaL_checknumber(L, 4)));
            if (self->onSceneChanged) self->onSceneChanged();
        }
        return 0;
    }

    static int LuaAnimPause(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->animation.enabled = false;
            if (self->onSceneChanged) self->onSceneChanged();
        }
        return 0;
    }

    static int LuaAnimSetTime(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            // Forwarded via scene callback / player hook if bound
            const float t = static_cast<float>(luaL_checknumber(L, 2));
            if (self->onAnimSetTime) self->onAnimSetTime(e->id, t);
        }
        return 0;
    }

    static int LuaSplineEval(lua_State* L) {
        Impl* self = Get(L);
        if (const Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            const float t = static_cast<float>(luaL_checknumber(L, 2));
            const auto pt = SplineEvaluator::EvaluatePoint(e->spline, t);
            lua_pushnumber(L, pt[0]);
            lua_pushnumber(L, pt[1]);
            lua_pushnumber(L, pt[2]);
            return 3;
        }
        lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0);
        return 3;
    }

    static int LuaSplineLength(lua_State* L) {
        Impl* self = Get(L);
        if (const Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            lua_pushnumber(L, SplineEvaluator::ApproximateLength(e->spline, 10));
            return 1;
        }
        lua_pushnumber(L, 0.0);
        return 1;
    }

    static int LuaSplineSetSpeed(lua_State* L) {
        Impl* self = Get(L);
        if (Entity* e = FindEntityByName(self ? self->scene : nullptr, luaL_checkstring(L, 1))) {
            e->spline.speed = static_cast<float>(luaL_checknumber(L, 2));
        }
        return 0;
    }

    static int LuaNavBake(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->navGrid || !self->scene) { lua_pushboolean(L, 0); return 1; }
        NavGridConfig cfg;
        cfg.halfExtent = static_cast<float>(luaL_optnumber(L, 1, self->scene->Lighting().grassHalfExtent));
        cfg.cellSize = static_cast<float>(luaL_optnumber(L, 2, 1.5));
        cfg.heightmapPngPath = self->scene->Lighting().grassHeightmapPath;
        cfg.minY = self->scene->Lighting().grassMinY;
        cfg.maxY = self->scene->Lighting().grassMaxY;
        std::string err;
        lua_pushboolean(L, self->navGrid->Bake(*self->scene, cfg, err) ? 1 : 0);
        return 1;
    }

    static int LuaNavGetNextPoint(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->navGrid || !self->navGrid->IsBaked()) {
            lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0); lua_pushboolean(L, 0);
            return 4;
        }
        const float sx = static_cast<float>(luaL_checknumber(L, 1));
        const float sz = static_cast<float>(luaL_checknumber(L, 2));
        const float gx = static_cast<float>(luaL_checknumber(L, 3));
        const float gz = static_cast<float>(luaL_checknumber(L, 4));
        std::vector<std::array<float, 3>> path;
        if (self->navGrid->FindPath({sx, 0.0f, sz}, {gx, 0.0f, gz}, path) && !path.empty()) {
            const auto& pt = path.size() > 1 ? path[1] : path[0];
            lua_pushnumber(L, pt[0]); lua_pushnumber(L, pt[1]); lua_pushnumber(L, pt[2]); lua_pushboolean(L, 1);
            return 4;
        }
        lua_pushnumber(L, gx); lua_pushnumber(L, 0.0); lua_pushnumber(L, gz); lua_pushboolean(L, 0);
        return 4;
    }

    static int LuaNavFindPath(lua_State* L) {
        Impl* self = Get(L);
        lua_newtable(L);
        if (!self || !self->navGrid || !self->navGrid->IsBaked()) return 1;
        const float sx = static_cast<float>(luaL_checknumber(L, 1));
        const float sy = static_cast<float>(luaL_checknumber(L, 2));
        const float sz = static_cast<float>(luaL_checknumber(L, 3));
        const float gx = static_cast<float>(luaL_checknumber(L, 4));
        const float gy = static_cast<float>(luaL_checknumber(L, 5));
        const float gz = static_cast<float>(luaL_checknumber(L, 6));
        std::vector<std::array<float, 3>> path;
        if (self->navGrid->FindPath({sx, sy, sz}, {gx, gy, gz}, path)) {
            for (size_t i = 0; i < path.size(); ++i) {
                lua_newtable(L);
                lua_pushnumber(L, path[i][0]); lua_setfield(L, -2, "x");
                lua_pushnumber(L, path[i][1]); lua_setfield(L, -2, "y");
                lua_pushnumber(L, path[i][2]); lua_setfield(L, -2, "z");
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
        }
        return 1;
    }

    static int LuaUiSetText(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) return 0;
        const char* targetPtr = luaL_checkstring(L, 1);
        const char* textPtr = luaL_checkstring(L, 2);
        const std::string target(targetPtr);
        const std::string text(textPtr);
        if (Entity* e = self->scene->FindEntityByName(target)) {
            e->ui.text = text;
        }
        return 0;
    }

    static int LuaCvarSet(lua_State* L) {
        const char* namePtr = luaL_checkstring(L, 1);
        const float val = static_cast<float>(luaL_checknumber(L, 2));
        const std::string name(namePtr);
        if (name == "r.scalability") {
            ConsoleVars::Instance().ApplyScalabilityPreset(static_cast<int>(std::lround(val)));
            return 0;
        }
        ConsoleVars::Instance().SetFloat(name, val);
        return 0;
    }

    static int LuaCvarGet(lua_State* L) {
        const std::string name = luaL_checkstring(L, 1);
        lua_pushnumber(L, static_cast<lua_Number>(ConsoleVars::Instance().GetFloat(name, 0.0f)));
        return 1;
    }

    static SaveGame& ActiveSave(Impl* self) {
        return (self && self->saveGame) ? *self->saveGame : self->ownedSaveGame;
    }

    static int LuaSaveSetNumber(lua_State* L) {
        ActiveSave(Get(L)).SetNumber(luaL_checkstring(L, 1), luaL_checknumber(L, 2));
        return 0;
    }
    static int LuaSaveGetNumber(lua_State* L) {
        const double fb = (lua_gettop(L) >= 2) ? luaL_checknumber(L, 2) : 0.0;
        lua_pushnumber(L, ActiveSave(Get(L)).GetNumber(luaL_checkstring(L, 1), fb));
        return 1;
    }
    static int LuaSaveSetString(lua_State* L) {
        ActiveSave(Get(L)).SetString(luaL_checkstring(L, 1), luaL_checkstring(L, 2));
        return 0;
    }
    static int LuaSaveGetString(lua_State* L) {
        const std::string fb = (lua_gettop(L) >= 2) ? luaL_checkstring(L, 2) : "";
        lua_pushstring(L, ActiveSave(Get(L)).GetString(luaL_checkstring(L, 1), fb).c_str());
        return 1;
    }
    static int LuaSaveSetBool(lua_State* L) {
        ActiveSave(Get(L)).SetBool(luaL_checkstring(L, 1), lua_toboolean(L, 2) != 0);
        return 0;
    }
    static int LuaSaveGetBool(lua_State* L) {
        const bool fb = (lua_gettop(L) >= 2) && (lua_toboolean(L, 2) != 0);
        lua_pushboolean(L, ActiveSave(Get(L)).GetBool(luaL_checkstring(L, 1), fb) ? 1 : 0);
        return 1;
    }
    static int LuaSaveWrite(lua_State* L) {
        Impl* self = Get(L);
        std::string err;
        if (self && self->scene) ActiveSave(self).CaptureEntityTransforms(*self->scene);
        const bool ok = ActiveSave(self).SaveSlot(luaL_checkstring(L, 1), err);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    static int LuaSaveLoad(lua_State* L) {
        Impl* self = Get(L);
        std::string err;
        const bool ok = ActiveSave(self).LoadSlot(luaL_checkstring(L, 1), err);
        if (ok && self && self->scene) ActiveSave(self).ApplyEntityTransforms(*self->scene);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    static int LuaSaveExists(lua_State* L) {
        lua_pushboolean(L, SaveGame::SlotExists(luaL_checkstring(L, 1)) ? 1 : 0);
        return 1;
    }
    static int LuaSaveDelete(lua_State* L) {
        lua_pushboolean(L, SaveGame::DeleteSlot(luaL_checkstring(L, 1)) ? 1 : 0);
        return 1;
    }

    static int LuaInputContextEnable(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->enhancedInput) {
            self->enhancedInput->SetContextEnabled(luaL_checkstring(L, 1), lua_toboolean(L, 2) != 0);
        }
        return 0;
    }
    static int LuaInputActionTriggered(lua_State* L) {
        Impl* self = Get(L);
        const bool v = (self && self->enhancedInput) ? self->enhancedInput->IsActionTriggered(luaL_checkstring(L, 1)) : false;
        lua_pushboolean(L, v ? 1 : 0);
        return 1;
    }
    static int LuaInputAxisValue(lua_State* L) {
        Impl* self = Get(L);
        const float v = (self && self->enhancedInput) ? self->enhancedInput->GetAxis1D(luaL_checkstring(L, 1)) : 0.0f;
        lua_pushnumber(L, static_cast<lua_Number>(v));
        return 1;
    }

    static int LuaAiEmitNoise(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->aiSystem) return 0;
        const float x = static_cast<float>(luaL_checknumber(L, 1));
        const float y = static_cast<float>(luaL_checknumber(L, 2));
        const float z = static_cast<float>(luaL_checknumber(L, 3));
        const float radius = static_cast<float>(luaL_checknumber(L, 4));
        uint32_t srcId = 0;
        if (lua_gettop(L) >= 5 && lua_isstring(L, 5) && self->scene) {
            if (const Entity* e = self->scene->FindEntityByName(lua_tostring(L, 5))) srcId = e->id;
        }
        self->aiSystem->EmitNoise({x, y, z}, radius, srcId);
        return 0;
    }
    static int LuaAiGetPerceivedTarget(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->aiSystem || !self->scene) { lua_pushstring(L, ""); return 1; }
        const Entity* obs = self->scene->FindEntityByName(luaL_checkstring(L, 1));
        if (!obs) { lua_pushstring(L, ""); return 1; }
        const uint32_t tid = self->aiSystem->GetPerceivedTarget(obs->id);
        if (tid == 0) { lua_pushstring(L, ""); return 1; }
        if (const Entity* te = self->scene->FindEntity(tid)) {
            lua_pushstring(L, te->name.c_str());
            return 1;
        }
        lua_pushstring(L, "");
        return 1;
    }
    static int LuaAiSetBehavior(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) return 0;
        if (Entity* e = self->scene->FindEntityByName(luaL_checkstring(L, 1))) {
            const std::string mode = luaL_checkstring(L, 2);
            if (mode == "Idle") e->ai.behaviorMode = AiBehaviorMode::Idle;
            else if (mode == "Patrol") e->ai.behaviorMode = AiBehaviorMode::Patrol;
            else if (mode == "ChasePerceived") e->ai.behaviorMode = AiBehaviorMode::ChasePerceived;
            else if (mode == "BehaviorTree") e->ai.behaviorMode = AiBehaviorMode::BehaviorTree;
        }
        return 0;
    }

    static int LuaAudioSetBusVolume(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->audio) return 0;
        const char* bPtr = luaL_checkstring(L, 1);
        const float v = static_cast<float>(luaL_checknumber(L, 2));
        const std::string b(bPtr);
        AudioBus bus = AudioBus::SFX;
        if (b == "Master" || b == "master") bus = AudioBus::Master;
        else if (b == "Music" || b == "music") bus = AudioBus::Music;
        else if (b == "Ambient" || b == "ambient") bus = AudioBus::Ambient;
        self->audio->SetBusVolume(bus, v);
        return 0;
    }
    static int LuaAudioSetReverb(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->audio) self->audio->SetReverbMix(static_cast<float>(luaL_checknumber(L, 1)));
        return 0;
    }
    static int LuaAudioSetLowPass(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->audio) self->audio->SetLowPassHz(static_cast<float>(luaL_checknumber(L, 1)));
        return 0;
    }
    static int LuaSpriteSetFrame(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) return 0;
        if (Entity* e = self->scene->FindEntityByName(luaL_checkstring(L, 1))) {
            e->sprite.frame = static_cast<int>(luaL_checkinteger(L, 2));
        }
        return 0;
    }
    static int LuaSpritePlay(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) return 0;
        if (Entity* e = self->scene->FindEntityByName(luaL_checkstring(L, 1))) {
            e->sprite.playing = (lua_toboolean(L, 2) != 0);
        }
        return 0;
    }

    static int LuaNetHost(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->netDriver) { lua_pushboolean(L, 0); return 1; }
        std::string err;
        const bool ok = self->netDriver->Host(static_cast<uint16_t>(luaL_checkinteger(L, 1)), err);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    static int LuaNetConnect(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->netDriver) { lua_pushboolean(L, 0); return 1; }
        std::string err;
        const bool ok = self->netDriver->Connect(luaL_checkstring(L, 1), static_cast<uint16_t>(luaL_checkinteger(L, 2)), err);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    static int LuaNetDisconnect(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->netDriver) self->netDriver->Disconnect();
        return 0;
    }
    static int LuaNetSendRpc(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->netDriver) { lua_pushboolean(L, 0); return 1; }
        const char* modePtr = luaL_checkstring(L, 1);
        const char* rpcNamePtr = luaL_checkstring(L, 2);
        const char* payloadPtr = luaL_optstring(L, 3, "");
        const std::string modeStr(modePtr);
        RpcMode mode = RpcMode::Server;
        if (modeStr == "Client" || modeStr == "client") mode = RpcMode::Client;
        else if (modeStr == "NetMulticast" || modeStr == "multicast") mode = RpcMode::NetMulticast;
        const bool ok = self->netDriver->SendRpc(mode, rpcNamePtr, payloadPtr);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    static int LuaNetPeerCount(lua_State* L) {
        Impl* self = Get(L);
        lua_pushinteger(L, (self && self->netDriver) ? static_cast<lua_Integer>(self->netDriver->PeerCount()) : 0);
        return 1;
    }
    static int LuaNetIsServer(lua_State* L) {
        Impl* self = Get(L);
        lua_pushboolean(L, (self && self->netDriver && self->netDriver->IsServer()) ? 1 : 0);
        return 1;
    }

    static int LuaUiSetValue(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) return 0;
        const char* targetPtr = luaL_checkstring(L, 1);
        const float val = static_cast<float>(luaL_checknumber(L, 2));
        if (Entity* e = self->scene->FindEntityByName(targetPtr)) {
            e->ui.value = std::clamp(val, 0.0f, 1.0f);
        }
        return 0;
    }

    static int LuaUiSetVisible(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) return 0;
        const char* targetPtr = luaL_checkstring(L, 1);
        const bool vis = (lua_toboolean(L, 2) != 0);
        if (Entity* e = self->scene->FindEntityByName(targetPtr)) {
            e->ui.enabled = vis;
        }
        return 0;
    }

    static int LuaUiSetColor(lua_State* L) {
        Impl* self = Get(L);
        if (!self || !self->scene) return 0;
        const char* targetPtr = luaL_checkstring(L, 1);
        const float r = static_cast<float>(luaL_checknumber(L, 2));
        const float g = static_cast<float>(luaL_checknumber(L, 3));
        const float b = static_cast<float>(luaL_checknumber(L, 4));
        const float a = (lua_gettop(L) >= 5) ? static_cast<float>(luaL_checknumber(L, 5)) : 1.0f;
        const std::string target(targetPtr);
        if (Entity* e = self->scene->FindEntityByName(target)) {
            e->ui.accentColor = {std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f), std::clamp(a, 0.0f, 1.0f)};
        }
        return 0;
    }

    static int LuaCameraShake(lua_State* L) {
        Impl* self = Get(L);
        const float trauma = static_cast<float>(luaL_checknumber(L, 1));
        const float dur = static_cast<float>(luaL_optnumber(L, 2, 0.55));
        if (self && self->onCameraShake) self->onCameraShake(trauma, dur);
        return 0;
    }

    static int LuaWorldSetTimeOfDay(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->scene) {
            self->scene->Lighting().timeOfDayHours = static_cast<float>(luaL_checknumber(L, 1));
            TimeOfDay::ApplyToLighting(self->scene->Lighting(), self->scene);
        }
        return 0;
    }

    static int LuaWorldGetTimeOfDay(lua_State* L) {
        Impl* self = Get(L);
        lua_pushnumber(L, (self && self->scene) ? self->scene->Lighting().timeOfDayHours : 12.0);
        return 1;
    }

    static int LuaWorldSetDayCycle(lua_State* L) {
        Impl* self = Get(L);
        if (self && self->scene) {
            self->scene->Lighting().dayCycleEnabled = (lua_toboolean(L, 1) != 0);
            if (lua_gettop(L) >= 2) {
                self->scene->Lighting().dayCycleSpeed = static_cast<float>(luaL_checknumber(L, 2));
            }
        }
        return 0;
    }

    std::function<void(uint32_t, float)> onAnimSetTime;
    std::function<void(float, float)> onCameraShake;
    NavGrid* navGrid = nullptr;
    AiSystem* aiSystem = nullptr;
    EnhancedInputManager* enhancedInput = nullptr;
    SaveGame* saveGame = nullptr;
    NetDriver* netDriver = nullptr;
    SaveGame ownedSaveGame;

    void RegisterBinding(const char* name, lua_CFunction fn) {
        lua_pushlightuserdata(L, this);
        lua_pushcclosure(L, fn, 1);
        lua_setglobal(L, name);
    }

    void RegisterApi() {
        RegisterBinding("log", LuaLogInfo);
        RegisterBinding("log_warn", LuaLogWarn);
        RegisterBinding("log_error", LuaLogError);
        RegisterBinding("scene_entity_count", LuaEntityCount);
        RegisterBinding("entity_get_pos", LuaGetPos);
        RegisterBinding("entity_set_pos", LuaSetPos);
        RegisterBinding("entity_get_rot", LuaGetRot);
        RegisterBinding("entity_set_rot", LuaSetRot);
        RegisterBinding("entity_set_scale", LuaSetScale);
        RegisterBinding("entity_set_color", LuaSetColor);
        RegisterBinding("entity_impulse", LuaImpulse);
        RegisterBinding("entity_force", LuaForce);
        RegisterBinding("entity_set_vel", LuaSetVel);
        RegisterBinding("entity_get_vel", LuaGetVel);
        RegisterBinding("physics_raycast", LuaRaycast);
        RegisterBinding("vehicle_drive", LuaVehicleDrive);
        RegisterBinding("vehicle_telemetry", LuaVehicleTelemetry);
        RegisterBinding("input_key_down", LuaKeyDown);
        RegisterBinding("input_throttle", LuaInputThrottle);
        RegisterBinding("input_brake", LuaInputBrake);
        RegisterBinding("input_steer", LuaInputSteer);
        RegisterBinding("input_handbrake", LuaInputHandbrake);
        RegisterBinding("gamepad_count", LuaGamepadCount);
        RegisterBinding("gamepad_rumble", LuaGamepadRumble);
        RegisterBinding("camera_set_mode", LuaSetCameraMode);
        RegisterBinding("camera_set_target", LuaSetCameraTarget);
        RegisterBinding("camera_set_fov", LuaSetCameraFov);
        RegisterBinding("camera_set_offsets", LuaSetCameraOffsets);
        RegisterBinding("camera_set_direct", LuaSetCameraDirect);
        RegisterBinding("camera_set_mirror", LuaSetMirror);
        RegisterBinding("entity_set_visible", LuaSetVisible);
        RegisterBinding("entity_set_mesh", LuaSetMesh);
        RegisterBinding("entity_set_emissive", LuaSetEmissive);
        RegisterBinding("entity_create", LuaCreateEntity);
        RegisterBinding("entity_delete", LuaDeleteEntity);
        RegisterBinding("entity_set_parent", LuaSetParent);
        RegisterBinding("entity_get_parent", LuaGetParent);
        RegisterBinding("entity_set_tag", LuaSetTag);
        RegisterBinding("entity_get_tag", LuaGetTag);
        RegisterBinding("entity_find_by_tag", LuaFindByTag);
        RegisterBinding("entity_get_world_pos", LuaGetWorldPos);
        RegisterBinding("prefab_spawn", LuaPrefabSpawn);
        RegisterBinding("entity_apply_material", LuaApplyMaterial);
        RegisterBinding("anim_play", LuaAnimPlay);
        RegisterBinding("anim_pause", LuaAnimPause);
        RegisterBinding("anim_set_time", LuaAnimSetTime);
        RegisterBinding("spline_eval", LuaSplineEval);
        RegisterBinding("spline_length", LuaSplineLength);
        RegisterBinding("spline_set_speed", LuaSplineSetSpeed);
        RegisterBinding("nav_bake", LuaNavBake);
        RegisterBinding("nav_get_next_point", LuaNavGetNextPoint);
        RegisterBinding("nav_find_path", LuaNavFindPath);
        RegisterBinding("camera_shake", LuaCameraShake);
        RegisterBinding("world_set_time_of_day", LuaWorldSetTimeOfDay);
        RegisterBinding("world_get_time_of_day", LuaWorldGetTimeOfDay);
        RegisterBinding("world_set_day_cycle", LuaWorldSetDayCycle);
        RegisterBinding("ui_set_text", LuaUiSetText);
        RegisterBinding("ui_set_value", LuaUiSetValue);
        RegisterBinding("ui_set_visible", LuaUiSetVisible);
        RegisterBinding("ui_set_color", LuaUiSetColor);
        RegisterBinding("cvar_set", LuaCvarSet);
        RegisterBinding("cvar_get", LuaCvarGet);
        RegisterBinding("save_set_number", LuaSaveSetNumber);
        RegisterBinding("save_get_number", LuaSaveGetNumber);
        RegisterBinding("save_set_string", LuaSaveSetString);
        RegisterBinding("save_get_string", LuaSaveGetString);
        RegisterBinding("save_set_bool", LuaSaveSetBool);
        RegisterBinding("save_get_bool", LuaSaveGetBool);
        RegisterBinding("save_write", LuaSaveWrite);
        RegisterBinding("save_load", LuaSaveLoad);
        RegisterBinding("save_exists", LuaSaveExists);
        RegisterBinding("save_delete", LuaSaveDelete);
        RegisterBinding("input_context_enable", LuaInputContextEnable);
        RegisterBinding("input_action_triggered", LuaInputActionTriggered);
        RegisterBinding("input_axis_value", LuaInputAxisValue);
        RegisterBinding("ai_emit_noise", LuaAiEmitNoise);
        RegisterBinding("ai_get_perceived_target", LuaAiGetPerceivedTarget);
        RegisterBinding("ai_set_behavior", LuaAiSetBehavior);
        RegisterBinding("audio_set_bus_volume", LuaAudioSetBusVolume);
        RegisterBinding("audio_set_reverb", LuaAudioSetReverb);
        RegisterBinding("audio_set_lowpass", LuaAudioSetLowPass);
        RegisterBinding("sprite_set_frame", LuaSpriteSetFrame);
        RegisterBinding("sprite_play", LuaSpritePlay);
        RegisterBinding("net_host", LuaNetHost);
        RegisterBinding("net_connect", LuaNetConnect);
        RegisterBinding("net_disconnect", LuaNetDisconnect);
        RegisterBinding("net_send_rpc", LuaNetSendRpc);
        RegisterBinding("net_peer_count", LuaNetPeerCount);
        RegisterBinding("net_is_server", LuaNetIsServer);
        RegisterBinding("input_key_pressed", LuaKeyPressed);
        RegisterBinding("input_mouse_pos", LuaMousePos);
        RegisterBinding("input_mouse_down", LuaMouseDown);
        RegisterBinding("render_set_post_fx", LuaSetPostFx);
        RegisterBinding("render_set_technique", LuaSetTechnique);
        RegisterBinding("grass_set_enabled", LuaGrassSetEnabled);
        RegisterBinding("grass_set_mask", LuaGrassSetMask);
        RegisterBinding("grass_set_heightmap", LuaGrassSetHeightmap);
        RegisterBinding("grass_stamp", LuaGrassStamp);
        RegisterBinding("mesh_deform_impact", LuaMeshDeformImpact);
        RegisterBinding("mesh_reset_deform", LuaMeshResetDeform);
        RegisterBinding("load_scene", LuaLoadScene);
        RegisterBinding("file_read_text", LuaFileReadText);
        RegisterBinding("http_post", LuaHttpPost);
        RegisterBinding("particle_emit", LuaParticleEmit);
        RegisterBinding("parci_set_enabled", LuaParciSetEnabled);
        RegisterBinding("parci_set_rate", LuaParciSetRate);
        RegisterBinding("parci_set_preset", LuaParciSetPreset);
        RegisterBinding("parci_burst", LuaParciBurst);
        RegisterBinding("parci_count", LuaParciCount);
        RegisterBinding("weather_set_rain", LuaWeatherSetRain);
        RegisterBinding("hud_size", LuaHudSize);
        RegisterBinding("hud_rect", LuaHudRect);
        RegisterBinding("hud_line", LuaHudLine);
        RegisterBinding("hud_disc", LuaHudDisc);
        RegisterBinding("hud_arc", LuaHudArc);
        RegisterBinding("hud_text", LuaHudText);
        RegisterBinding("audio_set_tone", LuaAudioSetTone);
        RegisterBinding("play_tone", LuaPlayTone);
    }
};

ScriptEngine::ScriptEngine() : impl_(std::make_unique<Impl>()) {}

ScriptEngine::~ScriptEngine() {
    ShutdownLua();
}

void ScriptEngine::BindContext(Scene* scene, PhysicsWorld* physics, AudioEngine* audio, InputSystem* input) {
    impl_->scene = scene;
    impl_->physics = physics;
    impl_->audio = audio;
    impl_->input = input;

#ifdef _WIN32
    // Point Muss stdlib/dep resolver straight to our real Pi Engine library (pi_engine.muss).
    const std::string libDir = FindMussLibDir();
    if (!libDir.empty()) {
        const std::wstring wDir = Utf8ToWide(libDir);
        const std::wstring wDep = Utf8ToWide("pi_engine=" + libDir);
        SetEnvironmentVariableW(L"MUSS_STDLIB_PATH", wDir.c_str());
        SetEnvironmentVariableW(L"MUSS_DEP_PATHS", wDep.c_str());
    }
#endif
}

void ScriptEngine::SetSceneChangedCallback(std::function<void()> callback) {
    impl_->onSceneChanged = std::move(callback);
}

void ScriptEngine::SetParticleCallback(std::function<void(const ScriptParticleParams&)> callback) {
    impl_->onEmitParticle = std::move(callback);
}

void ScriptEngine::SetHudCallback(std::function<void(const ScriptHudCmd&)> callback) {
    impl_->onHudCmd = std::move(callback);
}

void ScriptEngine::SetViewportSizeCallback(std::function<std::pair<float, float>()> callback) {
    impl_->onGetViewportSize = std::move(callback);
}

void ScriptEngine::SetRainCallback(std::function<void(float)> callback) {
    impl_->onSetRain = std::move(callback);
}

void ScriptEngine::SetPostFxCallback(std::function<void(float, float, float)> callback) {
    impl_->onSetPostFx = std::move(callback);
}

void ScriptEngine::SetTechniqueCallback(std::function<void(uint32_t, bool)> callback) {
    impl_->onSetTechnique = std::move(callback);
}

void ScriptEngine::SetGrassCallbacks(
    std::function<void(bool)> setEnabled,
    std::function<void(float, float, float, float, float)> stamp,
    std::function<void(const std::string&, float)> setMask,
    std::function<void(const std::string&, float, float, float)> setHeightmap) {
    impl_->onSetGrassEnabled = std::move(setEnabled);
    impl_->onStampGrass = std::move(stamp);
    impl_->onSetGrassMask = std::move(setMask);
    impl_->onSetGrassHeightmap = std::move(setHeightmap);
}

void ScriptEngine::SetMirrorCallback(
    std::function<void(bool, const std::array<float, 3>&, const std::array<float, 3>&, float, float, float, float, const std::vector<std::string>&)> callback) {
    impl_->onSetMirror = std::move(callback);
}

void ScriptEngine::SetDeformCallbacks(
    std::function<bool(uint32_t, const std::string&, const std::array<float, 3>&, const std::array<float, 3>&, float, float)> deform,
    std::function<void(uint32_t)> reset) {
    impl_->onDeformMesh = std::move(deform);
    impl_->onResetDeform = std::move(reset);
}

void ScriptEngine::SetParciCallbacks(
    std::function<void(const Entity&, uint32_t)> burst,
    std::function<uint32_t()> getActiveCount) {
    impl_->onParciBurst = std::move(burst);
    impl_->onParciActiveCount = std::move(getActiveCount);
}

void ScriptEngine::SetLoadSceneCallback(std::function<void(const std::string&)> callback) {
    impl_->onLoadScene = std::move(callback);
}

void ScriptEngine::SetAnimSetTimeCallback(std::function<void(uint32_t, float)> callback) {
    impl_->onAnimSetTime = std::move(callback);
}

void ScriptEngine::SetCameraShakeCallback(std::function<void(float, float)> callback) {
    impl_->onCameraShake = std::move(callback);
}

void ScriptEngine::SetNavGrid(NavGrid* navGrid) {
    impl_->navGrid = navGrid;
}

void ScriptEngine::SetAiSystem(AiSystem* ai) {
    impl_->aiSystem = ai;
}

void ScriptEngine::SetEnhancedInput(EnhancedInputManager* enhancedInput) {
    impl_->enhancedInput = enhancedInput;
}

void ScriptEngine::SetSaveGame(SaveGame* saveGame) {
    impl_->saveGame = saveGame;
}

void ScriptEngine::SetNetDriver(NetDriver* netDriver) {
    impl_->netDriver = netDriver;
}

std::string ScriptEngine::FindMussLibDir() const {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
#ifdef _WIN32
    wchar_t exeBuf[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exeBuf, MAX_PATH) > 0) {
        const fs::path exeDir = fs::path(exeBuf).parent_path();
        candidates.push_back(exeDir / "MussLib");
        candidates.push_back(exeDir.parent_path() / "Source" / "MussLib");
    }
#endif
    candidates.push_back(fs::current_path() / "MussLib");
    candidates.push_back(fs::current_path() / "Source" / "MussLib");
    for (const auto& dir : candidates) {
        if (fs::exists(dir / "pi_engine.muss")) {
            return dir.string();
        }
    }
    return {};
}

bool ScriptEngine::InitializeLua(std::string& outError) {
    ShutdownLua();
    impl_->L = luaL_newstate();
    if (!impl_->L) {
        outError = "Failed to allocate Lua 5.4.7 state.";
        Logger::Instance().Error(outError);
        return false;
    }
    luaL_openlibs(impl_->L);
    // Override loadfile/dofile so scripts load transparently from encrypted .pak archives
    lua_register(impl_->L, "loadfile", &ScriptEngine::Impl::LuaVfsLoadfile);
    lua_register(impl_->L, "dofile", &ScriptEngine::Impl::LuaVfsDofile);
    impl_->RegisterApi();
    Logger::Instance().Info(std::string("Lua scripting ready: ") + LUA_RELEASE);
    return true;
}

void ScriptEngine::ShutdownLua() {
    impl_->entityEnvs.clear();
    ++impl_->envGeneration;
    if (impl_->L) {
        lua_close(impl_->L);
        impl_->L = nullptr;
    }
}

void ScriptEngine::ClearEntityScripts() {
    if (impl_->L) {
        for (const auto& entry : impl_->entityEnvs) {
            if (entry.envRef != LUA_NOREF) {
                luaL_unref(impl_->L, LUA_REGISTRYINDEX, entry.envRef);
            }
        }
    }
    impl_->entityEnvs.clear();
    ++impl_->envGeneration;
}

void ScriptEngine::SetProjectRoot(const std::string& projectRoot) {
    impl_->projectRoot = projectRoot;
}

std::string ScriptEngine::ResolveScriptPath(const std::string& rawPath) const {
    if (rawPath.empty()) return rawPath;
    if (PakVfs::Instance().HasMountedPaks() && PakVfs::Instance().Exists(rawPath)) {
        return rawPath;
    }
    std::error_code ec;
    const std::filesystem::path p(std::u8string_view(reinterpret_cast<const char8_t*>(rawPath.data()), rawPath.size()));
    if (p.is_absolute() || std::filesystem::exists(p, ec)) {
        return rawPath;
    }
    if (!impl_->projectRoot.empty()) {
        const std::filesystem::path root(std::u8string_view(
            reinterpret_cast<const char8_t*>(impl_->projectRoot.data()), impl_->projectRoot.size()));
        const std::filesystem::path joined = root / p;
        if (std::filesystem::exists(joined, ec)) {
            const std::u8string u = std::filesystem::weakly_canonical(joined, ec).generic_u8string();
            return std::string(reinterpret_cast<const char*>(u.data()), u.size());
        }
    }
    if (PakVfs::Instance().HasMountedPaks()) {
        const std::string dataPrefixed = "Data/" + rawPath;
        if (PakVfs::Instance().Exists(dataPrefixed)) {
            return dataPrefixed;
        }
    }
    return rawPath;
}

bool ScriptEngine::AttachAndStartEntityLua(
    uint32_t entityId,
    const std::string& entityName,
    const std::string& filePath,
    std::string& outError) {
    if (!impl_->L && !InitializeLua(outError)) {
        return false;
    }

    const std::string resolvedPath = ResolveScriptPath(filePath);
    lua_State* L = impl_->L;
    if (DetectLanguage(resolvedPath) == ScriptLanguage::Blueprint) {
        BlueprintGraph bp;
        if (!bp.LoadFromFileOrPak(resolvedPath, outError)) {
            Logger::Instance().Error("[Blueprint:" + entityName + "] " + outError);
            return false;
        }
        const BlueprintCompileResult comp = bp.CompileToLua();
        if (!comp.ok) {
            outError = comp.errors.empty() ? "Blueprint compile failed." : comp.errors.front();
            Logger::Instance().Error("[Blueprint:" + entityName + "] " + outError);
            return false;
        }
        const std::string chunkName = "@" + resolvedPath;
        if (luaL_loadbufferx(L, comp.luaCode.data(), comp.luaCode.size(), chunkName.c_str(), "t") != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            outError = err ? std::string(err) : "Failed to load compiled Blueprint Lua.";
            lua_pop(L, 1);
            Logger::Instance().Error("[Blueprint:" + entityName + "] " + outError);
            return false;
        }
    } else if (ScriptEngine::Impl::LoadLuaChunkVfsOrDisk(L, resolvedPath, outError) != LUA_OK) {
        if (lua_gettop(L) > 0 && lua_isstring(L, -1)) lua_pop(L, 1);
        Logger::Instance().Error("[Lua:" + entityName + "] " + outError);
        return false;
    }

    // Create isolated environment table inheriting _G so multiple entities never collide.
    lua_newtable(L); // env
    lua_pushstring(L, entityName.c_str());
    lua_setfield(L, -2, "self_name");
    lua_pushinteger(L, static_cast<lua_Integer>(entityId));
    lua_setfield(L, -2, "self_id");

    lua_newtable(L); // metatable
    lua_getglobal(L, "_G");
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2); // setmetatable(env, mt)

    // Store registry ref to env before binding as chunk _ENV (upvalue 1).
    lua_pushvalue(L, -1);
    const int envRef = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_setupvalue(L, -2, 1); // consumes env

    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        outError = err ? std::string(err) : "Unknown Lua runtime error.";
        lua_pop(L, 1);
        luaL_unref(L, LUA_REGISTRYINDEX, envRef);
        Logger::Instance().Error("[Lua:" + entityName + "] " + outError);
        return false;
    }

    // Remove previous binding for same entityId if any.
    for (auto it = impl_->entityEnvs.begin(); it != impl_->entityEnvs.end(); ++it) {
        if (it->entityId == entityId) {
            if (it->envRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, it->envRef);
            impl_->entityEnvs.erase(it);
            break;
        }
    }
    impl_->entityEnvs.push_back({entityId, entityName, envRef});
    ++impl_->envGeneration;

    // Call env.on_start(self_name) immediately.
    lua_rawgeti(L, LUA_REGISTRYINDEX, envRef);
    lua_getfield(L, -1, "on_start");
    if (lua_isfunction(L, -1)) {
        lua_pushstring(L, entityName.c_str());
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            Logger::Instance().Error("[Lua:" + entityName + " on_start] " + (err ? err : "error"));
            lua_pop(L, 1);
        }
    } else {
        lua_pop(L, 1);
    }
    lua_pop(L, 1); // pop env
    return true;
}

bool ScriptEngine::IsLuaReady() const {
    return impl_->L != nullptr;
}

bool ScriptEngine::ExecuteLuaString(const std::string& code, std::string& outError) {
    if (!impl_->L && !InitializeLua(outError)) {
        return false;
    }
    if (luaL_dostring(impl_->L, code.c_str()) != LUA_OK) {
        const char* err = lua_tostring(impl_->L, -1);
        outError = err ? std::string(err) : "Unknown Lua runtime error.";
        lua_pop(impl_->L, 1);
        Logger::Instance().Error("[Lua] " + outError);
        return false;
    }
    return true;
}

bool ScriptEngine::ExecuteLuaFile(const std::string& filePath, std::string& outError) {
    if (!impl_->L && !InitializeLua(outError)) {
        return false;
    }
    const std::string resolvedPath = ResolveScriptPath(filePath);
    if (ScriptEngine::Impl::LoadLuaChunkVfsOrDisk(impl_->L, resolvedPath, outError) != LUA_OK) {
        if (lua_gettop(impl_->L) > 0 && lua_isstring(impl_->L, -1)) lua_pop(impl_->L, 1);
        Logger::Instance().Error("[Lua] " + outError);
        return false;
    }
    if (lua_pcall(impl_->L, 0, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(impl_->L, -1);
        outError = err ? std::string(err) : ("Failed to execute Lua script: " + resolvedPath);
        lua_pop(impl_->L, 1);
        Logger::Instance().Error("[Lua] " + outError);
        return false;
    }
    return true;
}

void ScriptEngine::CallLuaOnStart() {
    if (!impl_->L) return;
    lua_getglobal(impl_->L, "on_start");
    if (lua_isfunction(impl_->L, -1)) {
        if (lua_pcall(impl_->L, 0, 0, 0) != LUA_OK) {
            const char* err = lua_tostring(impl_->L, -1);
            Logger::Instance().Error(std::string("[Lua on_start] ") + (err ? err : "error"));
            lua_pop(impl_->L, 1);
        }
    } else {
        lua_pop(impl_->L, 1);
    }
}

void ScriptEngine::CallLuaOnUpdate(float deltaTimeSec) {
    if (!impl_->L) return;
    lua_State* L = impl_->L;

    // Step per-entity isolated Lua scripts using a snapshot so scene switches/clears cannot invalidate iterators.
    const uint64_t startGen = impl_->envGeneration;
    const auto envSnapshot = impl_->entityEnvs;
    for (const auto& entry : envSnapshot) {
        if (!impl_->L || impl_->envGeneration != startGen) break;
        lua_rawgeti(L, LUA_REGISTRYINDEX, entry.envRef);
        lua_getfield(L, -1, "on_update");
        if (lua_isfunction(L, -1)) {
            lua_pushnumber(L, static_cast<lua_Number>(deltaTimeSec));
            lua_pushstring(L, entry.entityName.c_str());
            if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
                const char* err = lua_tostring(L, -1);
                Logger::Instance().Error("[Lua:" + entry.entityName + " on_update] " + (err ? err : "error"));
                lua_pop(L, 1);
            }
        } else {
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    if (!impl_->L || impl_->envGeneration != startGen) return;

    // Legacy global on_update fallback.
    lua_getglobal(L, "on_update");
    if (lua_isfunction(L, -1)) {
        lua_pushnumber(L, static_cast<lua_Number>(deltaTimeSec));
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            Logger::Instance().Error(std::string("[Lua on_update] ") + (err ? err : "error"));
            lua_pop(L, 1);
        }
    } else {
        lua_pop(L, 1);
    }
}

std::string ScriptEngine::FindMussExecutable() const {
#ifdef _WIN32
    // 1. Check standard per-user install location (~/.muss/bin/muss.exe)
    char* userProfile = nullptr;
    size_t len = 0;
    if (_dupenv_s(&userProfile, &len, "USERPROFILE") == 0 && userProfile) {
        const std::filesystem::path candidate = std::filesystem::path(userProfile) / ".muss" / "bin" / "muss.exe";
        std::free(userProfile);
        if (std::filesystem::exists(candidate)) {
            return candidate.string();
        }
    }
    // 2. Check PATH
    wchar_t found[MAX_PATH]{};
    if (SearchPathW(nullptr, L"muss.exe", nullptr, MAX_PATH, found, nullptr) > 0) {
        const int sz = WideCharToMultiByte(CP_UTF8, 0, found, -1, nullptr, 0, nullptr, nullptr);
        if (sz > 1) {
            std::string out(static_cast<size_t>(sz - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, found, -1, out.data(), sz, nullptr, nullptr);
            return out;
        }
    }
#endif
    return {};
}

bool ScriptEngine::IsMussAvailable() const {
    return !FindMussExecutable().empty();
}

std::string ScriptEngine::MussVersion() const {
    const std::string exe = FindMussExecutable();
    if (exe.empty()) return {};
#ifdef _WIN32
    std::string out, err;
    int code = -1;
    if (RunProcessCapture("\"" + exe + "\" --version", out, code, err) && code == 0) {
        while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) {
            out.pop_back();
        }
        return out;
    }
#endif
    return "muss";
}

bool ScriptEngine::RunMussFile(const std::string& filePath, std::string& outOutput, std::string& outError, const std::string& selfEntityName) {
    const std::string exe = FindMussExecutable();
    if (exe.empty()) {
        outError = "muss.exe not found (expected in %USERPROFILE%\\.muss\\bin or PATH).";
        Logger::Instance().Error("[Muss] " + outError);
        return false;
    }
#ifdef _WIN32
    const std::wstring wSelf = Utf8ToWide(selfEntityName);
    SetEnvironmentVariableW(L"PI_SELF_ENTITY", wSelf.c_str());
    // Export live scene snapshot so pi_engine.muss query helpers (pi_entity_count, pi_get_pos_*, pi_exists) read real state.
    if (impl_->scene) {
        const std::filesystem::path statePath = std::filesystem::temp_directory_path() / "pi_engine_state.tsv";
        std::ofstream sf(statePath, std::ios::binary | std::ios::trunc);
        if (sf.is_open()) {
            for (const Entity& e : impl_->scene->Entities()) {
                sf << e.name << '|'
                   << e.transform.position[0] << '|' << e.transform.position[1] << '|' << e.transform.position[2] << '|'
                   << e.transform.rotationDeg[0] << '|' << e.transform.rotationDeg[1] << '|' << e.transform.rotationDeg[2] << '|'
                   << e.transform.scale[0] << '|' << e.transform.scale[1] << '|' << e.transform.scale[2] << '|'
                   << e.material.baseColor[0] << '|' << e.material.baseColor[1] << '|' << e.material.baseColor[2] << '\n';
            }
            sf.close();
            const std::wstring wState = Utf8ToWide(statePath.string());
            SetEnvironmentVariableW(L"PI_ENGINE_STATE", wState.c_str());
        }
    }

    const std::string resolvedPath = ResolveScriptPath(filePath);
    int exitCode = -1;
    if (!RunProcessCapture("\"" + exe + "\" run \"" + resolvedPath + "\"", outOutput, exitCode, outError)) {
        Logger::Instance().Error("[Muss] " + outError);
        return false;
    }
    if (!outOutput.empty()) {
        std::istringstream iss(outOutput);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            if (exitCode == 0 && impl_->DispatchPiCommand(line)) {
                continue;
            }
            if (exitCode == 0) Logger::Instance().Info("[Muss] " + line);
            else Logger::Instance().Error("[Muss] " + line);
        }
    }
    if (exitCode != 0) {
        outError = "muss run exited with code " + std::to_string(exitCode);
        return false;
    }
    return true;
#else
    (void)filePath; (void)outOutput;
    outError = "Muss execution is currently wired on Windows.";
    return false;
#endif
}

std::string ScriptEngine::MussFfiVersion() const {
#if defined(PI_HAS_MUSS_FFI) && PI_HAS_MUSS_FFI
    const char* v = pi_muss_version();
    return v ? std::string(v) : std::string("muss (FFI)");
#else
    return std::string("muss (unavailable on this target)");
#endif
}

bool ScriptEngine::CheckMussSourceFFI(
    const std::string& source,
    const std::string& virtualPath,
    std::string& outReport,
    uint32_t& outScore,
    uint32_t& outErrors,
    uint32_t& outWarnings) {
#if defined(PI_HAS_MUSS_FFI) && PI_HAS_MUSS_FFI
    char* reportPtr = nullptr;
    const int32_t ok = pi_muss_check_source(
        source.c_str(),
        virtualPath.c_str(),
        &reportPtr,
        &outScore,
        &outErrors,
        &outWarnings);
    if (reportPtr) {
        outReport = reportPtr;
        pi_muss_free_string(reportPtr);
    } else {
        outReport.clear();
    }
    return ok != 0;
#else
    (void)source; (void)virtualPath;
    outReport = "Muss FFI unavailable on this platform.";
    outScore = 0; outErrors = 0; outWarnings = 0;
    return false;
#endif
}

bool ScriptEngine::EmitMussIrFile(const std::string& filePath, int optLevel, std::string& outIr, std::string& outError) {
#if defined(PI_HAS_MUSS_FFI) && PI_HAS_MUSS_FFI
    std::string source;
    if (!PakVfs::ReadTextOrDisk(filePath, source, outError)) {
        outError = "Failed to open Muss file: " + filePath;
        return false;
    }

    char* irPtr = nullptr;
    char* errPtr = nullptr;
    const int32_t ok = pi_muss_emit_llvm_ir(source.c_str(), filePath.c_str(), optLevel, &irPtr, &errPtr);
    if (irPtr) {
        outIr = irPtr;
        pi_muss_free_string(irPtr);
    }
    if (errPtr) {
        outError = errPtr;
        pi_muss_free_string(errPtr);
    }
    if (ok == 0) {
        Logger::Instance().Error("[Muss FFI] IR emit failed: " + outError);
        return false;
    }
    return true;
#else
    (void)filePath; (void)optLevel; (void)outIr;
    outError = "Muss FFI unavailable on this platform.";
    return false;
#endif
}

bool ScriptEngine::EmitMussCFile(const std::string& filePath, int optLevel, std::string& outC, std::string& outError) {
#if defined(PI_HAS_MUSS_FFI) && PI_HAS_MUSS_FFI
    std::string source;
    if (!PakVfs::ReadTextOrDisk(filePath, source, outError)) {
        outError = "Failed to open Muss file: " + filePath;
        return false;
    }

    char* cPtr = nullptr;
    char* errPtr = nullptr;
    const int32_t ok = pi_muss_emit_c(source.c_str(), filePath.c_str(), optLevel, &cPtr, &errPtr);
    if (cPtr) {
        outC = cPtr;
        pi_muss_free_string(cPtr);
    }
    if (errPtr) {
        outError = errPtr;
        pi_muss_free_string(errPtr);
    }
    if (ok == 0) {
        Logger::Instance().Error("[Muss FFI] C emit failed: " + outError);
        return false;
    }
    return true;
#else
    (void)filePath; (void)optLevel; (void)outC;
    outError = "Muss FFI unavailable on this platform.";
    return false;
#endif
}

bool ScriptEngine::CheckMussFile(const std::string& filePath, std::string& outOutput, std::string& outError) {
    std::string source;
    if (!PakVfs::ReadTextOrDisk(filePath, source, outError)) {
        outError = "Failed to open Muss file: " + filePath;
        Logger::Instance().Error("[Muss FFI] " + outError);
        return false;
    }

    uint32_t score = 0, errors = 0, warnings = 0;
    const bool clean = CheckMussSourceFFI(source, filePath, outOutput, score, errors, warnings);

    std::istringstream iss(outOutput);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) {
            if (clean) Logger::Instance().Info("[Muss FFI] " + line);
            else Logger::Instance().Error("[Muss FFI] " + line);
        }
    }

    if (!clean) {
        outError = "Muss FFI check failed (" + std::to_string(errors) + " error(s), " +
            std::to_string(warnings) + " warning(s)).";
        return false;
    }
    return true;
}

ScriptLanguage ScriptEngine::DetectLanguage(const std::string& filePath) {
    const std::string ext = ToLowerExt(filePath);
    if (ext == ".muss") return ScriptLanguage::Muss;
    if (ext == ".lua")  return ScriptLanguage::Lua;
    if (ext == ".piblueprint") return ScriptLanguage::Blueprint;
    return ScriptLanguage::Unknown;
}

bool ScriptEngine::RunScriptFile(const std::string& filePath, std::string& outError, uint32_t selfEntityId, const std::string& selfEntityName) {
    const std::string resolvedPath = ResolveScriptPath(filePath);
    const ScriptLanguage lang = DetectLanguage(resolvedPath);
    if (lang == ScriptLanguage::Lua || lang == ScriptLanguage::Blueprint) {
        if (!selfEntityName.empty()) {
            return AttachAndStartEntityLua(selfEntityId, selfEntityName, resolvedPath, outError);
        }
        if (lang == ScriptLanguage::Blueprint) {
            BlueprintGraph bp;
            if (!bp.LoadFromFileOrPak(resolvedPath, outError)) return false;
            const BlueprintCompileResult comp = bp.CompileToLua();
            if (!comp.ok) {
                outError = comp.errors.empty() ? "Blueprint compile failed." : comp.errors.front();
                return false;
            }
            return ExecuteLuaString(comp.luaCode, outError);
        }
        return ExecuteLuaFile(resolvedPath, outError);
    }
    if (lang == ScriptLanguage::Muss) {
        std::string out;
        return RunMussFile(resolvedPath, out, outError, selfEntityName);
    }
    outError = "Unsupported script extension (expected .piblueprint, .muss, or .lua): " + filePath;
    Logger::Instance().Error(outError);
    return false;
}

void ScriptEngine::RunStartScripts(const Scene& scene) {
    ClearEntityScripts();
    struct StartScriptEntry {
        uint32_t id = 0;
        std::string name;
        std::string scriptPath;
    };
    std::vector<StartScriptEntry> toRun;
    toRun.reserve(scene.Entities().size());
    for (const Entity& entity : scene.Entities()) {
        if (!entity.script.enabled || !entity.script.runOnStart || entity.script.scriptPath.empty()) {
            continue;
        }
        toRun.push_back({entity.id, entity.name, entity.script.scriptPath});
    }
    for (const auto& item : toRun) {
        std::string err;
        RunScriptFile(item.scriptPath, err, item.id, item.name);
    }
    CallLuaOnStart();
}

} // namespace Pi
