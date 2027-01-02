#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/ExportGameDialog.hpp"
#include "Editor/FilePanelWidget.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/ProjectManager.hpp"
#include "Core/AudioEngine.hpp"
#include "Core/BuildingGenerator.hpp"
#include "Core/CameraPath.hpp"
#include "Core/ConsoleVars.hpp"
#include "Core/DX12Renderer.hpp"
#include "Core/EngineSelfTest.hpp"
#include "Core/EnvironmentScatter.hpp"
#include "Core/ImageIO.hpp"
#include "Core/IRenderer.hpp"
#include "Core/Logger.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/ModelImporter.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/MovieRenderQueue.hpp"
#include "Core/Parci.hpp"
#include "Core/PbrTextureGenerator.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"
#include "Core/ScriptEngine.hpp"
#include "Core/SplineMeshGenerator.hpp"
#include "Core/TerrainGenerator.hpp"
#include "Core/TerrainSculptor.hpp"
#include "Core/UsdLoader.hpp"
#include "Core/VideoEncoder.hpp"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace Pi {

QJsonObject MainWindow::DispatchMcpTool(const std::string& name, const QJsonObject& args) {
    auto ok = [](QJsonObject o = {}) { o["ok"] = true; return o; };
    auto fail = [](const QString& msg) { return QJsonObject{{"isError", true}, {"error", msg}}; };

    auto readVec3 = [](const QJsonObject& obj, const char* key, std::array<float, 3>& out) {
        if (!obj.contains(key) || !obj.value(key).isArray()) return false;
        const QJsonArray a = obj.value(key).toArray();
        if (a.size() < 3) return false;
        out = {static_cast<float>(a[0].toDouble()), static_cast<float>(a[1].toDouble()), static_cast<float>(a[2].toDouble())};
        return true;
    };
    auto vec3Json = [](const std::array<float, 3>& v) {
        return QJsonArray{v[0], v[1], v[2]};
    };
    auto findTarget = [&](const QString& t) -> Entity* {
        bool isNum = false;
        const uint32_t id = t.toUInt(&isNum);
        if (isNum) {
            if (Entity* e = scene_.FindEntity(id)) return e;
        }
        const std::string s = t.toStdString();
        for (Entity& e : scene_.EntitiesMutable()) {
            if (e.name == s) return &e;
        }
        return nullptr;
    };
    auto refreshUi = [&]() {
        RebuildHierarchy();
        RefreshInspector();
        RefreshLightingControls();
        RefreshWorldControls();
        UpdateHudOverlayText();
        MarkDirty(true);
    };

    if (name == "pi_batch") {
        const QJsonArray calls = args.value("calls").toArray();
        int succeeded = 0, failed = 0;
        QJsonArray errors;
        for (const QJsonValue& v : calls) {
            const QJsonObject c = v.toObject();
            const std::string cn = c.value("name").toString().toStdString();
            if (cn == "pi_batch") continue;
            const QJsonObject r = DispatchMcpTool(cn, c.value("arguments").toObject());
            if (r.value("isError").toBool(false)) {
                ++failed;
                errors.append(r.value("error"));
            } else {
                ++succeeded;
            }
        }
        refreshUi();
        return ok(QJsonObject{{"succeeded", succeeded}, {"failed", failed}, {"errors", errors}});
    }

    if (name == "pi_scene_info") {
        const RenderStats st = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
        const char* sim = (simState_ == SimulationState::Playing) ? "Playing"
                        : (simState_ == SimulationState::Paused) ? "Paused" : "Edit";
        return ok(QJsonObject{
            {"simulationState", sim},
            {"entityCount", static_cast<int>(scene_.Entities().size())},
            {"scenePath", QString::fromStdString(currentScenePath_)},
            {"fps", st.fps},
            {"frameTimeMs", st.frameTimeMs},
            {"drawCalls", static_cast<int>(st.drawCalls)},
            {"triangles", static_cast<int>(st.triangles)},
            {"visibleEntities", static_cast<int>(st.visibleEntities)},
            {"culledEntities", static_cast<int>(st.culledEntities)},
            {"fogDensity", scene_.Lighting().fogDensity},
            {"shadowOrthoSize", scene_.Lighting().shadowOrthoSize}
        });
    }

    if (name == "pi_list_entities") {
        QJsonArray list;
        for (const Entity& e : scene_.Entities()) {
            list.append(QJsonObject{
                {"id", static_cast<int>(e.id)},
                {"name", QString::fromStdString(e.name)},
                {"type", PrimitiveTypeName(e.primitive)},
                {"visible", e.visible},
                {"position", vec3Json(e.transform.position)},
                {"rotation", vec3Json(e.transform.rotationDeg)},
                {"scale", vec3Json(e.transform.scale)},
                {"meshPath", QString::fromStdString(e.meshPath)},
                {"scriptPath", QString::fromStdString(e.script.scriptPath)},
                {"vehicleEnabled", e.vehicle.enabled},
                {"lightEnabled", e.light.enabled},
                {"cameraEnabled", e.camera.enabled}
            });
        }
        return ok(QJsonObject{{"entities", list}});
    }

    if (name == "pi_clear_scene") {
        if (simState_ != SimulationState::Edit) OnStopSimulation();
        scene_.Clear();
        selectedEntityId_ = 0;
        lastTerrainHeightmapPath_.clear();
        scene_.Lighting().grassEnabled = false;
        scene_.Lighting().grassHeightmapPath.clear();
        if (viewportWindow_) {
            viewportWindow_->SetLockedEntityId(0);
            viewportWindow_->SetDebugNavPath({});
            viewportWindow_->SetGrassEnabled(false);
            viewportWindow_->SetGrassMask("", 900.0f);
            viewportWindow_->SetGrassHeightmap("", 60.0f, 0.0f, 22.0f);
        }
        refreshUi();
        return ok();
    }

    if (name == "pi_create_entity") {
        const std::string entName = args.value("name").toString("Entity").toStdString();
        const QString typeStr = (args.contains("type") ? args.value("type") : args.value("primitive")).toString("Cube").toLower();
        PrimitiveType pType = PrimitiveType::Cube;
        bool makeLight = false; LightType lType = LightType::Point;
        bool makeCam = false;
        if (typeStr == "sphere") pType = PrimitiveType::Sphere;
        else if (typeStr == "capsule") pType = PrimitiveType::Capsule;
        else if (typeStr == "cylinder") pType = PrimitiveType::Cylinder;
        else if (typeStr == "pyramid") pType = PrimitiveType::Pyramid;
        else if (typeStr == "plane") pType = PrimitiveType::Plane;
        else if (typeStr == "custommesh" || typeStr == "mesh") pType = PrimitiveType::CustomMesh;
        else if (typeStr == "empty") pType = PrimitiveType::Empty;
        else if (typeStr == "directionallight") { pType = PrimitiveType::Empty; makeLight = true; lType = LightType::Directional; }
        else if (typeStr == "pointlight") { pType = PrimitiveType::Empty; makeLight = true; lType = LightType::Point; }
        else if (typeStr == "spotlight") { pType = PrimitiveType::Empty; makeLight = true; lType = LightType::Spot; }
        else if (typeStr == "camera") { pType = PrimitiveType::Empty; makeCam = true; }

        Entity& e = scene_.CreateEntity(entName, pType);
        if (args.contains("meshPath")) e.meshPath = args.value("meshPath").toString().toStdString();
        if (args.contains("visible")) e.visible = args.value("visible").toBool(true);
        readVec3(args, "position", e.transform.position);
        readVec3(args, "rotation", e.transform.rotationDeg);
        readVec3(args, "scale", e.transform.scale);
        if (makeLight) { e.light.enabled = true; e.light.type = lType; }
        if (makeCam) { e.camera.enabled = true; e.camera.isMain = true; }
        return ok(QJsonObject{{"id", static_cast<int>(e.id)}, {"name", QString::fromStdString(e.name)}});
    }

    if (name == "pi_set_transform") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        readVec3(args, "position", e->transform.position);
        readVec3(args, "rotation", e->transform.rotationDeg);
        readVec3(args, "scale", e->transform.scale);
        return ok(QJsonObject{{"id", static_cast<int>(e->id)}});
    }

    if (name == "pi_set_material") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& m = e->material;
        readVec3(args, "baseColor", m.baseColor);
        if (args.contains("roughness")) m.roughness = static_cast<float>(args.value("roughness").toDouble());
        if (args.contains("metallic")) m.metallic = static_cast<float>(args.value("metallic").toDouble());
        if (args.contains("texturePath")) m.texturePath = args.value("texturePath").toString().toStdString();
        if (args.contains("normalMapPath")) m.normalMapPath = args.value("normalMapPath").toString().toStdString();
        if (args.contains("roughnessMapPath")) m.roughnessMapPath = args.value("roughnessMapPath").toString().toStdString();
        if (args.contains("aoMapPath")) m.aoMapPath = args.value("aoMapPath").toString().toStdString();
        readVec3(args, "emissiveColor", m.emissiveColor);
        if (args.contains("emissiveIntensity")) m.emissiveIntensity = static_cast<float>(args.value("emissiveIntensity").toDouble());
        if (args.contains("noiseStrength")) m.noiseStrength = static_cast<float>(args.value("noiseStrength").toDouble());
        if (args.contains("noiseScale")) m.noiseScale = static_cast<float>(args.value("noiseScale").toDouble());
        readVec3(args, "sssColor", m.sssColor);
        if (args.contains("sssStrength")) m.sssStrength = static_cast<float>(args.value("sssStrength").toDouble());
        if (args.contains("planarReflective")) m.planarReflective = args.value("planarReflective").toBool();
        if (args.contains("reflectivity")) m.reflectivity = static_cast<float>(args.value("reflectivity").toDouble());
        if (args.contains("isWater")) m.isWater = args.value("isWater").toBool();
        if (args.contains("waveSpeed")) m.waveSpeed = static_cast<float>(args.value("waveSpeed").toDouble());
        if (args.contains("waveScale")) m.waveScale = static_cast<float>(args.value("waveScale").toDouble());
        if (args.contains("waveStrength")) m.waveStrength = static_cast<float>(args.value("waveStrength").toDouble());
        return ok();
    }

    if (name == "pi_set_physics") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& p = e->physics;
        if (args.contains("enabled")) p.enabled = args.value("enabled").toBool();
        if (args.contains("motionType")) {
            const QString m = args.value("motionType").toString().toLower();
            if (m == "static") p.motionType = PhysicsMotionType::Static;
            else if (m == "kinematic") p.motionType = PhysicsMotionType::Kinematic;
            else p.motionType = PhysicsMotionType::Dynamic;
        }
        if (args.contains("shapeType")) {
            const QString s = args.value("shapeType").toString().toLower();
            if (s == "box") p.shapeType = PhysicsShapeType::Box;
            else if (s == "sphere") p.shapeType = PhysicsShapeType::Sphere;
            else if (s == "capsule") p.shapeType = PhysicsShapeType::Capsule;
            else if (s == "cylinder") p.shapeType = PhysicsShapeType::Cylinder;
            else if (s == "convexhull") p.shapeType = PhysicsShapeType::ConvexHull;
            else if (s == "trianglemesh") p.shapeType = PhysicsShapeType::TriangleMesh;
            else if (s == "plane") p.shapeType = PhysicsShapeType::Plane;
            else p.shapeType = PhysicsShapeType::Auto;
        }
        if (args.contains("mass")) p.mass = static_cast<float>(args.value("mass").toDouble());
        if (args.contains("friction")) p.friction = static_cast<float>(args.value("friction").toDouble());
        if (args.contains("restitution")) p.restitution = static_cast<float>(args.value("restitution").toDouble());
        if (args.contains("linearDamping")) p.linearDamping = static_cast<float>(args.value("linearDamping").toDouble());
        if (args.contains("angularDamping")) p.angularDamping = static_cast<float>(args.value("angularDamping").toDouble());
        if (args.contains("isSensor")) p.isSensor = args.value("isSensor").toBool();
        return ok();
    }

    if (name == "pi_set_vehicle") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& v = e->vehicle;
        if (args.contains("enabled")) v.enabled = args.value("enabled").toBool();
        if (args.contains("wheelRadius")) v.wheelRadius = static_cast<float>(args.value("wheelRadius").toDouble());
        if (args.contains("wheelWidth")) v.wheelWidth = static_cast<float>(args.value("wheelWidth").toDouble());
        if (args.contains("suspensionMin")) v.suspensionMin = static_cast<float>(args.value("suspensionMin").toDouble());
        if (args.contains("suspensionMax")) v.suspensionMax = static_cast<float>(args.value("suspensionMax").toDouble());
        if (args.contains("suspensionFrequency")) v.suspensionFrequency = static_cast<float>(args.value("suspensionFrequency").toDouble());
        if (args.contains("suspensionDamping")) v.suspensionDamping = static_cast<float>(args.value("suspensionDamping").toDouble());
        if (args.contains("maxSteerAngleDeg")) v.maxSteerAngleDeg = static_cast<float>(args.value("maxSteerAngleDeg").toDouble());
        if (args.contains("maxEngineTorque")) v.maxEngineTorque = static_cast<float>(args.value("maxEngineTorque").toDouble());
        if (args.contains("maxBrakeTorque")) v.maxBrakeTorque = static_cast<float>(args.value("maxBrakeTorque").toDouble());
        if (args.contains("maxHandBrakeTorque")) v.maxHandBrakeTorque = static_cast<float>(args.value("maxHandBrakeTorque").toDouble());
        if (args.contains("fourWheelDrive")) v.fourWheelDrive = args.value("fourWheelDrive").toBool();
        if (args.contains("driveFromInput")) v.driveFromInput = args.value("driveFromInput").toBool();
        if (args.contains("wheelEntityFL")) v.wheelEntityFL = args.value("wheelEntityFL").toString().toStdString();
        if (args.contains("wheelEntityFR")) v.wheelEntityFR = args.value("wheelEntityFR").toString().toStdString();
        if (args.contains("wheelEntityRL")) v.wheelEntityRL = args.value("wheelEntityRL").toString().toStdString();
        if (args.contains("wheelEntityRR")) v.wheelEntityRR = args.value("wheelEntityRR").toString().toStdString();
        return ok();
    }

    if (name == "pi_set_light") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& l = e->light;
        if (args.contains("enabled")) l.enabled = args.value("enabled").toBool();
        if (args.contains("type")) {
            const QString t = args.value("type").toString().toLower();
            if (t == "directional") l.type = LightType::Directional;
            else if (t == "spot") l.type = LightType::Spot;
            else l.type = LightType::Point;
        }
        readVec3(args, "color", l.color);
        if (args.contains("intensity")) l.intensity = static_cast<float>(args.value("intensity").toDouble());
        if (args.contains("range")) l.range = static_cast<float>(args.value("range").toDouble());
        if (args.contains("spotAngleDeg")) l.spotAngleDeg = static_cast<float>(args.value("spotAngleDeg").toDouble());
        if (args.contains("castShadows")) l.castShadows = args.value("castShadows").toBool();
        return ok();
    }

    if (name == "pi_set_camera") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& c = e->camera;
        if (args.contains("enabled")) c.enabled = args.value("enabled").toBool();
        if (args.contains("isMain")) c.isMain = args.value("isMain").toBool();
        if (args.contains("mode")) {
            const QString m = args.value("mode").toString().toLower();
            if (m == "followchase") c.mode = CameraMode::FollowChase;
            else if (m == "firstperson") c.mode = CameraMode::FirstPerson;
            else if (m == "lookat") c.mode = CameraMode::LookAt;
            else c.mode = CameraMode::FreeOrbit;
        }
        if (args.contains("targetEntityName")) c.targetEntityName = args.value("targetEntityName").toString().toStdString();
        readVec3(args, "followOffset", c.followOffset);
        readVec3(args, "lookAtOffset", c.lookAtOffset);
        if (args.contains("smoothSpeed")) c.smoothSpeed = static_cast<float>(args.value("smoothSpeed").toDouble());
        if (args.contains("fovDeg")) c.fovDeg = static_cast<float>(args.value("fovDeg").toDouble());
        if (args.contains("nearPlane")) c.nearPlane = static_cast<float>(args.value("nearPlane").toDouble());
        if (args.contains("farPlane")) c.farPlane = static_cast<float>(args.value("farPlane").toDouble());
        return ok();
    }

    if (name == "pi_set_script") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        if (args.contains("enabled")) e->script.enabled = args.value("enabled").toBool();
        if (args.contains("scriptPath")) e->script.scriptPath = args.value("scriptPath").toString().toStdString();
        if (args.contains("runOnStart")) e->script.runOnStart = args.value("runOnStart").toBool();
        return ok();
    }

    if (name == "pi_set_parci") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        if (args.contains("preset")) {
            const QString p = args.value("preset").toString();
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
        if (args.contains("enabled")) e->parci.enabled = args.value("enabled").toBool();
        if (args.contains("playInEditMode")) e->parci.playInEditMode = args.value("playInEditMode").toBool();
        if (args.contains("emitRate")) e->parci.emitRate = static_cast<float>(args.value("emitRate").toDouble());
        if (args.contains("shapeRadius")) e->parci.shapeRadius = static_cast<float>(args.value("shapeRadius").toDouble());
        if (args.contains("burstCount")) e->parci.burstCount = static_cast<uint32_t>(std::max(1, args.value("burstCount").toInt()));
        if (args.contains("turbulence")) e->parci.turbulence = static_cast<float>(args.value("turbulence").toDouble());
        if (args.contains("gravity")) e->parci.gravity = static_cast<float>(args.value("gravity").toDouble());
        if (args.contains("bounce")) e->parci.bounce = static_cast<float>(args.value("bounce").toDouble());
        if (args.contains("stretch")) e->parci.stretch = static_cast<float>(args.value("stretch").toDouble());
        if (args.contains("additive")) e->parci.additive = args.value("additive").toBool();
        RefreshInspector();
        return ok();
    }

    if (name == "pi_parci_burst") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e || !viewportWindow_) return fail("Entity not found.");
        const uint32_t cnt = static_cast<uint32_t>(std::max(1, args.value("count").toInt(static_cast<int>(e->parci.burstCount))));
        viewportWindow_->TriggerParciBurst(*e, cnt);
        QJsonObject res = ok();
        res["activeParticles"] = static_cast<int>(viewportWindow_->ParciActiveCount());
        return res;
    }

    if (name == "pi_set_lighting") {
        auto& l = scene_.Lighting();
        readVec3(args, "backgroundColor", l.backgroundColor);
        if (args.contains("ambientIntensity")) l.ambientIntensity = static_cast<float>(args.value("ambientIntensity").toDouble());
        if (args.contains("shadowsEnabled")) l.shadowsEnabled = args.value("shadowsEnabled").toBool();
        if (args.contains("shadowStrength")) l.shadowStrength = static_cast<float>(args.value("shadowStrength").toDouble());
        if (args.contains("shadowOrthoSize")) l.shadowOrthoSize = static_cast<float>(args.value("shadowOrthoSize").toDouble());
        if (args.contains("fogDensity")) l.fogDensity = static_cast<float>(args.value("fogDensity").toDouble());
        if (args.contains("bloomEnabled")) l.bloomEnabled = args.value("bloomEnabled").toBool();
        if (args.contains("bloomThreshold")) l.bloomThreshold = static_cast<float>(args.value("bloomThreshold").toDouble());
        if (args.contains("bloomIntensity")) l.bloomIntensity = static_cast<float>(args.value("bloomIntensity").toDouble());
        if (args.contains("planarReflectionEnabled")) l.planarReflectionEnabled = args.value("planarReflectionEnabled").toBool();
        if (args.contains("acesEnabled")) l.acesEnabled = args.value("acesEnabled").toBool();
        if (args.contains("exposure")) l.exposure = static_cast<float>(args.value("exposure").toDouble());
        if (args.contains("sunAzimuthDeg")) l.sunAzimuthDeg = static_cast<float>(args.value("sunAzimuthDeg").toDouble());
        if (args.contains("sunElevationDeg")) l.sunElevationDeg = static_cast<float>(args.value("sunElevationDeg").toDouble());
        if (args.contains("sunIntensity")) l.sunIntensity = static_cast<float>(args.value("sunIntensity").toDouble());
        if (args.contains("skyEnabled")) l.skyEnabled = args.value("skyEnabled").toBool();
        if (args.contains("cloudsEnabled")) l.cloudsEnabled = args.value("cloudsEnabled").toBool();
        if (args.contains("cloudCoverage")) l.cloudCoverage = static_cast<float>(args.value("cloudCoverage").toDouble());
        if (args.contains("cloudDensity")) l.cloudDensity = static_cast<float>(args.value("cloudDensity").toDouble());
        if (args.contains("cloudAltitude")) l.cloudAltitude = static_cast<float>(args.value("cloudAltitude").toDouble());
        if (args.contains("cloudWindSpeed")) l.cloudWindSpeed = static_cast<float>(args.value("cloudWindSpeed").toDouble());
        if (args.contains("dayCycleEnabled")) l.dayCycleEnabled = args.value("dayCycleEnabled").toBool();
        if (args.contains("dayCycleSpeed")) l.dayCycleSpeed = static_cast<float>(args.value("dayCycleSpeed").toDouble());
        if (args.contains("timeOfDayHours")) {
            l.timeOfDayHours = static_cast<float>(args.value("timeOfDayHours").toDouble());
            TimeOfDay::ApplyToLighting(l, &scene_);
        }
        RefreshLightingControls();
        return ok();
    }

    if (name == "pi_delete_entity") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        scene_.DeleteEntity(e->id);
        refreshUi();
        return ok();
    }

    if (name == "pi_select_entity") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        SelectEntity(e->id, true);
        if (args.value("focus").toBool(false) && viewportWindow_) viewportWindow_->FocusOnSelected();
        return ok();
    }

    if (name == "pi_set_editor_camera") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        std::array<float, 3> pos{}, tgt{};
        if (!readVec3(args, "position", pos) || !readVec3(args, "target", tgt)) {
            return fail("position and target vec3 arrays required.");
        }
        auto& cam = viewportWindow_->GetCameraMutable();
        if (args.contains("farPlane")) cam.SetClipPlanes(cam.GetNearPlane(), static_cast<float>(args.value("farPlane").toDouble()));
        cam.SetDirectPose(pos, tgt);
        return ok();
    }

    if (name == "pi_save_scene") {
        const std::string path = args.value("path").toString().toStdString();
        if (path.empty()) return fail("path required.");
        std::string err;
        if (!SceneSerializer::SaveToFile(scene_, path, err)) return fail(QString::fromStdString(err));
        currentScenePath_ = path;
        MarkDirty(false);
        return ok(QJsonObject{{"path", QString::fromStdString(path)}, {"entities", static_cast<int>(scene_.Entities().size())}});
    }

    if (name == "pi_open_scene") {
        const std::string path = args.value("path").toString().toStdString();
        if (!OpenScenePath(path)) return fail("Failed to open scene.");
        return ok(QJsonObject{{"path", QString::fromStdString(path)}, {"entities", static_cast<int>(scene_.Entities().size())}});
    }

    if (name == "pi_play") {
        if (simState_ == SimulationState::Edit) OnPlayToggle();
        else if (simState_ == SimulationState::Paused) OnPauseToggle();
        return ok(QJsonObject{{"simulationState", simState_ == SimulationState::Playing ? "Playing" : "Edit"}});
    }
    if (name == "pi_pause") { OnPauseToggle(); return ok(); }
    if (name == "pi_stop") { OnStopSimulation(); return ok(); }

    if (name == "pi_set_input") {
        const KeyCode k = InputSystem::KeyFromName(args.value("key").toString().toStdString());
        if (k == KeyCode::Unknown) return fail("Unknown key name.");
        inputSystem_.FeedKey(k, args.value("down").toBool(false));
        return ok();
    }

    if (name == "pi_get_vehicle_telemetry") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        const VehicleTelemetry tel = physicsWorld_.GetVehicleTelemetry(e->id);
        return ok(QJsonObject{
            {"valid", tel.valid},
            {"speedKmh", tel.speedKmh},
            {"engineRpm", tel.engineRpm},
            {"gear", tel.gear},
            {"groundedWheels", tel.groundedWheels},
            {"position", vec3Json(e->transform.position)},
            {"rotation", vec3Json(e->transform.rotationDeg)}
        });
    }

    if (name == "pi_generate_terrain") {
        TerrainParams tp;
        tp.name = args.value("name").toString("ProceduralTerrain").toStdString();
        const float sz = static_cast<float>(args.value("size").toDouble(120.0));
        tp.sizeX = tp.sizeZ = sz;
        tp.resolution = static_cast<uint32_t>(args.value("resolution").toInt(96));
        tp.maxHeight = static_cast<float>(args.value("maxHeight").toDouble(22.0));
        tp.frequency = static_cast<float>(args.value("frequency").toDouble(0.022));
        tp.ridgeWeight = static_cast<float>(args.value("ridgeWeight").toDouble(0.35));
        tp.seed = static_cast<uint32_t>(args.value("seed").toInt(1337));
        const std::string outDir = args.value("outputDir").toString(
            currentProjectDir_.empty() ? QDir::currentPath() + "/Assets" : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Terrain")
        ).toStdString();
        TerrainResult tr;
        std::string err;
        if (!TerrainGenerator::GenerateAndSave(tp, outDir, tr, err)) return fail(QString::fromStdString(err));
        ModelLoader::ClearCache();
        Entity& e = scene_.CreateEntity(tp.name, PrimitiveType::CustomMesh);
        e.transform.position = {0.0f, 0.0f, 0.0f};
        e.meshPath = tr.meshObjPath;
        e.material.baseColor = {1.0f, 1.0f, 1.0f};
        e.material.texturePath = tr.albedoPngPath;
        e.material.roughness = 0.85f;
        e.material.metallic = 0.0f;
        e.physics.enabled = true;
        e.physics.motionType = PhysicsMotionType::Static;
        e.physics.shapeType = PhysicsShapeType::TriangleMesh;
        lastTerrainHeightmapPath_ = tr.heightmapPngPath;
        lastTerrainHalfExtent_ = sz * 0.5f;
        lastTerrainMaxHeight_ = tp.maxHeight;
        if (viewportWindow_) {
            viewportWindow_->InvalidateTexture(tr.albedoPngPath);
            viewportWindow_->InvalidateTexture(tr.heightmapPngPath);
        }
        if (args.value("enableGrass").toBool(false) && viewportWindow_) {
            scene_.Lighting().grassEnabled = true;
            scene_.Lighting().grassHeightmapPath = tr.heightmapPngPath;
            scene_.Lighting().grassHalfExtent = sz * 0.5f;
            scene_.Lighting().grassMinY = 0.0f;
            scene_.Lighting().grassMaxY = tp.maxHeight;
            viewportWindow_->SetGrassHeightmap(tr.heightmapPngPath, sz * 0.5f, 0.0f, tp.maxHeight);
            viewportWindow_->SetGrassEnabled(true);
        }
        RebuildHierarchy();
        return ok(QJsonObject{
            {"entityId", static_cast<int>(e.id)},
            {"name", QString::fromStdString(e.name)},
            {"obj", QString::fromStdString(tr.meshObjPath)},
            {"albedo", QString::fromStdString(tr.albedoPngPath)},
            {"heightmap", QString::fromStdString(tr.heightmapPngPath)},
            {"verts", static_cast<int>(tr.vertexCount)},
            {"tris", static_cast<int>(tr.triangleCount)}
        });
    }

    if (name == "pi_generate_pbr_textures") {
        const QString pStr = args.value("preset").toString("Brick").toLower();
        PbrTexturePreset preset = PbrTexturePreset::Brick;
        if (pStr == "concrete") preset = PbrTexturePreset::Concrete;
        else if (pStr == "asphalt") preset = PbrTexturePreset::Asphalt;
        else if (pStr == "woodplanks" || pStr == "wood") preset = PbrTexturePreset::WoodPlanks;
        else if (pStr == "cobblestone") preset = PbrTexturePreset::Cobblestone;
        else if (pStr == "scifipanels" || pStr == "scifi") preset = PbrTexturePreset::SciFiPanels;
        else if (pStr == "marble") preset = PbrTexturePreset::Marble;
        else if (pStr == "grasssoil" || pStr == "grass") preset = PbrTexturePreset::GrassSoil;
        const std::string baseName = args.value("name").toString(PbrTexturePresetName(preset)).toStdString();
        const uint32_t res = static_cast<uint32_t>(args.value("resolution").toInt(256));
        const uint32_t seed = static_cast<uint32_t>(args.value("seed").toInt(42));
        const std::string outDir = args.value("outputDir").toString(
            currentProjectDir_.empty() ? QDir::currentPath() + "/Assets/Textures" : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Textures")
        ).toStdString();
        PbrTextureResult pr;
        std::string err;
        if (!PbrTextureGenerator::GenerateSet(preset, baseName, outDir, res, seed, pr, err)) return fail(QString::fromStdString(err));
        if (viewportWindow_) {
            viewportWindow_->InvalidateTexture(pr.albedoPath);
            viewportWindow_->InvalidateTexture(pr.normalPath);
            viewportWindow_->InvalidateTexture(pr.roughnessPath);
            viewportWindow_->InvalidateTexture(pr.aoPath);
        }
        const QString applyName = args.value("applyToTarget").toString();
        if (!applyName.isEmpty()) {
            if (Entity* target = findTarget(applyName)) {
                MaterialAsset::ApplyToEntity(*target, pr.pimatPath, err);
                if (target->id == selectedEntityId_) RefreshInspector();
            }
        }
        return ok(QJsonObject{
            {"albedo", QString::fromStdString(pr.albedoPath)},
            {"normal", QString::fromStdString(pr.normalPath)},
            {"roughness", QString::fromStdString(pr.roughnessPath)},
            {"ao", QString::fromStdString(pr.aoPath)},
            {"pimat", QString::fromStdString(pr.pimatPath)}
        });
    }

    if (name == "pi_scatter_props") {
        ScatterParams sp;
        sp.groupName = args.value("groupName").toString("ScatteredProps").toStdString();
        const QString pStr = args.value("preset").toString("PineTrees").toLower();
        if (pStr == "rocks" || pStr == "rock") sp.preset = ScatterPreset::Rocks;
        else if (pStr == "pinetrees" || pStr == "pine" || pStr == "trees") sp.preset = ScatterPreset::PineTrees;
        else if (pStr == "crates" || pStr == "crate") sp.preset = ScatterPreset::Crates;
        else if (pStr == "custommesh" || pStr == "custom") sp.preset = ScatterPreset::CustomMesh;
        else if (pStr == "prefab") sp.preset = ScatterPreset::Prefab;
        sp.templatePath = args.value("templatePath").toString().toStdString();
        sp.outputDir = args.value("outputDir").toString(
            currentProjectDir_.empty() ? QDir::currentPath() + "/Assets/Scatter" : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Scatter")
        ).toStdString();
        sp.heightmapPngPath = args.value("heightmapPath").toString(QString::fromStdString(lastTerrainHeightmapPath_)).toStdString();
        sp.heightmapHalfExtent = static_cast<float>(args.value("heightmapHalfExtent").toDouble(lastTerrainHalfExtent_));
        sp.heightMinY = static_cast<float>(args.value("minY").toDouble(0.0));
        sp.heightMaxY = static_cast<float>(args.value("maxY").toDouble(lastTerrainMaxHeight_));
        sp.areaHalfExtent = static_cast<float>(args.value("areaHalfExtent").toDouble(sp.heightmapHalfExtent * 0.9));
        sp.baseY = static_cast<float>(args.value("baseY").toDouble(0.0));
        sp.count = static_cast<uint32_t>(std::max(1, args.value("count").toInt(30)));
        sp.minSpacing = static_cast<float>(args.value("minSpacing").toDouble(6.0));
        sp.maxSlope = static_cast<float>(args.value("maxSlope").toDouble(0.60));
        sp.minHeightNorm = static_cast<float>(args.value("minHeightNorm").toDouble(0.0));
        sp.maxHeightNorm = static_cast<float>(args.value("maxHeightNorm").toDouble(0.72));
        sp.scaleMin = static_cast<float>(args.value("scaleMin").toDouble(0.85));
        sp.scaleMax = static_cast<float>(args.value("scaleMax").toDouble(1.35));
        sp.seed = static_cast<uint32_t>(args.value("seed").toInt(2026));
        sp.addPhysics = args.value("addPhysics").toBool(true);
        sp.tag = args.value("tag").toString().toStdString();

        ScatterResult sr;
        std::string err;
        if (!EnvironmentScatter::ScatterOnScene(scene_, sp, sr, err)) return fail(QString::fromStdString(err));
        RebuildHierarchy();
        return ok(QJsonObject{
            {"groupEntityId", static_cast<int>(sr.groupEntityId)},
            {"groupName", QString::fromStdString(sp.groupName)},
            {"spawnedCount", static_cast<int>(sr.spawnedCount)},
            {"generatedAsset", QString::fromStdString(sr.generatedAssetPath)}
        });
    }

    if (name == "pi_set_spline") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Target entity not found.");
        if (args.contains("enabled")) e->spline.enabled = args.value("enabled").toBool();
        if (args.contains("closedLoop")) e->spline.closedLoop = args.value("closedLoop").toBool();
        if (args.contains("followInPlay")) e->spline.followInPlay = args.value("followInPlay").toBool();
        if (args.contains("orientToPath")) e->spline.orientToPath = args.value("orientToPath").toBool();
        if (args.contains("pingPong")) e->spline.pingPong = args.value("pingPong").toBool();
        if (args.contains("speed")) e->spline.speed = static_cast<float>(args.value("speed").toDouble(e->spline.speed));
        if (args.contains("points") && args.value("points").isArray()) {
            const QJsonArray arr = args.value("points").toArray();
            e->spline.points.clear();
            for (const auto& v : arr) {
                if (v.isArray()) {
                    const QJsonArray pt = v.toArray();
                    if (pt.size() >= 3) {
                        e->spline.points.push_back({
                            static_cast<float>(pt[0].toDouble()),
                            static_cast<float>(pt[1].toDouble()),
                            static_cast<float>(pt[2].toDouble())
                        });
                    }
                }
            }
        }
        if (e->id == selectedEntityId_) RefreshInspector();
        return ok(QJsonObject{
            {"entityId", static_cast<int>(e->id)},
            {"pointCount", static_cast<int>(e->spline.points.size())},
            {"length", static_cast<double>(SplineEvaluator::ApproximateLength(e->spline, 10))}
        });
    }

    if (name == "pi_nav_bake") {
        NavGridConfig cfg;
        cfg.halfExtent = static_cast<float>(args.value("halfExtent").toDouble(lastTerrainHalfExtent_));
        cfg.cellSize = static_cast<float>(args.value("cellSize").toDouble(1.5));
        cfg.maxSlope = static_cast<float>(args.value("maxSlope").toDouble(0.65));
        cfg.agentRadius = static_cast<float>(args.value("agentRadius").toDouble(0.65));
        cfg.heightmapPngPath = args.value("heightmapPath").toString(QString::fromStdString(lastTerrainHeightmapPath_)).toStdString();
        cfg.minY = static_cast<float>(args.value("minY").toDouble(0.0));
        cfg.maxY = static_cast<float>(args.value("maxY").toDouble(lastTerrainMaxHeight_));
        std::string err;
        if (!navGrid_.Bake(scene_, cfg, err)) return fail(QString::fromStdString(err));
        const auto& st = navGrid_.Stats();
        return ok(QJsonObject{
            {"width", static_cast<int>(st.width)},
            {"height", static_cast<int>(st.height)},
            {"walkableCells", static_cast<int>(st.walkableCells)},
            {"blockedCells", static_cast<int>(st.blockedCells)}
        });
    }

    if (name == "pi_nav_find_path") {
        std::array<float, 3> start{}, goal{};
        if (!readVec3(args, "start", start) || !readVec3(args, "goal", goal)) {
            return fail("start and goal vec3 arrays required.");
        }
        std::vector<std::array<float, 3>> path;
        const bool found = navGrid_.FindPath(start, goal, path);
        if (args.value("visualize").toBool(false) && viewportWindow_) {
            viewportWindow_->SetDebugNavPath(path);
        }
        QJsonArray arr;
        for (const auto& pt : path) {
            arr.append(vec3Json(pt));
        }
        return ok(QJsonObject{
            {"found", found},
            {"waypointCount", static_cast<int>(path.size())},
            {"waypoints", arr}
        });
    }

    if (name == "pi_sculpt_terrain") {
        const std::string modeStr = args.value("mode").toString("raise").toLower().toStdString();
        SculptStroke st;
        if (modeStr == "lower") st.mode = SculptBrushMode::Lower;
        else if (modeStr == "smooth") st.mode = SculptBrushMode::Smooth;
        else if (modeStr == "flatten") st.mode = SculptBrushMode::Flatten;
        else st.mode = SculptBrushMode::Raise;
        st.worldX = static_cast<float>(args.value("x").toDouble(0.0));
        st.worldZ = static_cast<float>(args.value("z").toDouble(0.0));
        st.radius = static_cast<float>(args.value("radius").toDouble(10.0));
        st.strength = static_cast<float>(args.value("strength").toDouble(4.0));
        if (args.contains("targetHeight")) {
            st.useCenterHeightForFlatten = false;
            st.targetHeight = static_cast<float>(args.value("targetHeight").toDouble(0.0));
        }
        uint32_t targetId = static_cast<uint32_t>(args.value("entityId").toInt(0));
        if (targetId == 0 && args.contains("entityName")) {
            if (const Entity* e = scene_.FindEntityByName(args.value("entityName").toString().toStdString())) {
                targetId = e->id;
            }
        }
        std::string entName, objP, hmP, err;
        if (!SculptActiveTerrain(st, targetId, entName, objP, hmP, err)) {
            return fail(QString::fromStdString(err));
        }
        return ok(QJsonObject{
            {"entity", QString::fromStdString(entName)},
            {"objPath", QString::fromStdString(objP)},
            {"heightmapPath", QString::fromStdString(hmP)},
            {"mode", QString::fromStdString(modeStr)},
            {"x", st.worldX},
            {"z", st.worldZ},
            {"radius", st.radius},
            {"strength", st.strength}
        });
    }

    if (name == "pi_set_ui") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Target entity not found.");
        if (args.contains("enabled")) e->ui.enabled = args.value("enabled").toBool();
        if (args.contains("type")) {
            const QString t = args.value("type").toString().toLower();
            if (t == "label") e->ui.type = UiElementType::Label;
            else if (t == "progressbar" || t == "progress") e->ui.type = UiElementType::ProgressBar;
            else if (t == "crosshair") e->ui.type = UiElementType::Crosshair;
            else e->ui.type = UiElementType::Panel;
        }
        if (args.contains("x")) e->ui.x = static_cast<float>(args.value("x").toDouble());
        if (args.contains("y")) e->ui.y = static_cast<float>(args.value("y").toDouble());
        if (args.contains("width")) e->ui.width = static_cast<float>(args.value("width").toDouble());
        if (args.contains("height")) e->ui.height = static_cast<float>(args.value("height").toDouble());
        if (args.contains("text")) e->ui.text = args.value("text").toString().toStdString();
        if (args.contains("value")) e->ui.value = std::clamp(static_cast<float>(args.value("value").toDouble()), 0.0f, 1.0f);
        if (args.contains("fontScale")) e->ui.fontScale = std::clamp(static_cast<float>(args.value("fontScale").toDouble()), 0.25f, 6.0f);
        if (args.contains("showInEdit")) e->ui.showInEdit = args.value("showInEdit").toBool();
        auto readRgba = [](const QJsonValue& v, std::array<float, 4>& dst) {
            if (!v.isArray()) return;
            const QJsonArray a = v.toArray();
            for (int i = 0; i < 4 && i < a.size(); ++i) dst[static_cast<size_t>(i)] = static_cast<float>(a[i].toDouble());
        };
        readRgba(args.value("color"), e->ui.color);
        readRgba(args.value("accentColor"), e->ui.accentColor);
        MarkDirty(true);
        if (e->id == selectedEntityId_) RefreshInspector();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"entity", QString::fromStdString(e->name)}, {"type", QString::fromLatin1(UiElementTypeName(e->ui.type))}});
    }

    if (name == "pi_export_game") {
        ExportConfig cfg;
        cfg.gameTitle = args.value("title").toString("PiGame");
        cfg.targetPlatform = ParseExportPlatform(args.value("platform").toString("windows"));
        cfg.androidPackageId = args.value("androidPackageId").toString("com.piengine.game");
        cfg.androidBuildApk = args.value("buildApk").toBool(false);
        cfg.outputDir = args.value("outputDir").toString();
        cfg.startupScenePath = args.value("scenePath").toString(QString::fromStdString(currentScenePath_));
        cfg.projectRootDir = args.value("projectRootDir").toString(QString::fromStdString(currentProjectDir_));
        cfg.width = static_cast<uint32_t>(std::max(320, args.value("width").toInt(1280)));
        cfg.height = static_cast<uint32_t>(std::max(240, args.value("height").toInt(720)));
        cfg.msaaSamples = static_cast<uint32_t>(args.value("msaaSamples").toInt(4));
        cfg.fullscreen = args.value("fullscreen").toBool(false);
        if (cfg.outputDir.isEmpty() || cfg.startupScenePath.isEmpty()) {
            return fail("outputDir and scenePath are required.");
        }
        QString outExe, outErr;
        if (!ExportStandaloneGame(cfg, outExe, outErr)) {
            return fail(outErr);
        }
        return ok(QJsonObject{
            {"platform", QString::fromUtf8(ExportPlatformName(cfg.targetPlatform))},
            {"exePath", outExe},
            {"outputPath", outExe},
            {"outputDir", cfg.outputDir}
        });
    }

    if (name == "pi_generate_building") {
        const QString stStr = args.value("style").toString("cabin").toLower();
        BuildingParams bp;
        if (stStr == "watchtower" || stStr == "tower") bp.style = BuildingStyle::Watchtower;
        else if (stStr == "arch" || stStr == "stonearch") bp.style = BuildingStyle::StoneArch;
        else if (stStr == "warehouse" || stStr == "modernwarehouse") bp.style = BuildingStyle::ModernWarehouse;
        else bp.style = BuildingStyle::AlpineCabin;
        bp.name = args.value("name").toString(stStr == "watchtower" ? "Watchtower" : (stStr == "arch" ? "StoneArch" : "AlpineCabin")).toStdString();
        bp.width = static_cast<float>(args.value("width").toDouble(bp.width));
        bp.depth = static_cast<float>(args.value("depth").toDouble(bp.depth));
        bp.height = static_cast<float>(args.value("height").toDouble(bp.height));
        QString outDir = args.value("outputDir").toString();
        if (outDir.isEmpty()) {
            outDir = !currentProjectDir_.empty()
                ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
                : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
        }
        BuildingResult res;
        std::string err;
        if (!BuildingGenerator::GenerateAndSave(bp, outDir.toStdString(), res, err)) {
            return fail(QString::fromStdString(err));
        }
        ModelLoader::ClearCache();
        Entity& be = scene_.CreateEntity(bp.name, PrimitiveType::CustomMesh);
        be.transform.position = {0.0f, 0.0f, 0.0f};
        readVec3(args, "position", be.transform.position);
        if (args.contains("rotationY")) be.transform.rotationDeg[1] = static_cast<float>(args.value("rotationY").toDouble());
        be.meshPath = res.meshObjPath;
        be.material.baseColor = {1.0f, 1.0f, 1.0f};
        be.material.texturePath = res.albedoPngPath;
        be.material.roughness = 0.85f;
        be.physics.enabled = true;
        be.physics.motionType = PhysicsMotionType::Static;
        be.physics.shapeType = PhysicsShapeType::TriangleMesh;
        if (viewportWindow_) {
            viewportWindow_->InvalidateMesh(res.meshObjPath);
            viewportWindow_->InvalidateTexture(res.albedoPngPath);
            viewportWindow_->RequestRender();
        }
        MarkDirty(true);
        RebuildHierarchy();
        return ok(QJsonObject{
            {"entity", QString::fromStdString(be.name)},
            {"id", static_cast<int>(be.id)},
            {"meshObjPath", QString::fromStdString(res.meshObjPath)},
            {"albedoPngPath", QString::fromStdString(res.albedoPngPath)},
            {"vertices", static_cast<int>(res.vertexCount)},
            {"triangles", static_cast<int>(res.triangleCount)}
        });
    }

    if (name == "pi_generate_spline_mesh") {
        Entity* spEnt = findTarget(args.value("target").toString());
        if (!spEnt || spEnt->spline.points.size() < 2) {
            return fail("Target entity with >= 2 spline points not found.");
        }
        const QString profStr = args.value("profile").toString("road").toLower();
        SplineMeshParams mp;
        if (profStr == "bridge") mp.profile = SplineMeshProfile::Bridge;
        else if (profStr == "wall" || profStr == "stonewall") mp.profile = SplineMeshProfile::StoneWall;
        else if (profStr == "trail" || profStr == "dirttrail") mp.profile = SplineMeshProfile::DirtTrail;
        else mp.profile = SplineMeshProfile::Road;
        mp.name = args.value("meshName").toString(QString::fromStdString(spEnt->name + "_Mesh")).toStdString();
        mp.width = static_cast<float>(args.value("width").toDouble(5.0));
        mp.thickness = static_cast<float>(args.value("thickness").toDouble(0.45));
        mp.samplesPerSegment = args.value("samplesPerSegment").toInt(14);
        mp.conformToTerrain = args.value("conformToTerrain").toBool(mp.profile != SplineMeshProfile::Bridge);
        mp.heightOffset = static_cast<float>(args.value("heightOffset").toDouble(0.08));
        mp.heightmapPath = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
        mp.heightmapHalfExtent = std::max(4.0f, lastTerrainHalfExtent_);
        mp.heightMinY = scene_.Lighting().grassMinY;
        mp.heightMaxY = std::max(mp.heightMinY + 1.0f, lastTerrainMaxHeight_);

        QString outDir = args.value("outputDir").toString();
        if (outDir.isEmpty()) {
            outDir = !currentProjectDir_.empty()
                ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
                : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
        }
        SplineMeshResult res;
        std::string err;
        if (!SplineMeshGenerator::GenerateAndSave(spEnt->spline, mp, outDir.toStdString(), res, err)) {
            return fail(QString::fromStdString(err));
        }
        ModelLoader::ClearCache();
        Entity& me = scene_.CreateEntity(mp.name, PrimitiveType::CustomMesh);
        me.transform.position = {0.0f, 0.0f, 0.0f};
        me.meshPath = res.meshObjPath;
        me.material.baseColor = {1.0f, 1.0f, 1.0f};
        me.material.texturePath = res.albedoPngPath;
        me.material.roughness = 0.85f;
        me.physics.enabled = true;
        me.physics.motionType = PhysicsMotionType::Static;
        me.physics.shapeType = PhysicsShapeType::TriangleMesh;
        if (viewportWindow_) {
            viewportWindow_->InvalidateMesh(res.meshObjPath);
            viewportWindow_->InvalidateTexture(res.albedoPngPath);
            viewportWindow_->RequestRender();
        }
        MarkDirty(true);
        RebuildHierarchy();
        return ok(QJsonObject{
            {"entity", QString::fromStdString(me.name)},
            {"id", static_cast<int>(me.id)},
            {"meshObjPath", QString::fromStdString(res.meshObjPath)},
            {"albedoPngPath", QString::fromStdString(res.albedoPngPath)},
            {"vertices", static_cast<int>(res.vertexCount)},
            {"triangles", static_cast<int>(res.triangleCount)},
            {"length", res.pathLength}
        });
    }

    if (name == "pi_group_entities") {
        std::vector<uint32_t> ids;
        const QJsonArray arr = args.value("names").toArray();
        for (const QJsonValue& v : arr) {
            if (const Entity* e = scene_.FindEntityByName(v.toString().toStdString())) {
                ids.push_back(e->id);
            }
        }
        const std::string gName = args.value("groupName").toString("Group").toStdString();
        const uint32_t grpId = GroupEntitiesByIds(ids, gName);
        if (grpId == 0) return fail("No valid entities found to group.");
        return ok(QJsonObject{{"groupId", static_cast<int>(grpId)}, {"groupName", QString::fromStdString(gName)}, {"count", static_cast<int>(ids.size())}});
    }

    if (name == "pi_import_model") {
        if (simState_ != SimulationState::Edit) return fail("Stop simulation before importing models.");
        const std::string modelOrZipPath = args.value("path").toString().toStdString();
        if (modelOrZipPath.empty()) return fail("path is required.");
        ImportedModelInfo info;
        std::string err;
        if (!ModelImporter::PrepareModelImport(modelOrZipPath, currentProjectDir_, info, err)) {
            return fail(QString::fromStdString(err));
        }
        auto loaded = ModelLoader::LoadCached(info.modelPath, err);
        if (!loaded) {
            return fail(QString::fromStdString(err));
        }
        std::optional<std::array<float, 3>> posOpt;
        if (args.contains("position") && args.value("position").isArray()) {
            const auto a = args.value("position").toArray();
            if (a.size() >= 3) {
                posOpt = std::array<float, 3>{
                    static_cast<float>(a[0].toDouble()),
                    static_cast<float>(a[1].toDouble()),
                    static_cast<float>(a[2].toDouble())
                };
            }
        }
        std::optional<std::array<float, 3>> scaleOpt;
        if (args.contains("scale") && args.value("scale").isArray()) {
            const auto a = args.value("scale").toArray();
            if (a.size() >= 3) {
                scaleOpt = std::array<float, 3>{
                    static_cast<float>(a[0].toDouble(1.0)),
                    static_cast<float>(a[1].toDouble(1.0)),
                    static_cast<float>(a[2].toDouble(1.0))
                };
            }
        }
        const std::string customName = args.value("name").toString().toStdString();
        const uint32_t entityId = CreateEntityFromImportedModel(info, loaded, customName, posOpt, scaleOpt);
        const Entity* created = scene_.FindEntity(entityId);
        return ok(QJsonObject{
            {"entityId", static_cast<int>(entityId)},
            {"name", QString::fromStdString(created ? created->name : info.displayName)},
            {"meshPath", QString::fromStdString(info.modelPath)},
            {"extractedDir", QString::fromStdString(info.extractedDir)},
            {"extractedFiles", static_cast<int>(info.extractedFileCount)},
            {"vertices", static_cast<int>(loaded->vertices.size())},
            {"triangles", static_cast<int>(loaded->indices.size() / 3)},
            {"albedoPath", QString::fromStdString(info.albedoPath)},
            {"normalPath", QString::fromStdString(info.normalPath)},
            {"roughnessPath", QString::fromStdString(info.roughnessPath)},
            {"aoPath", QString::fromStdString(info.aoPath)}
        });
    }

    if (name == "pi_import_usd") {
        const std::string usdPath = args.value("path").toString().toStdString();
        const QString mode = args.value("mode").toString("stage").toLower();
        if (usdPath.empty()) return fail("path is required.");
        if (mode == "mesh") {
            SpawnModelFromPath(usdPath);
            return ok(QJsonObject{{"mode", "mesh"}, {"path", QString::fromStdString(usdPath)}});
        }
        const QString expDir = !currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/USD")
            : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets/USD") : QDir::tempPath());
        uint32_t created = 0;
        std::string err;
        if (!UsdLoader::ImportStageIntoScene(usdPath, scene_, expDir.toStdString(), created, err)) {
            return fail(QString::fromStdString(err));
        }
        MarkDirty(true);
        RebuildHierarchy();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"mode", "stage"}, {"created", static_cast<int>(created)}, {"path", QString::fromStdString(usdPath)}});
    }

    if (name == "pi_export_usd") {
        const std::string usdPath = args.value("path").toString().toStdString();
        if (usdPath.empty()) return fail("path is required.");
        std::string err;
        if (!UsdLoader::ExportSceneToUsd(scene_, usdPath, err)) {
            return fail(QString::fromStdString(err));
        }
        return ok(QJsonObject{{"path", QString::fromStdString(usdPath)}, {"sdk", QString::fromStdString(UsdLoader::GetSdkVersion())}});
    }

    if (name == "pi_console_cmd") {
        const std::string cmdLine = args.value("command").toString().toStdString();
        if (cmdLine.empty()) return fail("command is required.");
        std::string resp;
        const bool handled = ConsoleVars::Instance().ExecuteCommand(cmdLine, resp);
        if (!handled) {
            return fail("Not a recognized console command/CVar: " + QString::fromStdString(cmdLine));
        }
        UpdateScalabilityChecks();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"response", QString::fromStdString(resp)}});
    }

    if (name == "pi_erode_terrain") {
        const bool hydraulic = args.value("mode").toString("hydraulic").toLower() != "thermal";
        const uint32_t iters = static_cast<uint32_t>(std::max(1, args.value("iterations").toInt(hydraulic ? 4000 : 8)));
        const float strength = static_cast<float>(args.value("strength").toDouble(0.3));
        std::string entName, err;
        if (!ErodeActiveTerrain(hydraulic, iters, strength, entName, err)) {
            return fail(QString::fromStdString(err));
        }
        return ok(QJsonObject{{"entity", QString::fromStdString(entName)}, {"mode", hydraulic ? "hydraulic" : "thermal"}, {"iterations", static_cast<int>(iters)}});
    }

    if (name == "pi_set_sprite") {
        const std::string target = args.value("target").toString().toStdString();
        Entity* e = scene_.FindEntityByName(target);
        if (!e) {
            bool isNum = false;
            const uint32_t id = args.value("target").toString().toUInt(&isNum);
            if (isNum) e = scene_.FindEntity(id);
        }
        if (!e) return fail("Target entity not found: " + QString::fromStdString(target));
        if (args.contains("enabled")) e->sprite.enabled = args.value("enabled").toBool();
        if (args.contains("texturePath")) e->sprite.texturePath = args.value("texturePath").toString().toStdString();
        if (args.contains("cols")) e->sprite.cols = std::max(1, args.value("cols").toInt());
        if (args.contains("rows")) e->sprite.rows = std::max(1, args.value("rows").toInt());
        if (args.contains("fps")) e->sprite.fps = static_cast<float>(args.value("fps").toDouble());
        if (args.contains("frame")) e->sprite.frame = std::max(0, args.value("frame").toInt());
        if (args.contains("billboard")) e->sprite.billboard = args.value("billboard").toBool();
        if (args.contains("width")) e->sprite.width = static_cast<float>(args.value("width").toDouble());
        if (args.contains("height")) e->sprite.height = static_cast<float>(args.value("height").toDouble());
        if (args.contains("playing")) e->sprite.playing = args.value("playing").toBool();
        if (args.contains("tint") && args.value("tint").isArray()) {
            const auto arr = args.value("tint").toArray();
            if (arr.size() >= 3) {
                e->sprite.tint[0] = static_cast<float>(arr[0].toDouble(1.0));
                e->sprite.tint[1] = static_cast<float>(arr[1].toDouble(1.0));
                e->sprite.tint[2] = static_cast<float>(arr[2].toDouble(1.0));
                e->sprite.tint[3] = (arr.size() >= 4) ? static_cast<float>(arr[3].toDouble(1.0)) : 1.0f;
            }
        }
        if (e->id == selectedEntityId_) RefreshInspector();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"entity", QString::fromStdString(e->name)}, {"enabled", e->sprite.enabled}});
    }

    if (name == "pi_render_movie_queue") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        const std::string outDir = args.value("outputDir").toString().toStdString();
        if (outDir.empty()) return fail("outputDir is required.");
        MovieRenderConfig cfg;
        cfg.outputDir = outDir;
        cfg.filenamePrefix = args.value("prefix").toString("frame_").toStdString();
        cfg.fps = static_cast<float>(args.value("fps").toDouble(24.0));
        cfg.durationSec = static_cast<float>(args.value("durationSec").toDouble(0.25));
        cfg.startTimeSec = static_cast<float>(args.value("startTimeSec").toDouble(0.0));
        Scene backup = scene_;
        MovieRenderResult res;
        std::string err;
        const bool okMrq = MovieRenderQueue::Run(scene_, cfg,
            [&](const std::string& pngPath, uint32_t, float, std::string& capErr) {
                if (!viewportWindow_->RenderNowAndCapture(pngPath)) {
                    capErr = "RenderNowAndCapture failed for " + pngPath;
                    return false;
                }
                return true;
            }, res, err);
        scene_ = std::move(backup);
        if (!okMrq) return fail(QString::fromStdString(err));
        QJsonArray files;
        for (const auto& f : res.outputFiles) files.append(QString::fromStdString(f));
        return ok(QJsonObject{{"framesRendered", static_cast<int>(res.framesRendered)}, {"files", files}});
    }

    if (name == "pi_render_movie_mp4") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        const std::string outPath = args.value("outputPath").toString().toStdString();
        if (outPath.empty()) return fail("outputPath is required.");

        CameraPath cp;
        cp.closedLoop = args.value("closedLoop").toBool(false);
        cp.easeInOut = args.value("easeInOut").toBool(true);
        cp.lookMode = static_cast<CameraLookMode>(std::clamp(args.value("lookMode").toInt(0), 0, 2));
        cp.trackEntityName = args.value("trackEntityName").toString().toStdString();
        cp.durationSec = static_cast<float>(std::max(0.2, args.value("durationSec").toDouble(2.0)));

        const std::string splineName = args.value("splineEntityName").toString().toStdString();
        if (!splineName.empty()) {
            if (const Entity* se = scene_.FindEntityByName(splineName); se && se->spline.enabled && se->spline.points.size() >= 2) {
                cp.closedLoop = se->spline.closedLoop;
                cp.keyframes.clear();
                for (const auto& pt : se->spline.points) {
                    CameraKeyframe kf;
                    kf.position = pt;
                    kf.target = {pt[0], pt[1], pt[2] + 5.0f};
                    kf.fovDeg = se->camera.enabled ? se->camera.fovDeg : 52.0f;
                    cp.keyframes.push_back(kf);
                }
                if (!args.contains("lookMode")) cp.lookMode = CameraLookMode::PathTangent;
            }
        }
        const QJsonArray kfs = args.value("keyframes").toArray();
        for (const QJsonValue& kv : kfs) {
            const QJsonObject ko = kv.toObject();
            const QJsonArray pa = ko.value("position").toArray();
            const QJsonArray ta = ko.value("target").toArray();
            if (pa.size() < 3) continue;
            CameraKeyframe kf;
            kf.position = {static_cast<float>(pa[0].toDouble()), static_cast<float>(pa[1].toDouble()), static_cast<float>(pa[2].toDouble())};
            if (ta.size() >= 3) {
                kf.target = {static_cast<float>(ta[0].toDouble()), static_cast<float>(ta[1].toDouble()), static_cast<float>(ta[2].toDouble())};
            }
            kf.fovDeg = static_cast<float>(std::clamp(ko.value("fovDeg").toDouble(52.0), 20.0, 110.0));
            cp.keyframes.push_back(kf);
        }
        if (cp.keyframes.empty()) {
            const Camera& c = viewportWindow_->GetCamera();
            cp.keyframes.push_back({c.GetPosition(), c.GetTarget(), c.GetFovDeg()});
        }

        const uint32_t fps = static_cast<uint32_t>(std::clamp(args.value("fps").toInt(24), 1, 120));
        const uint32_t totalFrames = std::clamp(static_cast<uint32_t>(std::ceil(cp.durationSec * fps)), 1u, 3600u);
        const float dt = 1.0f / static_cast<float>(fps);
        const bool hideUi = args.value("hideEditorUi").toBool(true);
        const bool advanceTod = args.value("advanceTimeOfDay").toBool(true);

        Camera& cam = viewportWindow_->GetCameraMutable();
        const auto savedPos = cam.GetPosition();
        const auto savedTgt = cam.GetTarget();
        const float savedFov = cam.GetFovDeg();
        const bool savedDirect = cam.IsUsingDirectPose();
        Scene backup = scene_;

        RenderOptions opts;
        opts.showGrid = !hideUi && viewportWindow_->ShowGrid();
        opts.showSelectionBounds = !hideUi && viewportWindow_->ShowSelectionBounds();
        opts.showHud = !hideUi && viewportWindow_->ShowHud();
        opts.showAxisGizmo = !hideUi;
        opts.showEditorIcons = !hideUi;
        opts.showTransformGizmo = !hideUi && viewportWindow_->ShowTransformGizmo();
        opts.showPhysicsColliders = !hideUi && viewportWindow_->ShowPhysicsColliders();
        opts.frustumCulling = viewportWindow_->FrustumCulling();

        viewportWindow_->SetRenderTimerPaused(true);
        AnimationPlayer animPlayer;
        SplineRunner splineRunner;
        animPlayer.Start(scene_);
        splineRunner.Reset();

        VideoEncoder enc;
        bool encOpen = false;
        std::string err;
        bool okEnc = true;
        uint32_t encW = 0, encH = 0;

        for (uint32_t i = 0; i < totalFrames; ++i) {
            const float t01 = (totalFrames > 1) ? (static_cast<float>(i) / static_cast<float>(totalFrames - 1)) : 0.0f;
            std::array<float, 3> pos{}, tgt{};
            float fov = 52.0f;
            if (cp.Evaluate(t01, &scene_, pos, tgt, fov)) {
                cam.SetDirectPose(pos, tgt);
                cam.SetFovDeg(fov);
            }
            ImageRGBA frame;
            if (!viewportWindow_->RenderNowToRgba(frame, &opts)) {
                okEnc = false; err = "RenderNowToRgba failed at frame " + std::to_string(i); break;
            }
            if (!encOpen) {
                VideoEncodeConfig vc;
                vc.outputPath = outPath;
                vc.width = frame.width;
                vc.height = frame.height;
                vc.fps = fps;
                vc.bitrateBps = static_cast<uint32_t>(std::clamp(args.value("bitrateMbps").toInt(16), 1, 80)) * 1000000u;
                if (!enc.Begin(vc, err)) { okEnc = false; break; }
                encOpen = true;
                encW = enc.EncodedWidth();
                encH = enc.EncodedHeight();
            }
            if (!enc.WriteFrameRgba(frame.pixels.data(), frame.width, frame.height, err)) {
                okEnc = false; break;
            }
            animPlayer.Step(scene_, dt);
            splineRunner.Step(scene_, dt);
            if (advanceTod) TimeOfDay::Step(scene_, dt);
        }
        animPlayer.Stop();
        if (encOpen) {
            if (okEnc) okEnc = enc.Finish(err);
            else enc.Abort();
        }
        scene_ = std::move(backup);
        cam.SetFovDeg(savedFov);
        if (savedDirect) cam.SetDirectPose(savedPos, savedTgt);
        else { cam.ClearDirectPose(); cam.FocusOn(savedTgt, std::max(0.5f, cam.GetDistance())); }
        viewportWindow_->SetRenderTimerPaused(false);

        if (!okEnc) return fail(QString::fromStdString(err));
        return ok(QJsonObject{
            {"outputPath", QString::fromStdString(outPath)},
            {"framesRendered", static_cast<int>(totalFrames)},
            {"fps", static_cast<int>(fps)},
            {"width", static_cast<int>(encW)},
            {"height", static_cast<int>(encH)}
        });
    }

    if (name == "pi_set_graphics_backend") {
        const std::string reqStr = args.value("backend").toString().toStdString();
        const GraphicsBackend req = ParseGraphicsBackend(reqStr, static_cast<GraphicsBackend>(255));
        if (static_cast<uint8_t>(req) > static_cast<uint8_t>(GraphicsBackend::Metal)) {
            return fail("Invalid backend. Expected: dx12 | dx11 | vulkan | opengl | metal");
        }
        std::string err;
        const bool switched = SwitchGraphicsBackend(req, err);
        QJsonArray avail;
        for (GraphicsBackend b : {GraphicsBackend::DX12, GraphicsBackend::DX11, GraphicsBackend::Vulkan, GraphicsBackend::OpenGL, GraphicsBackend::Metal}) {
            if (IsGraphicsBackendAvailableOnHost(b)) avail.append(QString::fromUtf8(GraphicsBackendShortTag(b)));
        }
        if (!switched) {
            return fail(QString::fromStdString(err));
        }
        const RenderStats& s = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
        return ok(QJsonObject{
            {"backend", QString::fromUtf8(GraphicsBackendName(activeBackend_))},
            {"tag", QString::fromUtf8(GraphicsBackendShortTag(activeBackend_))},
            {"adapter", QString::fromStdString(s.adapterName)},
            {"featureLevel", QString::fromStdString(s.featureLevel)},
            {"vramMB", static_cast<int>(s.dedicatedVramMB)},
            {"availableBackends", avail}
        });
    }

    if (name == "pi_set_msaa") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        const uint32_t req = static_cast<uint32_t>(std::max(1, args.value("samples").toInt(4)));
        const bool okMsaa = viewportWindow_->SetMsaaSamples(req);
        const uint32_t active = viewportWindow_->GetMsaaSamples();
        const uint32_t maxSup = viewportWindow_->GetMaxSupportedMsaaSamples();
        static constexpr uint32_t kVals[5]{1u, 2u, 4u, 8u, 16u};
        for (int k = 0; k < 5; ++k) {
            if (msaaActions_[k]) {
                const bool blk = msaaActions_[k]->blockSignals(true);
                msaaActions_[k]->setChecked(kVals[k] == active);
                msaaActions_[k]->blockSignals(blk);
            }
        }
        UpdateHudOverlayText();
        return ok(QJsonObject{
            {"switched", okMsaa},
            {"requested", static_cast<int>(req)},
            {"active", static_cast<int>(active)},
            {"maxSupported", static_cast<int>(maxSup)}
        });
    }

    if (name == "pi_get_busy_state") {
        const AsyncBusySnapshot snap = asyncTasks_.Snapshot();
        return ok(QJsonObject{
            {"busy", syncBusyActive_ || snap.busy},
            {"task", syncBusyActive_ ? syncBusyTask_ : QString::fromStdString(snap.taskName)},
            {"elapsedSec", syncBusyActive_
                ? std::chrono::duration<double>(std::chrono::steady_clock::now() - syncBusyStart_).count()
                : snap.elapsedSec},
            {"queued", static_cast<int>(snap.queuedCount)}
        });
    }

    if (name == "pi_trigger_async_job") {
        const QString job = args.value("job").toString().toLower();
        if (job == "demo_wait") {
            const int ms = std::clamp(args.value("durationMs").toInt(1500), 100, 10000);
            RunAsyncJob("Compiling Assets (Demo)", [ms]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            });
            return ok(QJsonObject{{"queued", "demo_wait"}, {"durationMs", ms}});
        }
        if (job == "self_test") {
            RunAsyncJob("Running Self-Test (25 suites)", []() {
                EngineSelfTest::RunAll();
            });
            return ok(QJsonObject{{"queued", "self_test"}});
        }
        return fail("Unknown job: " + job);
    }

    if (name == "pi_run_self_test") {
        const SelfTestReport rep = EngineSelfTest::RunAll();
        QJsonArray cases;
        for (const auto& c : rep.cases) {
            cases.append(QJsonObject{
                {"name", QString::fromStdString(c.name)},
                {"passed", c.passed},
                {"detail", QString::fromStdString(c.detail)}
            });
        }
        return ok(QJsonObject{
            {"passed", static_cast<int>(rep.passed)},
            {"failed", static_cast<int>(rep.failed)},
            {"cases", cases}
        });
    }

    if (name == "pi_set_ai") {
        const std::string target = args.value("target").toString().toStdString();
        Entity* e = scene_.FindEntityByName(target);
        if (!e) {
            bool isNum = false;
            const uint32_t id = args.value("target").toString().toUInt(&isNum);
            if (isNum) e = scene_.FindEntity(id);
        }
        if (!e) return fail("Target entity not found: " + QString::fromStdString(target));
        if (args.contains("enabled")) e->ai.enabled = args.value("enabled").toBool();
        if (args.contains("sightRange")) e->ai.sightRange = static_cast<float>(args.value("sightRange").toDouble());
        if (args.contains("sightHalfAngleDeg")) e->ai.sightHalfAngleDeg = static_cast<float>(args.value("sightHalfAngleDeg").toDouble());
        if (args.contains("hearingRange")) e->ai.hearingRange = static_cast<float>(args.value("hearingRange").toDouble());
        if (args.contains("moveSpeed")) e->ai.moveSpeed = static_cast<float>(args.value("moveSpeed").toDouble());
        if (args.contains("isStimulusSource")) e->ai.isStimulusSource = args.value("isStimulusSource").toBool();
        if (args.contains("patrolTargetName")) e->ai.patrolTargetName = args.value("patrolTargetName").toString().toStdString();
        if (args.contains("teamId")) e->ai.teamId = args.value("teamId").toInt();
        if (args.contains("behaviorMode")) {
            const QString m = args.value("behaviorMode").toString().toLower();
            if (m == "idle") e->ai.behaviorMode = AiBehaviorMode::Idle;
            else if (m == "patrol") e->ai.behaviorMode = AiBehaviorMode::Patrol;
            else if (m == "chaseperceived" || m == "chase") e->ai.behaviorMode = AiBehaviorMode::ChasePerceived;
            else if (m == "behaviortree" || m == "bt") e->ai.behaviorMode = AiBehaviorMode::BehaviorTree;
        }
        aiSystem_.Step(scene_, navGrid_.IsBaked() ? &navGrid_ : nullptr, 0.0f);
        PushAiDebugToViewport();
        if (e->id == selectedEntityId_) RefreshInspector();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{
            {"entity", QString::fromStdString(e->name)},
            {"enabled", e->ai.enabled},
            {"perceivedTarget", static_cast<int>(aiSystem_.GetPerceivedTarget(e->id))}
        });
    }

    if (name == "pi_set_debug_view") {
        if (args.contains("showPhysicsColliders") && toggleCollidersAction_) {
            toggleCollidersAction_->setChecked(args.value("showPhysicsColliders").toBool());
        } else if (args.contains("showPhysicsColliders") && viewportWindow_) {
            viewportWindow_->SetShowPhysicsColliders(args.value("showPhysicsColliders").toBool());
        }
        if (args.contains("showAiDebug")) {
            const bool show = args.value("showAiDebug").toBool();
            if (toggleAiDebugAction_) toggleAiDebugAction_->setChecked(show);
            else if (viewportWindow_) viewportWindow_->SetShowAiDebug(show);
            aiSystem_.Step(scene_, navGrid_.IsBaked() ? &navGrid_ : nullptr, 0.0f);
            PushAiDebugToViewport();
        }
        if (args.contains("atmospherePreset")) {
            ApplyAtmospherePreset(args.value("atmospherePreset").toInt());
        }
        return ok();
    }

    if (name == "pi_lock_camera") {
        const QString scope = args.value("scope").toString("both").toLower();
        const bool unlock = args.value("unlock").toBool(false);
        Entity* targetEntity = unlock ? nullptr : findTarget(args.value("target").toString());
        if (!unlock && !targetEntity) {
            return fail("Target entity not found for pi_lock_camera.");
        }

        if (viewportWindow_ && (scope == "viewport" || scope == "both")) {
            viewportWindow_->SetLockedEntityId(unlock ? 0 : targetEntity->id);
        }

        QString mainCamTarget;
        if (scope == "main" || scope == "both") {
            for (Entity& e : scene_.EntitiesMutable()) {
                if (e.camera.enabled && e.camera.isMain) {
                    if (unlock) {
                        e.camera.mode = CameraMode::FreeOrbit;
                        e.camera.targetEntityName.clear();
                    } else if (e.id != targetEntity->id) {
                        e.camera.mode = CameraMode::LookAt;
                        e.camera.targetEntityName = targetEntity->name;
                        mainCamTarget = QString::fromStdString(targetEntity->name);
                    }
                    break;
                }
            }
            Camera::SyncLookAtEntities(scene_);
            RefreshInspector();
        }
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{
            {"lockedViewportEntityId", static_cast<int>(viewportWindow_ ? viewportWindow_->LockedEntityId() : 0u)},
            {"mainCameraTarget", mainCamTarget}
        });
    }

    if (name == "pi_screenshot") {
        const std::string path = args.value("path").toString().toStdString();
        if (path.empty() || !viewportWindow_) return fail("Invalid screenshot path or viewport.");
        viewportWindow_->RequestScreenshot(path);
        return ok(QJsonObject{{"queued", QString::fromStdString(path)}});
    }

    return fail("Unknown MCP tool: " + QString::fromStdString(name));
}

} // namespace Pi
